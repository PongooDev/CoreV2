#include "pch.h"
#include "Abilities/FortAbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Animation/AnimMontage.h"
#include "Animation/FortAnimNotify_TriggerGameplayAbility.h"
#include "Containers/Map.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortAbility, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortAbility)

namespace
{
    // The gameplay notify timers each ability system has pending: a shared animation the system plays next takes the
    // place of the last one, whose notifies yet to fire then never do (as a montage played over another's).
    struct FPendingNotifyTimers
    {
        TWeakObjectPtr<UFortAbilitySystemComponent> AbilitySystem;
        TArray<FTimerHandle> Handles;
    };
}

static TMap<const UFortAbilitySystemComponent*, FPendingNotifyTimers> PendingNotifyTimers;

// The reference stays valid until the next call, the only place the map grows.
static TArray<FTimerHandle>& PendingTimersOf(UFortAbilitySystemComponent* AbilitySystem, FTimerManager& TimerManager)
{
    // An ability system that is gone leaves its entry; such entries go once there are many.
    if (PendingNotifyTimers.Num() > 256)
    {
        TArray<const UFortAbilitySystemComponent*> Gone;
        for (const TPair<const UFortAbilitySystemComponent*, FPendingNotifyTimers>& Entry : PendingNotifyTimers)
        {
            if (!Entry.Value.AbilitySystem.Get())
            {
                Gone.Add(Entry.Key);
            }
        }
        for (const UFortAbilitySystemComponent* Key : Gone)
        {
            PendingNotifyTimers.Remove(Key);
        }
    }
    FPendingNotifyTimers& Pending = PendingNotifyTimers.FindOrAdd(AbilitySystem);
    if (Pending.AbilitySystem.Get() == AbilitySystem)
    {
        for (FTimerHandle& Handle : Pending.Handles)
        {
            TimerManager.ClearTimer(Handle);
        }
    }
    Pending.AbilitySystem = AbilitySystem;
    Pending.Handles.Empty();
    return Pending.Handles;
}

float UFortAbilitySystemComponent::PlaySharedAnim(UGameplayAbility* AnimatingAbility, const FGameplayAbilityActivationInfo& ActivationInfo, const FGameplayAbilityRepSharedAnim& SharedAnim)
{
    // What the build keeps: the shared animation for the clients (RepSharedAnimInfo, OnRep_SharedAnim).
    const float Duration = Natives::UFortAbilitySystemComponent_PlaySharedAnim(this, AnimatingAbility, &ActivationInfo, &SharedAnim);
#if WITH_SERVER_CODE
    SetGameplayTimersFromAnimInfo(AnimatingAbility, SharedAnim);
#endif
    return Duration;
}

void UFortAbilitySystemComponent::SetGameplayTimersFromAnimInfo(UGameplayAbility* AnimatingAbility, const FGameplayAbilityRepSharedAnim& SharedAnim)
{
#if WITH_SERVER_CODE
    UAnimMontage* const Montage = SharedAnim.AnimMontage;
    AActor* const Avatar = HasAvatarActor() ? static_cast<AActor*>(AvatarActor) : static_cast<AActor*>(OwnerActor);
    AFortPawn* const Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(Avatar));
    UWorld* const World = GetWorld();
    if (!Montage || !AnimatingAbility || !Pawn || Pawn->Role != ROLE_Authority || !World)
    {
        return;
    }

    // The ability animates the montage, as UAbilitySystemComponent::PlayMontage has it (SetCurrentMontage): the pawn's
    // TriggerAbilityFromAnimation finds the ability a notify is for by its current montage.
    AnimatingAbility->CurrentMontage = Montage;

    FTimerManager& TimerManager = World->GetTimerManager();
    TArray<FTimerHandle>& Handles = PendingTimersOf(this, TimerManager);

    // As SetCosmeticTimersFromAnimInfo (6.20 CL-4497486 0xA74030) does for the clients' sound and feedback notifies: each
    // notify in the montage section, after as long as it is into the section. Here the gameplay ones, where an attack's
    // hit lands (UFortAnimNotify_TriggerGameplayAbility, whose Notify, 0xA6CC90, has the pawn trigger the ability).
    float SectionStart = 0.0f;
    float SectionEnd = 0.0f;
    Montage->GetSectionStartAndEndTime(SharedAnim.MontageSectionToPlay, SectionStart, SectionEnd);
    TStructArray<FAnimNotifyEvent>& Notifies = Montage->GetMember_Notifies();
    int32_t Triggers = 0;
    float FirstDelay = -1.0f;
    for (int32_t Index = 0; Index < Notifies.Num(); ++Index)
    {
        const FAnimNotifyEvent& Event = Notifies[Index];
        UFortAnimNotify_TriggerGameplayAbility* const Notify = Cast<UFortAnimNotify_TriggerGameplayAbility>(reinterpret_cast<UObject*>(static_cast<UAnimNotify*>(Event.Notify)));
        const float TriggerTime = Notify ? Event.GetTriggerTime() : -1.0f;
        if (!Notify || TriggerTime < SectionStart || TriggerTime > SectionEnd)
        {
            continue;
        }

        const TWeakObjectPtr<UFortAbilitySystemComponent> WeakAbilitySystem(this);
        const TWeakObjectPtr<UGameplayAbility> WeakAbility(AnimatingAbility);
        const TWeakObjectPtr<AFortPawn> WeakPawn(Pawn);
        const TWeakObjectPtr<UAnimMontage> WeakMontage(Montage);
        const FGameplayTag ApplicationTag = Notify->ApplicationTag;
        const FName MontageSectionIfBlocked = Notify->MontageSectionIfBlocked;
        const bool bSetNextSectionIfBlocked = Notify->bSetNextSectionIfBlocked;
        const FTimerDelegate Fire = FTimerDelegate::CreateLambda([WeakAbilitySystem, WeakAbility, WeakPawn, WeakMontage, ApplicationTag, MontageSectionIfBlocked, bSetNextSectionIfBlocked]()
        {
            // Only while the ability still plays this animation: it ended (a stun, the pawn's death), or the system went
            // on to another shared animation (SetSharedAnimState's death or hit reaction, which takes the montage away).
            UFortAbilitySystemComponent* const AbilitySystem = WeakAbilitySystem.Get();
            UGameplayAbility* const Ability = WeakAbility.Get();
            AFortPawn* const Owner = WeakPawn.Get();
            UAnimMontage* const PlayedMontage = WeakMontage.Get();
            if (!AbilitySystem || !Ability || !Owner || !PlayedMontage || !Ability->bIsActive || Ability->CurrentMontage != PlayedMontage
                || AbilitySystem->RepSharedAnimInfo.AnimMontage != PlayedMontage || Owner->IsDead())
            {
                return;
            }
            Owner->TriggerAbilityFromAnimation(reinterpret_cast<UAnimSequenceBase*>(PlayedMontage), ApplicationTag, MontageSectionIfBlocked, bSetNextSectionIfBlocked);
        });

        const float Delay = TriggerTime - SectionStart;
        FTimerHandle Handle;
        if (Delay > 0.0f)
        {
            TimerManager.SetTimer(Handle, Fire, Delay, false);
        }
        else
        {
            Handle = TimerManager.SetTimerForNextTick(Fire);
        }
        Handles.Add(Handle);
        FirstDelay = Triggers++ == 0 ? Delay : FMath::Min(FirstDelay, Delay);
    }

    static bool bLogged = false;
    if (!bLogged && Triggers > 0)
    {
        bLogged = true;
        UE_LOG(LogFortAbility, Log, TEXT("Abilities: %s's %s plays %s (section %d, %.2f s to %.2f s) as a shared animation; its %d gameplay notifies fire by timer on the server, the first after %.2f s"),
            *Pawn->GetName(), *AnimatingAbility->GetName(), *Montage->GetName(), static_cast<int32_t>(SharedAnim.MontageSectionToPlay),
            SectionStart, SectionEnd, Triggers, FirstDelay);
    }
#endif
}

void UFortAbilitySystemComponent::SetGameplayTimersFromMontage(UGameplayAbility* AnimatingAbility)
{
#if WITH_SERVER_CODE
    constexpr int32_t ServerInitiated = 2;
    UAnimMontage* const Montage = AnimatingAbility ? static_cast<UAnimMontage*>(AnimatingAbility->CurrentMontage) : nullptr;
    UWorld* const World = GetWorld();
    if (!Montage || !World || AnimatingAbility->GetNetExecutionPolicyValue() != ServerInitiated || !Finder::ResolveAbilityAnimationTriggerLive())
    {
        return;
    }
    static UProperty* const RateScaleProperty = UAnimMontage::StaticClass()->FindPropertyByName(FName(L"RateScale", FNAME_Find));
    const float RateScale = RateScaleProperty ? *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Montage) + RateScaleProperty->GetOffset_ForInternal()) : 1.0f;
    float SectionStart = 0.0f;
    float SectionEnd = 0.0f;
    Montage->GetSectionStartAndEndTime(0, SectionStart, SectionEnd);
    TStructArray<FAnimNotifyEvent>& Notifies = Montage->GetMember_Notifies();
    for (int32_t Index = 0; Index < Notifies.Num(); ++Index)
    {
        const FAnimNotifyEvent& Event = Notifies[Index];
        UFortAnimNotify_TriggerGameplayAbility* const Notify = Cast<UFortAnimNotify_TriggerGameplayAbility>(reinterpret_cast<UObject*>(static_cast<UAnimNotify*>(Event.Notify)));
        const float TriggerTime = Notify ? Event.GetTriggerTime() : -1.0f;
        if (!Notify || TriggerTime < SectionStart || TriggerTime > SectionEnd)
        {
            continue;
        }
        const TWeakObjectPtr<UFortAbilitySystemComponent> WeakAbilitySystem(this);
        const TWeakObjectPtr<UGameplayAbility> WeakAbility(AnimatingAbility);
        const TWeakObjectPtr<UAnimMontage> WeakMontage(Montage);
        const FGameplayTag ApplicationTag = Notify->ApplicationTag;
        const float Delay = (TriggerTime - SectionStart) / (RateScale > 0.1f ? RateScale : 1.0f);
        const FTimerDelegate Fire = FTimerDelegate::CreateLambda([WeakAbilitySystem, WeakAbility, WeakMontage, ApplicationTag, Delay]()
        {
            UFortAbilitySystemComponent* const AbilitySystem = WeakAbilitySystem.Get();
            UGameplayAbility* const Ability = WeakAbility.Get();
            UAnimMontage* const PlayedMontage = WeakMontage.Get();
            // Not for an ability that ended meanwhile (the pawn was knocked down).
            if (!AbilitySystem || !Ability || !PlayedMontage || !Ability->IsActive() || Ability->CurrentMontage != PlayedMontage)
            {
                return;
            }
            UE_LOG(LogFortAbility, Log, TEXT("Abilities: %s is triggered on the server, %.2f s into %s"), *Ability->GetName(), Delay, *PlayedMontage->GetName());
            CallVirtual<void>(Ability, Natives::UFortGameplayAbility_AnimationTriggerIndex, static_cast<UAbilitySystemComponent*>(AbilitySystem), ApplicationTag);
        });
        FTimerHandle Handle;
        if (Delay > 0.0f)
        {
            World->GetTimerManager().SetTimer(Handle, Fire, Delay, false);
        }
        else
        {
            World->GetTimerManager().SetTimerForNextTick(Fire);
        }
    }
#endif
}

float UFortAbilitySystemComponent::PlaySharedAnimHK(UFortAbilitySystemComponent* This, UGameplayAbility* AnimatingAbility, const FGameplayAbilityActivationInfo& ActivationInfo, const FGameplayAbilityRepSharedAnim& SharedAnim)
{
    return This->PlaySharedAnim(AnimatingAbility, ActivationInfo, SharedAnim);
}

static void (*PlaySharedAnimInlinedOG[2])(UObject* Task) = {};

template <int32_t Index>
void UFortAbilitySystemComponent::PlaySharedAnimInlinedHK(UObject* Task)
{
#if WITH_SERVER_CODE
    // The task has just set the system's RepSharedAnimInfo to its animation.
    static UClass* const TaskClass = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilityTask");
    static UProperty* const AbilityProperty = TaskClass ? TaskClass->FindPropertyByName(FName(L"Ability", FNAME_Find)) : nullptr;
    static UProperty* const SystemProperty = TaskClass ? TaskClass->FindPropertyByName(FName(L"AbilitySystemComponent", FNAME_Find)) : nullptr;
    const uint8_t* const Memory = reinterpret_cast<const uint8_t*>(Task);
    UGameplayAbility* const Ability = AbilityProperty ? *reinterpret_cast<UGameplayAbility* const*>(Memory + AbilityProperty->GetOffset_ForInternal()) : nullptr;
    UFortAbilitySystemComponent* const System = SystemProperty ? *reinterpret_cast<UFortAbilitySystemComponent* const*>(Memory + SystemProperty->GetOffset_ForInternal()) : nullptr;
    if (Ability && System)
    {
        System->SetGameplayTimersFromAnimInfo(Ability, System->RepSharedAnimInfo);
    }
#endif
    PlaySharedAnimInlinedOG[Index](Task);
}

void UFortAbilitySystemComponent::HookCallSites()
{
#if WITH_SERVER_CODE
    if (!HasRepSharedAnimInfo() || !Finder::ResolveSharedAnimLive(RepSharedAnimInfoOffset()))
    {
        return;
    }
    for (uint8_t* Call : Natives::UFortAbilitySystemComponent_PlaySharedAnimCalls)
    {
        Hooks::RedirectCall(L"UFortAbilityTask PlayAnim -> UFortAbilitySystemComponent::PlaySharedAnim", Call, reinterpret_cast<void*>(&PlaySharedAnimHK));
    }
    const std::vector<uint8_t*>& InlinedCalls = Natives::UFortAbilitySystemComponent_PlaySharedAnimInlinedCalls;
    if (InlinedCalls.size() == 2)
    {
        void* const Replacements[] = { reinterpret_cast<void*>(&PlaySharedAnimInlinedHK<0>), reinterpret_cast<void*>(&PlaySharedAnimInlinedHK<1>) };
        for (int32_t Index = 0; Index < 2; ++Index)
        {
            PlaySharedAnimInlinedOG[Index] = reinterpret_cast<void (*)(UObject*)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(InlinedCalls[Index]), 1, 5));
            Hooks::RedirectCall(L"UFortAbilityTask PlayAnim: after the inlined PlaySharedAnim", InlinedCalls[Index], Replacements[Index]);
        }
    }
#endif
}
