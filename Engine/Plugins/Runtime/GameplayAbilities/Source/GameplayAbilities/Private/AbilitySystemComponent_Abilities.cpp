#include "pch.h"
#include "AbilitySystemComponent.h"
#include "Abilities/GameplayAbility.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogAbilitySystem, Log, All);

#define ABILITY_LOG(Verbosity, Format, ...) UE_LOG(LogAbilitySystem, Verbosity, Format, ##__VA_ARGS__)

FScopedPredictionWindow::FScopedPredictionWindow(UAbilitySystemComponent* AbilitySystemComponent, const FPredictionKey& InPredictionKey, bool InSetReplicatedPredictionKey)
{
    if (!Natives::FScopedPredictionWindow_FScopedPredictionWindow || !Natives::FScopedPredictionWindow_Destructor)
    {
        return;
    }

    UScriptStruct* PredictionKeyStruct = FPredictionKey::StaticStruct();
    TArray<uint8_t> PredictionKeyCopy;
    PredictionKeyCopy.AddZeroed(PredictionKeyStruct->GetStructureSize());
    PredictionKeyStruct->CopyScriptStruct(PredictionKeyCopy.GetData(), &InPredictionKey);
    Natives::FScopedPredictionWindow_FScopedPredictionWindow(Storage, AbilitySystemComponent, PredictionKeyCopy.GetData(), InSetReplicatedPredictionKey);
    bConstructed = true;
}

FScopedPredictionWindow::~FScopedPredictionWindow()
{
    if (bConstructed)
    {
        Natives::FScopedPredictionWindow_Destructor(Storage);
    }
}

void UGameplayAbility::K2_EndAbility()
{
    Reflection::FParams Params(StaticFunction_K2_EndAbility());
    Params.Call(this);
}

FString UGameplayAbility::DescribeTagRequirements(const FGameplayTagContainer& OwnedTags) const
{
    FString Description;
    if (Member_ActivationBlockedTags.IsAvailable())
    {
        for (const FGameplayTag& Tag : ActivationBlockedTags.GameplayTags)
        {
            if (OwnedTags.HasTag(Tag))
            {
                Description += L" blocked by owned " + Tag.TagName.ToString() + L";";
            }
        }
    }
    if (Member_ActivationRequiredTags.IsAvailable())
    {
        for (const FGameplayTag& Tag : ActivationRequiredTags.GameplayTags)
        {
            if (!OwnedTags.HasTag(Tag))
            {
                Description += L" requires missing " + Tag.TagName.ToString() + L";";
            }
        }
    }
    return Description;
}

FString UGameplayAbility::DescribeAbilityTags() const
{
    FString Description;
    if (Member_AbilityTags.IsAvailable())
    {
        for (const FGameplayTag& Tag : AbilityTags.GameplayTags)
        {
            Description += (Description.IsEmpty() ? L"" : L" ") + Tag.TagName.ToString();
        }
    }
    return Description;
}

FString UGameplayAbility::DescribeBlockedAbilityTags(AController* Controller) const
{
    static UClass* const FortPlayerControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerController");
    FString Description;
    if (!Controller || !FortPlayerControllerClass || !Controller->IsA(FortPlayerControllerClass) || Natives::AFortPlayerController_CanPerformActionIndex < 0 || !Member_AbilityTags.IsAvailable())
    {
        return Description;
    }
    for (const FGameplayTag& Tag : AbilityTags.GameplayTags)
    {
        if (!CallVirtual<bool>(Controller, Natives::AFortPlayerController_CanPerformActionIndex, &Tag))
        {
            Description += L" " + Tag.TagName.ToString() + L" is blocked;";
        }
    }
    // A native action (UFortAbilitySystemComponent's, no ability) can be what blocks it, and isn't listed anywhere. What
    // else is blocked tells which one: AbilityTagRelationshipMapping has ChangeEquipment block Light, Medium and Reload,
    // Jump and Fall PreventJump and PreventMove, and a weapon's ability or a stun Sprint or Emote as well.
    if (!Description.IsEmpty())
    {
        FString Others;
        for (const TCHAR* const Name : { TEXT("Light"), TEXT("Medium"), TEXT("Heavy"), TEXT("Reload"), TEXT("Sprint"), TEXT("Emote"), TEXT("InteractSearch"), TEXT("InteractUse"), TEXT("PreventJump"), TEXT("PreventMove") })
        {
            const FGameplayTag Tag{ FName(*(FString(L"Gameplay.Action.Player.") + Name), FNAME_Find) };
            if (!Tag.TagName.IsNone() && !CallVirtual<bool>(Controller, Natives::AFortPlayerController_CanPerformActionIndex, &Tag))
            {
                Others += FString(L" ") + Name;
            }
        }
        Description += L" blocked player actions:" + Others + L";";
    }
    return Description;
}

bool UGameplayAbility::IsActive() const
{
    return Member_bIsActive.IsAvailable() && bIsActive;
}

int32_t UGameplayAbility::GetInstancingPolicyValue() const
{
    return Member_InstancingPolicy.IsAvailable() ? static_cast<int32_t>(InstancingPolicy) : -1;
}

int32_t UGameplayAbility::GetNetExecutionPolicyValue() const
{
    return Member_NetExecutionPolicy.IsAvailable() ? static_cast<int32_t>(NetExecutionPolicy) : -1;
}

bool UGameplayAbility::IsServerOnlyExecution() const
{
    if (!Member_NetSecurityPolicy.IsAvailable())
    {
        return false;
    }
    const EGameplayAbilityNetSecurityPolicy Policy = NetSecurityPolicy;
    return Policy == EGameplayAbilityNetSecurityPolicy::GetServerOnlyExecution() || Policy == EGameplayAbilityNetSecurityPolicy::GetServerOnly();
}

void UGameplayAbility::K2_CancelAbility()
{
    Reflection::FParams Params(StaticFunction_K2_CancelAbility());
    Params.Call(this);
}

bool UAbilitySystemComponent::HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const
{
    if (Natives::UAbilitySystemComponent_GameplayTagAssetInterface < 0 || Natives::IGameplayTagAssetInterface_HasAllMatchingGameplayTagsIndex < 0)
    {
        // 8.00+ (CL-5203069) has no hero kit code to find the slot in. The interface's reflected function reaches the
        // same virtual: its exec finds the component's interface itself.
        static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface:HasAllMatchingGameplayTags");
        Reflection::FParams Params(Function, true);
        if (!Function || !Params.Set(L"TagContainer", TagContainer) || !Params.Call(const_cast<UAbilitySystemComponent*>(this)))
        {
            return false;
        }
        return Params.Take<bool>(L"ReturnValue");
    }

    const void* const TagAssetInterface = reinterpret_cast<const uint8_t*>(this) + Natives::UAbilitySystemComponent_GameplayTagAssetInterface;
    using FHasAllMatchingGameplayTags = bool (*)(const void* This, const FGameplayTagContainer& TagContainer);
    return reinterpret_cast<FHasAllMatchingGameplayTags>((*reinterpret_cast<void* const* const*>(TagAssetInterface))[Natives::IGameplayTagAssetInterface_HasAllMatchingGameplayTagsIndex])(TagAssetInterface, TagContainer);
}

void UAbilitySystemComponent::GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const
{
    if (Natives::IGameplayTagAssetInterface_GetOwnedGameplayTagsIndex < 0)
    {
        Finder::ResolveLootLive();
    }
    if (Natives::UAbilitySystemComponent_GameplayTagAssetInterface < 0 || Natives::IGameplayTagAssetInterface_GetOwnedGameplayTagsIndex < 0)
    {
        // 8.00+, as in HasAllMatchingGameplayTags.
        static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface:GetOwnedGameplayTags");
        Reflection::FParams Params(Function, true);
        if (Function && Params.Call(const_cast<UAbilitySystemComponent*>(this)))
        {
            TagContainer.AppendTags(Params.Take<FGameplayTagContainer>(L"TagContainer"));
        }
        return;
    }

    const void* const TagAssetInterface = reinterpret_cast<const uint8_t*>(this) + Natives::UAbilitySystemComponent_GameplayTagAssetInterface;
    using FGetOwnedGameplayTags = void (*)(const void* This, FGameplayTagContainer& TagContainer);
    reinterpret_cast<FGetOwnedGameplayTags>((*reinterpret_cast<void* const* const*>(TagAssetInterface))[Natives::IGameplayTagAssetInterface_GetOwnedGameplayTagsIndex])(TagAssetInterface, TagContainer);
}

FGameplayAbilitySpec* UAbilitySystemComponent::FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle Handle)
{
    FGameplayAbilitySpecContainer& Container = ActivatableAbilities;
    TStructArray<FGameplayAbilitySpec>& Items = Container.Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Items[Index];
        if (Spec.Handle == Handle)
        {
            return &Spec;
        }
    }

    return nullptr;
}

FGameplayAbilitySpec* UAbilitySystemComponent::FindAbilitySpecFromClass(UClass* AbilityClass)
{
    if (!AbilityClass)
    {
        return nullptr;
    }

    UObject* const AbilityDefault = AbilityClass->GetDefaultObject(false);
    TStructArray<FGameplayAbilitySpec>& Items = ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Items[Index];
        if (Spec.Ability == AbilityDefault)
        {
            return &Spec;
        }
    }

    return nullptr;
}

void UAbilitySystemComponent::MarkAbilitySpecDirty(FGameplayAbilitySpec& Spec, bool WasAddOrChange)
{
    Natives::UAbilitySystemComponent_MarkAbilitySpecDirty(this, Spec, WasAddOrChange);
}

void FGameplayAbilitySpecHandle::GenerateNewHandle()
{
    // Epic's takes GHandle++ from its own static counter. Core takes the engine's, so its handles never meet the game's.
    // It is found where it is first needed: a build that keeps its emote body (1.1 to 1.8.2) never runs the emote
    // restoration that used to find it, and a player bot's first ability read it through null (CoreV2 #352, 1.8.1).
    if (!Natives::FGameplayAbilitySpecHandle_GHandleID)
    {
        Finder::ResolveAbilitySpecLive();
    }
    if (!Natives::FGameplayAbilitySpecHandle_GHandleID)
    {
        // Not found: the handle stays invalid, and the caller gives nothing with it.
        Handle = INDEX_NONE;
        return;
    }
    Handle = (*Natives::FGameplayAbilitySpecHandle_GHandleID)++;
}

FGameplayAbilitySpecHandle UAbilitySystemComponent::GiveAbilityAndActivateOnce(const FGameplayAbilitySpec& Spec)
{
    FGameplayAbilitySpecHandle Handle;
    if (!Natives::UAbilitySystemComponent_GiveAbilityAndActivateOnce)
    {
        Finder::ResolveAbilitySpecLive();
    }
    if (Natives::UAbilitySystemComponent_GiveAbilityAndActivateOnce)
    {
        Natives::UAbilitySystemComponent_GiveAbilityAndActivateOnce(this, &Handle, Spec, nullptr);
    }
    return Handle;
}

FGameplayAbilitySpecHandle UAbilitySystemComponent::GiveAbility(const FGameplayAbilitySpec& Spec)
{
    // Like GiveAbilityAndActivateOnce, the member function returns its handle through a hidden result pointer.
    FGameplayAbilitySpecHandle Handle;
    if (Natives::UAbilitySystemComponent_GiveAbility)
    {
        using FGiveAbility = FGameplayAbilitySpecHandle* (*)(UAbilitySystemComponent* This, FGameplayAbilitySpecHandle* Result, const FGameplayAbilitySpec& Spec);
        reinterpret_cast<FGiveAbility>(Natives::UAbilitySystemComponent_GiveAbility)(this, &Handle, Spec);
    }
    return Handle;
}

bool UAbilitySystemComponent::TryActivateAbility(FGameplayAbilitySpecHandle AbilityToActivate)
{
    if (!FindAbilitySpecFromHandle(AbilityToActivate))
    {
        ABILITY_LOG(Warning, TEXT("TryActivateAbility called with invalid Handle"));
        return false;
    }

    // FPredictionKey's engine layout is longer than the members Core reflects: a default key in the build's size.
    UScriptStruct* PredictionKeyStruct = FPredictionKey::StaticStruct();
    TArray<uint8_t> PredictionKeyStorage;
    PredictionKeyStorage.AddZeroed(PredictionKeyStruct->GetStructureSize());
    PredictionKeyStruct->InitializeStruct(PredictionKeyStorage.GetData());
    const bool bActivated = InternalTryActivateAbility(AbilityToActivate, *reinterpret_cast<const FPredictionKey*>(PredictionKeyStorage.GetData()));
    PredictionKeyStruct->DestroyStruct(PredictionKeyStorage.GetData());
    return bActivated;
}

bool UAbilitySystemComponent::InternalTryActivateAbility(FGameplayAbilitySpecHandle AbilityToActivate, const FPredictionKey& InPredictionKey, UGameplayAbility** OutInstancedAbility, void* OnGameplayAbilityEndedDelegate, const FGameplayEventData* TriggerEventData)
{
    UScriptStruct* PredictionKeyStruct = FPredictionKey::StaticStruct();
    TArray<uint8_t> PredictionKeyCopy;
    PredictionKeyCopy.AddZeroed(PredictionKeyStruct->GetStructureSize());
    PredictionKeyStruct->CopyScriptStruct(PredictionKeyCopy.GetData(), &InPredictionKey);
    return Natives::UAbilitySystemComponent_InternalTryActivateAbility(this, AbilityToActivate, PredictionKeyCopy.GetData(), OutInstancedAbility, OnGameplayAbilityEndedDelegate, TriggerEventData);
}

bool UAbilitySystemComponent::TryActivateAbilitiesByTag(const FGameplayTagContainer& GameplayTagContainer, bool bAllowRemoteActivation)
{
    UFunction* Function = FindStaticFunction_TryActivateAbilitiesByTag();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    if (!Params.Set(L"GameplayTagContainer", GameplayTagContainer) || !Params.Set(L"bAllowRemoteActivation", bAllowRemoteActivation) || !Params.Call(this))
    {
        return false;
    }
    return Params.Take<bool>(L"ReturnValue");
}

void UAbilitySystemComponent::CancelAbilities(const FGameplayTagContainer* WithTags, const FGameplayTagContainer* WithoutTags, UGameplayAbility* Ignore)
{
    if (Natives::UAbilitySystemComponent_CancelAbilities)
    {
        Natives::UAbilitySystemComponent_CancelAbilities(this, WithTags, WithoutTags, Ignore);
        return;
    }

    // The engine's walk of ActivatableAbilities (under its ability list lock): every active spec whose ability's tags pass
    // goes through CancelAbilitySpec, which cancels each of its instances on that instance's current activation. Core
    // takes the instances first and cancels them after the walk, since an ability that ends can take its spec with it
    // (GiveAbilityAndActivateOnce). A non-instanced ability is cancelled on its class default with the spec's activation,
    // which only the native does, so it is left alone here.
    TArray<UGameplayAbility*> AbilitiesToCancel;
    TStructArray<FGameplayAbilitySpec>& Items = ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Items.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Items[Index];
        UGameplayAbility* const SpecAbility = Spec.Ability;
        const uint8_t ActiveCount = Spec.ActiveCount;
        if (ActiveCount == 0 || !SpecAbility)
        {
            continue;
        }

        const FGameplayTagContainer& AbilityTags = SpecAbility->AbilityTags;
        const bool WithTagPass = !WithTags || AbilityTags.HasAll(*WithTags);
        const bool WithoutTagPass = !WithoutTags || !AbilityTags.HasAny(*WithoutTags);
        if (!WithTagPass || !WithoutTagPass)
        {
            continue;
        }

        TArray<UGameplayAbility*>& ReplicatedInstances = Spec.ReplicatedInstances;
        TArray<UGameplayAbility*>& NonReplicatedInstances = Spec.NonReplicatedInstances;
        for (TArray<UGameplayAbility*>* Instances : { &ReplicatedInstances, &NonReplicatedInstances })
        {
            for (UGameplayAbility* InstanceAbility : *Instances)
            {
                if (InstanceAbility && InstanceAbility != Ignore)
                {
                    AbilitiesToCancel.Add(InstanceAbility);
                }
            }
        }
    }

    // 1.7.2 (CL-3700114, UE 4.16) doesn't reflect K2_CancelAbility, and its CancelAbilities isn't looked for (its DBNO
    // revive is native, so Finder::ResolveDBNOReviveLive doesn't run). There the instance ends through K2_EndAbility,
    // the engine's EndAbility on the current activation, replicated, with bWasCancelled false.
    const bool bCanCancel = UGameplayAbility::FindStaticFunction_K2_CancelAbility() != nullptr;
    if (!bCanCancel && !UGameplayAbility::FindStaticFunction_K2_EndAbility())
    {
        return;
    }
    for (UGameplayAbility* InstanceAbility : AbilitiesToCancel)
    {
        if (bCanCancel)
        {
            InstanceAbility->K2_CancelAbility();
        }
        else
        {
            InstanceAbility->K2_EndAbility();
        }
    }
}

void UAbilitySystemComponent::ClientActivateAbilityFailed(FGameplayAbilitySpecHandle AbilityToActivate, int16_t PredictionKey)
{
    Reflection::FParams Params(StaticFunction_ClientActivateAbilityFailed());
    Params.Set(L"AbilityToActivate", AbilityToActivate);
    Params.Set(L"PredictionKey", PredictionKey);
    Params.Call(this);
}

static TOptional<FActiveGameplayEffectHandle> CallApplyGameplayEffect(UAbilitySystemComponent* AbilitySystem, UFunction* Function, const wchar_t* ContextName, UClass* GameplayEffectClass, float Level,
    UAbilitySystemComponent* Target)
{
    Reflection::FParams Context(GameplayEffectClass ? UAbilitySystemComponent::FindStaticFunction_MakeEffectContext() : nullptr, true);
    if (!Function || !Context.Call(AbilitySystem))
    {
        return {};
    }
    Reflection::FParams Params(Function, true);
    if (!Params.Set(L"GameplayEffectClass", GameplayEffectClass) || !Params.Set(L"Level", Level) || (Target && !Params.Set(L"Target", Target))
        || !Params.CopyStruct(ContextName, Context.GetAddress(L"ReturnValue")) || !Params.Call(AbilitySystem))
    {
        return {};
    }
    return Params.Take<FActiveGameplayEffectHandle>(L"ReturnValue");
}

TOptional<FActiveGameplayEffectHandle> UAbilitySystemComponent::BP_ApplyGameplayEffectToSelf(UClass* GameplayEffectClass, float Level)
{
    return CallApplyGameplayEffect(this, FindStaticFunction_BP_ApplyGameplayEffectToSelf(), L"EffectContext", GameplayEffectClass, Level, nullptr);
}

TOptional<FActiveGameplayEffectHandle> UAbilitySystemComponent::BP_ApplyGameplayEffectToTarget(UClass* GameplayEffectClass, UAbilitySystemComponent* Target, float Level)
{
    return Target ? CallApplyGameplayEffect(this, FindStaticFunction_BP_ApplyGameplayEffectToTarget(), L"Context", GameplayEffectClass, Level, Target) : TOptional<FActiveGameplayEffectHandle>();
}

bool UAbilitySystemComponent::RemoveActiveGameplayEffect(FActiveGameplayEffectHandle Handle, int32_t StacksToRemove)
{
    Reflection::FParams Params(FindStaticFunction_RemoveActiveGameplayEffect(), true);
    return Params.Set(L"Handle", Handle) && Params.Set(L"StacksToRemove", StacksToRemove) && Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

int32_t UAbilitySystemComponent::RemoveActiveEffectsWithTags(const FGameplayTagContainer& Tags)
{
    Reflection::FParams Params(FindStaticFunction_RemoveActiveEffectsWithTags(), true);
    return Params.CopyStruct(L"Tags", &Tags) && Params.Call(this) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

int32_t UAbilitySystemComponent::RemoveActiveEffectsWithGrantedTags(const FGameplayTagContainer& Tags)
{
    UFunction* const Function = FindStaticFunction_RemoveActiveEffectsWithGrantedTags();
    if (!Function)
    {
        return 0;
    }
    Reflection::FParams Params(Function, true);
    return Params.CopyStruct(L"Tags", &Tags) && Params.Call(this) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

bool UAbilitySystemComponent::RemoveActiveGameplayEffectBySourceEffect(UClass* GameplayEffect, UAbilitySystemComponent* InstigatorAbilitySystemComponent, int32_t StacksToRemove)
{
    UFunction* Function = FindStaticFunction_RemoveActiveGameplayEffectBySourceEffect();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"GameplayEffect", GameplayEffect);
    Params.Set(L"InstigatorAbilitySystemComponent", InstigatorAbilitySystemComponent);
    Params.Set(L"StacksToRemove", StacksToRemove);
    return Params.Call(this);
}

int32_t UAbilitySystemComponent::GetGameplayEffectCount(UClass* SourceGameplayEffect, UAbilitySystemComponent* OptionalInstigatorFilterComponent, bool bEnforceOnGoingCheck)
{
    UFunction* Function = FindStaticFunction_GetGameplayEffectCount();
    if (!Function)
    {
        return -1;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"SourceGameplayEffect", SourceGameplayEffect);
    Params.Set(L"OptionalInstigatorFilterComponent", OptionalInstigatorFilterComponent);
    Params.Set(L"bEnforceOnGoingCheck", bEnforceOnGoingCheck);
    return Params.Call(this) ? Params.Take<int32_t>(L"ReturnValue") : -1;
}

bool UAbilitySystemComponent::SetActiveGameplayEffectLevelUsingQuery(UClass* EffectDefinition, int32_t NewLevel)
{
    UFunction* Function = FindStaticFunction_SetActiveGameplayEffectLevelUsingQuery();
    UProperty* QueryProperty = Function ? Function->FindPropertyByName(FName(L"Query", FNAME_Find)) : nullptr;
    if (!QueryProperty || !EffectDefinition || !QueryProperty->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
    {
        return false;
    }
    // The query as FGameplayEffectQuery's constructor makes it (it matches every effect), narrowed to the effect's
    // definition: FGameplayEffectQuery::Matches compares EffectDefinition with the active effect's Def's class.
    UProperty* DefinitionProperty = static_cast<UStructProperty*>(QueryProperty)->Struct->FindPropertyByName(FName(L"EffectDefinition", FNAME_Find));
    if (!DefinitionProperty)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    uint8_t* Query = static_cast<uint8_t*>(Params.GetAddress(L"Query"));
    *reinterpret_cast<UClass**>(Query + DefinitionProperty->GetOffset_ForInternal()) = EffectDefinition;
    Params.Set(L"NewLevel", NewLevel);
    return Params.Call(this);
}

void UAbilitySystemComponent::IncrementAbilityListLock()
{
    if (Natives::UAbilitySystemComponent_IncrementAbilityListLock)
    {
        Natives::UAbilitySystemComponent_IncrementAbilityListLock(this);
        return;
    }
    ++*reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(this) + Natives::UAbilitySystemComponent_AbilityScopeLockCount);
}

void UAbilitySystemComponent::DecrementAbilityListLock()
{
    Natives::UAbilitySystemComponent_DecrementAbilityListLock(this);
}

void UAbilitySystemComponent::InternalServerTryActiveAbility(FGameplayAbilitySpecHandle Handle, bool InputPressed, const FPredictionKey& PredictionKey, const FGameplayEventData* TriggerEventData)
{
#if WITH_SERVER_CODE
    ABILITYLIST_SCOPE_LOCK();
    FGameplayAbilitySpec* Spec = FindAbilitySpecFromHandle(Handle);
    if (!Spec)
    {
        ABILITY_LOG(Display, TEXT("InternalServerTryActiveAbility. Rejecting ClientActivation of ability with invalid SpecHandle!"));
        ClientActivateAbilityFailed(Handle, PredictionKey.Current);
        return;
    }

    const UGameplayAbility* const AbilityToActivate = Spec->Ability;
    if (!AbilityToActivate)
    {
        ABILITY_LOG(Error, TEXT("InternalServerTryActiveAbility. Rejecting ClientActivation of unconfigured spec ability!"));
        ClientActivateAbilityFailed(Handle, PredictionKey.Current);
        return;
    }

    // A client can't start an ability only the server may (15.10: GA_Athena_ZeroPoint_HealAndShields and other passives).
    if (AbilityToActivate->IsServerOnlyExecution())
    {
        ABILITY_LOG(Display, TEXT("InternalServerTryActiveAbility. Rejecting ClientActivation of %s due to security policy violation."), *AbilityToActivate->GetName());
        ClientActivateAbilityFailed(Handle, PredictionKey.Current);
        return;
    }

    // Epic's next call, ConsumeAllReplicatedData(Handle, PredictionKey), has no body left in the client builds (21.40 keeps
    // it at 0x1424F9A30, uncalled). It only empties what an earlier activation with the same key left behind.

    FScopedPredictionWindow ScopedPredictionWindow(this, PredictionKey);

    UGameplayAbility* InstancedAbility = nullptr;
    Spec->InputPressed = true;

    if (!InternalTryActivateAbility(Handle, PredictionKey, &InstancedAbility, nullptr, TriggerEventData))
    {
        ABILITY_LOG(Display, TEXT("InternalServerTryActiveAbility. Rejecting ClientActivation of %s with PredictionKey %s. InternalTryActivateAbility failed: %s"), *GetNameSafe(Spec->Ability), *PredictionKey.ToString(), *DescribeActivationFailure(*Spec));
        ClientActivateAbilityFailed(Handle, PredictionKey.Current);
        Spec->InputPressed = false;
        MarkAbilitySpecDirty(*Spec);
    }
    else if (InstancedAbility && OnServerActivatedAbility)
    {
        OnServerActivatedAbility(this, InstancedAbility);
    }
#endif
}

// What the character has in hand and the montage its mesh plays. Fortnite's pawn blocks abilities from the equip
// (Gameplay.Action.Player.ChangeEquipment) until the equip montage's end on the server, so both are in the line.
static FString DescribeEquipment(ACharacter* Character)
{
    static UFunction* const GetAnimInstance = FindObject<UFunction>(nullptr, L"/Script/Engine.SkeletalMeshComponent:GetAnimInstance");
    static UFunction* const GetCurrentActiveMontage = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:GetCurrentActiveMontage");
    static UFunction* const GetPosition = FindObject<UFunction>(nullptr, L"/Script/Engine.AnimInstance:Montage_GetPosition");
    FString Description;
    UProperty* const WeaponProperty = reinterpret_cast<UObject*>(Character)->GetClass()->FindPropertyByName(FName(L"CurrentWeapon", FNAME_Find));
    if (WeaponProperty)
    {
        UObject* const Weapon = *reinterpret_cast<UObject* const*>(reinterpret_cast<const uint8_t*>(Character) + WeaponProperty->GetOffset_ForInternal());
        Description += L" holds " + GetNameSafe(Weapon);
        UProperty* const EquippingProperty = Weapon ? Weapon->GetClass()->FindPropertyByName(FName(L"bIsEquippingWeapon", FNAME_Find)) : nullptr;
        if (EquippingProperty && *(reinterpret_cast<const uint8_t*>(Weapon) + EquippingProperty->GetOffset_ForInternal()))
        {
            Description += L" (equipping)";
        }
        Description += L";";
    }
    static UProperty* const MeshProperty = ACharacter::StaticClass()->FindPropertyByName(FName(L"Mesh", FNAME_Find));
    UObject* const Mesh = MeshProperty ? *reinterpret_cast<UObject* const*>(reinterpret_cast<const uint8_t*>(Character) + MeshProperty->GetOffset_ForInternal()) : nullptr;
    Reflection::FParams Instance(GetAnimInstance, true);
    UObject* const AnimInstance = GetAnimInstance && Mesh && Instance.Call(Mesh) ? Instance.Take<UObject*>(L"ReturnValue") : nullptr;
    Description += L" anim instance " + GetNameSafe(AnimInstance);
    // The pawn sets the option on a server as montages start and end: 2 while one plays, 3 (no pose ticks) without.
    UProperty* const TickOptionProperty = Mesh ? Mesh->GetClass()->FindPropertyByName(FName(L"VisibilityBasedAnimTickOption", FNAME_Find)) : nullptr;
    if (TickOptionProperty)
    {
        Description += L" (tick option " + FString::FromInt(*(reinterpret_cast<const uint8_t*>(Mesh) + TickOptionProperty->GetOffset_ForInternal())) + L")";
    }
    Reflection::FParams Current(GetCurrentActiveMontage, true);
    UObject* const Montage = GetCurrentActiveMontage && AnimInstance && Current.Call(AnimInstance) ? Current.Take<UObject*>(L"ReturnValue") : nullptr;
    if (Montage)
    {
        Reflection::FParams Position(GetPosition, true);
        const bool bHasPosition = GetPosition && Position.Set(L"Montage", Montage) && Position.Call(AnimInstance);
        Description += L" plays " + GetNameSafe(Montage) + (bHasPosition ? FString::Printf(L" at %.2f s", Position.Take<float>(L"ReturnValue")) : FString());
    }
    return Description + L";";
}

FString UAbilitySystemComponent::DescribeActivationFailure(const FGameplayAbilitySpec& Spec) const
{
    // The native's checks, in its order: a valid owner and avatar, an avatar that isn't a simulated proxy, the user
    // activation inhibit, the spec's input not blocked, then the ability's owner tag requirements. A blocked ability tag
    // comes from an active ability or, on Fortnite's component, from an owned tag (AbilityTagRelationshipMapping:
    // Gameplay.Action.Player.Fall blocks InteractSearch), so both are listed.
    FString Description;
    AActor* const Owner = OwnerActor;
    Description += L"owner " + GetNameSafe(Owner);
    if (Member_AvatarActor.IsAvailable())
    {
        AActor* const Avatar = AvatarActor;
        Description += L", avatar " + GetNameSafe(Avatar);
        if (Avatar)
        {
            Description += L" (role " + FString::FromInt(static_cast<int32_t>(static_cast<uint8_t>(Avatar->Role))) + L")";
        }
    }
    if (Member_UserAbilityActivationInhibited.IsAvailable() && UserAbilityActivationInhibited)
    {
        Description += L", user ability activation inhibited";
    }
    if (Member_BlockedAbilityBindings.IsAvailable())
    {
        const TArray<uint8_t>& Bindings = BlockedAbilityBindings;
        if (Spec.InputID >= 0 && Spec.InputID < Bindings.Num() && Bindings[Spec.InputID] > 0)
        {
            Description += L", input " + FString::FromInt(Spec.InputID) + L" blocked";
        }
    }
    if (UGameplayAbility* const Ability = Spec.Ability)
    {
        Description += L", instancing " + FString::FromInt(Ability->GetInstancingPolicyValue()) + L", net execution " + FString::FromInt(Ability->GetNetExecutionPolicyValue())
            + L", " + FString::FromInt(Spec.ReplicatedInstances.Num() + Spec.NonReplicatedInstances.Num()) + L" instances";
        FGameplayTagContainer OwnedTags;
        GetOwnedGameplayTags(OwnedTags);
        for (UGameplayAbility* const Instance : Spec.NonReplicatedInstances)
        {
            Description += Instance && Instance->IsActive() ? L" (active)" : L"";
        }
        for (UGameplayAbility* const Instance : Spec.ReplicatedInstances)
        {
            Description += Instance && Instance->IsActive() ? L" (active)" : L"";
        }
        Description += L";" + Ability->DescribeTagRequirements(OwnedTags);

        AActor* const Avatar = Member_AvatarActor.IsAvailable() ? static_cast<AActor*>(AvatarActor) : nullptr;
        if (APawn* const Pawn = Cast<APawn>(reinterpret_cast<UObject*>(Avatar)))
        {
            Description += Ability->DescribeBlockedAbilityTags(Pawn->Controller);
        }
        if (ACharacter* const Character = Cast<ACharacter>(reinterpret_cast<UObject*>(Avatar)))
        {
            if (UCharacterMovementComponent* const Movement = Character->CharacterMovement)
            {
                Description += L" movement mode " + FString::FromInt(static_cast<int32_t>(static_cast<uint8_t>(Movement->MovementMode))) + L"/"
                    + FString::FromInt(static_cast<int32_t>(static_cast<uint8_t>(Movement->CustomMovementMode))) + L";";
            }
            Description += DescribeEquipment(Character);
        }
        FGameplayAbilitySpecContainer& Container = const_cast<UAbilitySystemComponent*>(this)->ActivatableAbilities;
        TStructArray<FGameplayAbilitySpec>& Items = Container.Items;
        Description += L" active abilities:";
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            const FGameplayAbilitySpec& Other = Items[Index];
            if (Other.Ability && Other.ActiveCount > 0)
            {
                Description += L" " + GetNameSafe(Other.Ability) + L" [" + Other.Ability->DescribeAbilityTags() + L"]";
            }
        }
        Description += L"; owned tags:";
        for (const FGameplayTag& Tag : OwnedTags.GameplayTags)
        {
            Description += L" " + Tag.TagName.ToString();
        }
    }
    return Description;
}

const uint8_t* UAbilitySystemComponent::FindReplicatedDataCache(const UGameplayAbility* Ability, TFunctionRef<bool(const uint8_t* Cache)> Predicate)
{
    if (!Ability || !UGameplayAbility::HasCurrentActivationInfo() || !Finder::ResolveReplicatedTargetDataLive())
    {
        return nullptr;
    }

    // FGameplayAbilityReplicatedDataContainer::InUseData: TArray<TPair<FGameplayAbilitySpecHandleAndPredictionKey,
    // TSharedRef<FAbilityReplicatedDataCache>>> (Find: 11.11 0x9EAEC0, 24-byte elements).
    struct FKeyDataPair
    {
        FGameplayAbilitySpecHandle AbilityHandle;
        int32_t PredictionKeyAtCreation;
        const uint8_t* Cache;
        void* SharedReferenceCount;
    };
    static_assert(sizeof(FKeyDataPair) == 24);
    const TArray<FKeyDataPair>& InUseData = *reinterpret_cast<const TArray<FKeyDataPair>*>(reinterpret_cast<const uint8_t*>(this) + Natives::UAbilitySystemComponent_AbilityTargetDataMap);
    const FGameplayAbilityActivationInfo& ActivationInfo = Ability->CurrentActivationInfo;
    const FPredictionKey& PredictionKey = ActivationInfo.PredictionKeyWhenActivated;
    const int32_t ActivationKey = PredictionKey.Current;
    for (const FKeyDataPair& Pair : InUseData)
    {
        if (Pair.PredictionKeyAtCreation != ActivationKey || !Pair.Cache)
        {
            continue;
        }
        const FGameplayAbilitySpec* const Spec = FindAbilitySpecFromHandle(Pair.AbilityHandle);
        const UGameplayAbility* const SpecAbility = Spec ? static_cast<UGameplayAbility*>(Spec->Ability) : nullptr;
        if (!SpecAbility || SpecAbility->GetClass() != Ability->GetClass())
        {
            continue;
        }
        if (Predicate(Pair.Cache))
        {
            return Pair.Cache;
        }
    }
    return nullptr;
}

const FGameplayAbilityTargetDataHandle* UAbilitySystemComponent::FindReplicatedTargetData(const UGameplayAbility* Ability)
{
    // After TargetData come ApplicationTag (an FGameplayTag) and bTargetConfirmed, which consuming the data clears.
    const uint8_t* const Cache = FindReplicatedDataCache(Ability, [](const uint8_t* Cache)
    {
        return Cache[Natives::FAbilityReplicatedDataCache_TargetData + sizeof(FGameplayAbilityTargetDataHandle) + sizeof(FGameplayTag)] != 0;
    });
    return Cache ? reinterpret_cast<const FGameplayAbilityTargetDataHandle*>(Cache + Natives::FAbilityReplicatedDataCache_TargetData) : nullptr;
}

UAbilitySystemComponent::FAbilityTargetDataSetDelegate* UAbilitySystemComponent::AbilityTargetDataSetDelegate(const UGameplayAbility* Ability)
{
    if (!DelegateInstance::IsLayoutResolved())
    {
        return nullptr;
    }
    // TargetSetDelegate comes after ApplicationTag, bTargetConfirmed and bTargetCancelled (15.20 0xA8D390: the cache's +0x8,
    // +0x30, +0x38, +0x39 and +0x40).
    const auto DelegateOf = [](const uint8_t* Cache)
    {
        const ptrdiff_t Offset = Natives::FAbilityReplicatedDataCache_TargetData + sizeof(FGameplayAbilityTargetDataHandle) + sizeof(FGameplayTag) + sizeof(void*);
        return reinterpret_cast<FAbilityTargetDataSetDelegate*>(const_cast<uint8_t*>(Cache) + Offset);
    };
    const uint8_t* const Cache = FindReplicatedDataCache(Ability, [&DelegateOf, Ability](const uint8_t* Cache) { return DelegateOf(Cache)->IsBoundToObject(Ability); });
    return Cache ? DelegateOf(Cache) : nullptr;
}

void UAbilitySystemComponent::HookVTables()
{
    if (!Finder::ResolveAbilitySystemLive())
    {
        return;
    }

    const int32_t ActivateIndex = Natives::UAbilitySystemComponent_InternalServerTryActiveAbilityIndex;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[ActivateIndex] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"UAbilitySystemComponent::InternalServerTryActiveAbility", VTable, ActivateIndex, reinterpret_cast<void*>(&InternalServerTryActiveAbilityHK));
        }
    }
}

void UAbilitySystemComponent::InternalServerTryActiveAbilityHK(UAbilitySystemComponent* This, FGameplayAbilitySpecHandle Handle, bool InputPressed, const FPredictionKey& PredictionKey, const FGameplayEventData* TriggerEventData)
{
    This->InternalServerTryActiveAbility(Handle, InputPressed, PredictionKey, TriggerEventData);
}

void UAbilitySystemComponent::ServerSetInputReleased(FGameplayAbilitySpecHandle AbilityHandle)
{
    Reflection::FParams Params(StaticFunction_ServerSetInputReleased(), true);
    Params.Set(L"AbilityHandle", AbilityHandle);
    Params.Call(this);
}

void UAbilitySystemComponent::ServerSetReplicatedEvent(EAbilityGenericReplicatedEvent::Type EventType, FGameplayAbilitySpecHandle AbilityHandle, const FPredictionKey& AbilityOriginalPredictionKey, const FPredictionKey& CurrentPredictionKey)
{
    Reflection::FParams Params(StaticFunction_ServerSetReplicatedEvent(), true);
    Params.Set(L"EventType", static_cast<uint8_t>(EventType));
    Params.Set(L"AbilityHandle", AbilityHandle);
    if (Params.CopyStruct(L"AbilityOriginalPredictionKey", &AbilityOriginalPredictionKey) && Params.CopyStruct(L"CurrentPredictionKey", &CurrentPredictionKey))
    {
        Params.Call(this);
    }
}
