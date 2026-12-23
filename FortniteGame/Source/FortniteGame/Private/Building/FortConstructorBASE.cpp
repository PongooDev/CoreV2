#include "pch.h"
#include "Building/FortConstructorBASE.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Building/BuildingTrap.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConstructorBASE, Log, All);

UFunction* AFortConstructorBASE::HandleDestroyedFunction = nullptr;

// AFortConstructorBASE::AffectedTraps (TSet<ABuildingTrap*>), which isn't reflected: each trap with its B.A.S.E., so a trap
// has one B.A.S.E.'s effects at a time.
static TMap<TWeakObjectPtr<ABuildingTrap>, TWeakObjectPtr<AFortConstructorBASE>> AffectedTraps;

static UFunction* AbilitySystemFunction(const wchar_t* Name)
{
    UClass* const Class = UAbilitySystemComponent::StaticClass();
    return Class ? Class->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

DEFINE_FUNCTION(AFortConstructorBASE::execHandleDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortConstructorBASE*>(Context)->HandleDestroyed(DestroyedActor);
    P_NATIVE_END;
}

void AFortConstructorBASE::HookTimers()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !Member_BASEFriendlyApplicationTrapEffects.IsAvailable() || !Member_InBASETag.IsAvailable() || !Member_BASELevel.IsAvailable()
        || !FBASEGameplayEffect::IsAvailable() || !HasRelevantBASE() || !ABuildingTrap::HasAttachedTo() || !AActor::HasOnDestroyed())
    {
        return;
    }
    uint8_t* const TimerLea = Finder::ResolveConstructorBASETrapTimerLive();
    if (!TimerLea)
    {
        return;
    }
    const UProperty* const Property = AActor::StaticClass()->FindPropertyByName(FName(L"OnDestroyed"));
    const UFunction* const Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction : nullptr;
    HandleDestroyedFunction = Signature ? StaticClass()->AddNativeFunction(L"HandleDestroyed", &execHandleDestroyed, Signature) : nullptr;
    // Without them a trap would keep its effects.
    if (!HandleDestroyedFunction || !AbilitySystemFunction(L"RemoveActiveEffectsWithTags") || !AbilitySystemFunction(L"BP_ApplyGameplayEffectToTarget"))
    {
        UE_LOG(LogFortConstructorBASE, Warning, TEXT("The B.A.S.E.'s traps stay without its effects: OnDestroyed's handler %s, the ability system's functions %s"),
            HandleDestroyedFunction ? TEXT("added") : TEXT("missing"), HandleDestroyedFunction ? TEXT("missing") : TEXT("not looked at"));
        return;
    }
    void (AFortConstructorBASE::*const Callback)() = &AFortConstructorBASE::UpdateAffectedTraps;
    Hooks::RedirectAddress(L"AFortConstructorBASE::InitializeBuildingActor -> UpdateAffectedTraps", TimerLea, *reinterpret_cast<void* const*>(&Callback));
#endif
}

// The looping timer InitializeBuildingActor sets on the server (UpdateAfftedTrapsTimerHandle, every TrapTimerUpdateRate).
// The traps in the area are the ones attached to a building the B.A.S.E. affects: SetRelevantBASE names it on each building
// AddNeighborToBase took and clears it as the building leaves the area.
void AFortConstructorBASE::UpdateAffectedTraps()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    const auto IsInArea = [this](const ABuildingTrap* Trap)
    {
        const ABuildingSMActor* const Building = Trap->AttachedTo;
        return Building && Building->RelevantBASE == this;
    };
    for (auto It = AffectedTraps.CreateIterator(); It; ++It)
    {
        ABuildingTrap* const Trap = It.Key().Get();
        const AFortConstructorBASE* const BASE = It.Value().Get();
        if (!Trap || !BASE)
        {
            It.RemoveCurrent();
        }
        else if (BASE == this && !IsInArea(Trap))
        {
            RemoveTrapFromBase(Trap);
            It.RemoveCurrent();
        }
    }
    if (BASEFriendlyApplicationTrapEffects.Num() <= 0)
    {
        return;
    }
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), ABuildingTrap::StaticClass()))
    {
        ABuildingTrap* const Trap = Cast<ABuildingTrap>(reinterpret_cast<UObject*>(Actor));
        // One another B.A.S.E. still has comes in once that one's timer let it go.
        if (Trap && !Trap->bDestroyed && IsInArea(Trap) && !AffectedTraps.Contains(Trap))
        {
            AddTrapToBase(Trap);
        }
    }
#endif
}

// As AddNeighborToBase does for a building: each entry once, from the B.A.S.E.'s ability system
// (FBASEGameplayEffect::ApplyToTarget).
void AFortConstructorBASE::AddTrapToBase(ABuildingTrap* Trap)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const BASEAbilitySystemComponent = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(this);
    UAbilitySystemComponent* const TargetAbilitySystemComponent = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Trap);
    if (!BASEAbilitySystemComponent || !TargetAbilitySystemComponent)
    {
        return;
    }
    AffectedTraps.Add(Trap, TWeakObjectPtr<AFortConstructorBASE>(this));
    OnDestroyed.AddUniqueDynamic(this, HandleDestroyedFunction->GetFName());

    int32_t Applied = 0;
    TStructArray<FBASEGameplayEffect>& Effects = BASEFriendlyApplicationTrapEffects;
    for (int32_t Index = 0; Index < Effects.Num(); ++Index)
    {
        const FBASEGameplayEffect& Entry = Effects[Index];
        if (!Entry.Effect)
        {
            continue;
        }
        Reflection::FParams Context(AbilitySystemFunction(L"MakeEffectContext"), true);
        Reflection::FParams Apply(AbilitySystemFunction(L"BP_ApplyGameplayEffectToTarget"), true);
        const int32_t Level = Entry.LevelOverride == INDEX_NONE ? BASELevel : Entry.LevelOverride;
        if (Context.Call(BASEAbilitySystemComponent) && Apply.Set(L"GameplayEffectClass", static_cast<UClass*>(Entry.Effect)) && Apply.Set(L"Target", TargetAbilitySystemComponent)
            && Apply.Set(L"Level", static_cast<float>(Level)) && Apply.CopyStruct(L"Context", Context.GetAddress(L"ReturnValue")) && Apply.Call(BASEAbilitySystemComponent))
        {
            ++Applied;
        }
    }
    UE_LOG(LogFortConstructorBASE, Log, TEXT("%s is in %s: %d of %d effects applied"), *Trap->GetName(), *GetName(), Applied, Effects.Num());
#endif
}

void AFortConstructorBASE::RemoveTrapFromBase(ABuildingTrap* Trap)
{
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const TargetAbilitySystemComponent = Trap->AbilitySystemComponent;
    if (!TargetAbilitySystemComponent)
    {
        return;
    }
    FGameplayTagContainer Tags;
    Tags.AddTag(InBASETag);
    // RemoveActiveEffects of MakeQuery_MatchAnyEffectTags, as the build does for a building.
    Reflection::FParams Remove(AbilitySystemFunction(L"RemoveActiveEffectsWithTags"), true);
    if (Remove.CopyStruct(L"Tags", &Tags) && Remove.Call(TargetAbilitySystemComponent))
    {
        UE_LOG(LogFortConstructorBASE, Log, TEXT("%s is no longer in %s: %d effects removed"), *Trap->GetName(), *GetName(), Remove.Take<int32_t>(L"ReturnValue"));
    }
#endif
}

// CleanupBASE (EndPlay and HandleOutOfHealth, 13.00 0x2918690) walks AffectedTraps for the stripped RemoveTrapFromBase; the
// compiler left no call there to restore, so AActor::OnDestroyed does it.
void AFortConstructorBASE::HandleDestroyed(AActor*)
{
#if WITH_SERVER_CODE
    for (auto It = AffectedTraps.CreateIterator(); It; ++It)
    {
        if (It.Value().Get(true) != this)
        {
            continue;
        }
        if (ABuildingTrap* const Trap = It.Key().Get())
        {
            RemoveTrapFromBase(Trap);
        }
        It.RemoveCurrent();
    }
#endif
}
