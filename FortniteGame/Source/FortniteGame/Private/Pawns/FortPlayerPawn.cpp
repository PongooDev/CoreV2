#include "pch.h"
#include "Pawns/FortPlayerPawn.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Configuration.h"
#include "Containers/Map.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameMode.h"
#include "FortGameModeZone.h"
#include "FortGameState.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPersonalVehicleItem.h"
#include "Items/FortPersonalVehicleItemDefinition.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Missions/FortMissionLibrary.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerControllerPvE.h"
#include "Player/FortPlayerControllerZone.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "StatManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Templates/Tuple.h"
#include "TimerManager.h"
#include "Weapons/FortWeapon.h"
#if WITH_SERVER_CODE
#include "BodyguardPlayerComponent.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerPawn, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerPawn)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

namespace
{
    // The revive's mission event parameters (UFortPlayerDBNORevivedParams, "PlayerDBNORevived").
    class UFortPlayerDBNORevivedParams : public UObject
    {
        DefineUnrealClass(UFortPlayerDBNORevivedParams, FortniteGame)
        DefineUFunction(SetParams)

    public:
        void SetParams(AFortPlayerPawn* RevivedPlayer, AController* RevivedBy)
        {
            Reflection::FParams Params(StaticFunction_SetParams());
            Params.Set(L"_RevivedPlayer", RevivedPlayer);
            Params.Set(L"_RevivedBy", RevivedBy);
            Params.Call(this);
        }
    };

    // The members of FGameplayEventData the revive's event fills in, read in place in a SendGameplayEventToActor
    // parameter (the struct holds refcounted handles, so Core leaves its copies to the engine).
    struct FReviveEventData
    {
        DefineUnrealStruct(FGameplayEventData, GameplayAbilities)
        DefineUProperty(AActor*, Instigator)
        DefineUProperty(AActor*, Target)
    };
}

// Not FindFunction: inside an AFortPlayerPawn member that name is UObject::FindFunction(FName), which takes the
// path as a function name of the pawn's class and finds nothing, without a word (#126).
static UFunction* FindFunctionByPath(const wchar_t* Path)
{
    UFunction* Function = FindObject<UFunction>(nullptr, Path);
    if (!Function)
    {
        UE_LOG(LogFortPlayerPawn, Error, TEXT("DBNO revive: %s not found"), Path);
    }
    return Function;
}

static UObject* DefaultOf(const wchar_t* ClassPath)
{
    UClass* Class = FindObject<UClass>(nullptr, ClassPath);
    return Class ? Class->GetDefaultObject() : nullptr;
}

static FGameplayTag TagNamed(const wchar_t* Name)
{
    return FGameplayTag{ FName(Name, FNAME_Find) };
}

// FScalableFloat::GetValueAtLevel: Value, scaled by its curve table row at Level when it has one.
static float GetValueAtLevel(const FScalableFloat& ScalableFloat, float Level)
{
    const float Value = ScalableFloat.Value;
    const FCurveTableRowHandle& Curve = ScalableFloat.Curve;
    UObject* CurveTable = Curve.CurveTable;
    if (!CurveTable)
    {
        return Value;
    }
    Reflection::FParams Params(FindFunctionByPath(L"/Script/Engine.DataTableFunctionLibrary:EvaluateCurveTableRow"), true);
    Params.Set(L"CurveTable", CurveTable);
    Params.Set(L"RowName", static_cast<FName>(Curve.RowName));
    Params.Set(L"InXY", Level);
    // EEvaluateCurveTableResult::RowFound is 0.
    UObject* Library = DefaultOf(L"/Script/Engine.DataTableFunctionLibrary");
    if (!Library || !Params.Call(Library) || Params.Take<uint8_t>(L"OutResult") != 0)
    {
        return Value;
    }
    return Value * Params.Take<float>(L"OutXY");
}

// 3.0 (CL-3901517) has EFortQuestObjectiveStatEvent::RevivePlayer, which Season 3's "Revive teammates" challenge
// counts (revive_athena_player: Athena.Playlist context, no target or source tags; Core-Backend #214). No sender of
// it is left in 3.0: ServerReviveFromDBNO_Implementation is stripped (Core's ReviveFromDBNO stands in) and the 11
// native stat event senders send no revive. The teammate who revived sends it: their current sub game's quest
// manager, the revived pawn and its tags as the target, their own source and context tags, once. A self revive is none.
static void SendRevivePlayerStatEvent(AFortPlayerControllerZone* Reviver, AFortPlayerPawn* Revived)
{
#if WITH_SERVER_CODE
    // Looked up by name: builds before it have no RevivePlayer event.
    const EFortQuestObjectiveStatEvent RevivePlayer{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"RevivePlayer") };
    UFortRegisteredPlayerInfo* PlayerInfo = Reviver ? static_cast<UFortRegisteredPlayerInfo*>(Reviver->MyPlayerInfo) : nullptr;
    if (static_cast<uint8_t>(RevivePlayer) == Reflection::InvalidEnumValue || !PlayerInfo)
    {
        return;
    }
    UFortQuestManager* QuestManager = Configuration::Get().IsBattleRoyale() ? PlayerInfo->GetAthenaQuestManager() : PlayerInfo->GetCampaignQuestManager();
    if (!QuestManager)
    {
        return;
    }
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    // The revived pawn's own tags, as the game's senders give a target's (its Homebase.Class: 11.00's XP table's
    // Popup_RevivedTeammate, AccoladeId_022_RevivePlayer, and revive_athena_player_swimming ask for it).
    FGameplayTagContainer TargetTags;
    UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(Revived), TargetTags);
    // 9.40's "Revive a Friend in different matches" (revive_athena_player_friend) asks for a friend among the squadmates
    // (ServerSendSquadFriend), as its "assist a friend" does of the eliminations' own senders.
    const FName FriendTag(L"Quest.Metadata.InitiatorIsSquadFriend", FNAME_Find);
    AFortPlayerStateAthena* const ReviverState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Reviver->PlayerState)));
    AFortPlayerStateAthena* const RevivedState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<APawn*>(Revived)->PlayerState)));
    if (!FriendTag.IsNone() && ReviverState && RevivedState && AFortPlayerStateAthena::HasFriendsInSquad())
    {
        const TArray<AFortPlayerStateAthena*>& Friends = ReviverState->FriendsInSquad;
        if (Friends.Contains(RevivedState))
        {
            SourceTags.AddTag(FGameplayTag{ FriendTag });
        }
    }
    QuestManager->SendStatEvent(RevivePlayer, Revived, TargetTags, SourceTags, ContextTags, 1, false);
#endif
}

void AFortPlayerPawn::ResetGameplayAttributes(const bool bIgnoreStatClamp)
{
    if (Finder::ResolveResetGameplayAttributesLive())
    {
        // A build whose function has no bIgnoreStatClamp ignores it.
        CallVirtual<void>(this, Natives::AFortPlayerPawn_ResetGameplayAttributesIndex, bIgnoreStatClamp);
    }
}

AActor* AFortPlayerPawn::GetVehicleActor() const
{
    // Before 9.10 the pawn's vehicle comes from GetVehicle (7.40 0x17D0910).
    UFunction* Function = FindStaticFunction_GetVehicleActor();
    if (!Function)
    {
        Function = FindStaticFunction_GetVehicle();
        const UProperty* const Result = Function ? Function->FindPropertyByName(FName(L"ReturnValue", FNAME_Find)) : nullptr;
        if (!Result || !Result->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty))
        {
            return nullptr;
        }
    }
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<AFortPlayerPawn*>(this)) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

void AFortPlayerPawn::ServerOnExitVehicle()
{
    Reflection::FParams Params(FindStaticFunction_ServerOnExitVehicle(), true);
    if (Params.Has(L"ExitForceBehavior"))
    {
        Params.Set(L"ExitForceBehavior", static_cast<uint8_t>(ETryExitVehicleBehavior::GetForceAlways()));
    }
    Params.Call(this);
}

bool AFortPlayerPawn::HasFloating()
{
    return FindStaticFunction_StartFloating() && FindStaticFunction_EndFloating() && FindStaticFunction_HasStartedFloating() && FindStaticFunction_IsInFloatingMovement();
}

void AFortPlayerPawn::StartFloating()
{
    Reflection::FParams Params(FindStaticFunction_StartFloating(), true);
    Params.Call(this);
}

void AFortPlayerPawn::EndFloating()
{
    Reflection::FParams Params(FindStaticFunction_EndFloating(), true);
    Params.Call(this);
}

bool AFortPlayerPawn::HasStartedFloating() const
{
    Reflection::FParams Params(FindStaticFunction_HasStartedFloating(), true);
    return Params.Call(const_cast<AFortPlayerPawn*>(this)) && Params.Take<bool>(L"ReturnValue");
}

bool AFortPlayerPawn::IsInFloatingMovement() const
{
    Reflection::FParams Params(FindStaticFunction_IsInFloatingMovement(), true);
    return Params.Call(const_cast<AFortPlayerPawn*>(this)) && Params.Take<bool>(L"ReturnValue");
}

AActor* AFortPlayerPawn::GetTetherPawn() const
{
    UFunction* Function = FindStaticFunction_GetTetherPawn();
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<AFortPlayerPawn*>(this)) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

bool AFortPlayerPawn::IsUsingPersonalVehicle() const
{
    UFunction* Function = FindStaticFunction_IsUsingPersonalVehicle();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<AFortPlayerPawn*>(this)) && Params.Take<bool>(L"ReturnValue");
}

// 21.40 0x14AA3D5E0 (non-virtual): the controller's TogglePersonalVehicle_Implementation hands the ride to the pawn. Compiled
// out of the older client builds with the RPC's body (FortPlayerControllerPersonalVehicle.cpp). There it also ends a skydive
// or a glide before the mount and sends the Ability event itself, which Core sends as the ability commits
// (UFortQuestManager::BindAbilityCommitted). 21.40 keeps the ride's spec handle on the pawn
// (PersonalVehicleAbilitySpecHandle, unreflected); Core finds the ride's spec by its ability instead, so the pawn's
// layout isn't needed. Each ride gets its own spec (see below, #302): the graph's other way off, activating it again while
// riding (state 2), isn't used, as retriggering a spec that is removed after its activation would clear it under the
// activation.
void AFortPlayerPawn::TogglePersonalVehicle(bool bOn, UFortPersonalVehicleItem* VehicleItem)
{
#if WITH_SERVER_CODE
    UFortPersonalVehicleItemDefinition* VehicleDefinition = VehicleItem ? Cast<UFortPersonalVehicleItemDefinition>(reinterpret_cast<UObject*>(VehicleItem->GetItemDefinitionBP())) : nullptr;
    UClass* AbilityClass = VehicleDefinition ? VehicleDefinition->PersonalVehicleAbility.LoadSynchronous() : nullptr;
    if (!AbilityClass || !AbilityClass->IsChildOf(UGameplayAbility::StaticClass()))
    {
        UE_LOG(LogFortPlayerPawn, Warning, TEXT("PersonalVehicle: %s asked for its personal vehicle, but its profile has none with an ability (%s)"), *GetName(),
            *(VehicleItem ? VehicleItem->GetName() : FString(L"no item")));
        return;
    }

    UAbilitySystemComponent* AbilitySystem = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(this);
    if (!AbilitySystem)
    {
        return;
    }

    // The ride going on: the vehicle ability's spec with an active instance.
    UObject* const AbilityDefault = AbilityClass->GetDefaultObject();
    UGameplayAbility* RidingInstance = nullptr;
    TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Specs.Num() && !RidingInstance; ++Index)
    {
        FGameplayAbilitySpec& Spec = Specs[Index];
        UGameplayAbility* const SpecAbility = Spec.Ability;
        const uint8_t ActiveCount = Spec.ActiveCount;
        if (SpecAbility != AbilityDefault || ActiveCount == 0)
        {
            continue;
        }
        TArray<UGameplayAbility*>& ReplicatedInstances = Spec.ReplicatedInstances;
        TArray<UGameplayAbility*>& NonReplicatedInstances = Spec.NonReplicatedInstances;
        for (TArray<UGameplayAbility*>* Instances : { &ReplicatedInstances, &NonReplicatedInstances })
        {
            for (UGameplayAbility* Instance : *Instances)
            {
                if (Instance && !RidingInstance)
                {
                    RidingInstance = Instance;
                }
            }
        }
    }

    if (!bOn)
    {
        // Off: cancel the ride. K2_OnEndAbility(bWasCancelled) cleans up (effect, attachment, delegates) and puts the graph
        // back in its idle state, on the server and on the rider's client; the ride's spec goes with the activation.
        if (RidingInstance)
        {
            RidingInstance->K2_CancelAbility();
            UE_LOG(LogFortPlayerPawn, Log, TEXT("PersonalVehicle: %s dismounts %s"), *GetName(), *AbilityClass->GetName());
        }
        return;
    }
    if (RidingInstance)
    {
        return;
    }

    // On: a new spec for each ride, FGameplayAbilitySpec(the ability's default object, level 1, no input, the vehicle item),
    // given and activated once, so it is removed when the ride ends (#302). A spec kept between rides keeps its instance and
    // the graph's state in it: damage or a weapon equip (OnPawnDamaged, OnEquippedWeapon -> ForceDismount) ends the ride on
    // the server only, the rider's client then ends its instance without bWasCancelled and leaves it in the riding state,
    // and from then on every activation the server starts is ended at once by the client's instance, which dismounts
    // instead. A new instance starts idle on both.
    UScriptStruct* SpecStruct = FGameplayAbilitySpec::StaticStruct();
    TArray<uint8_t> SpecStorage;
    SpecStorage.AddZeroed(SpecStruct->GetStructureSize());
    SpecStruct->InitializeStruct(SpecStorage.GetData());
    FGameplayAbilitySpec& Spec = *reinterpret_cast<FGameplayAbilitySpec*>(SpecStorage.GetData());
    FGameplayAbilitySpecHandle NewHandle;
    NewHandle.GenerateNewHandle();
    Spec.Handle = NewHandle;
    Spec.Ability = static_cast<UGameplayAbility*>(AbilityDefault);
    Spec.Level = 1;
    Spec.InputID = INDEX_NONE;
    Spec.SourceObject = VehicleItem;
    const FGameplayAbilitySpecHandle Handle = AbilitySystem->GiveAbilityAndActivateOnce(Spec);
    SpecStruct->DestroyStruct(SpecStorage.GetData());
    UE_LOG(LogFortPlayerPawn, Log, TEXT("PersonalVehicle: %s mounts %s (%s)%s"), *GetName(), *AbilityClass->GetName(), *VehicleItem->GetName(),
        Handle.IsValid() ? L"" : L" (activation failed)");
#endif
}

// FFortGameplayTags' Gameplay.Action.Player.InteractSearch (5.30 +0x430, 5.40 +0x440), as a container of that tag.
// Empty where the build has no such tag.
static const FGameplayTagContainer& InteractSearchTags()
{
    static const FGameplayTagContainer Tags = []
    {
        FGameplayTagContainer Container;
        const FName TagName(L"Gameplay.Action.Player.InteractSearch", FNAME_Find);
        if (!TagName.IsNone())
        {
            Container.AddTag(FGameplayTag{ TagName });
        }
        return Container;
    }();
    return Tags;
}

bool AFortPlayerPawn::StartItemInteractionAbility()
{
    UAbilitySystemComponent* const AbilitySystem = AbilitySystemComponent;
    const FGameplayTagContainer& Tags = InteractSearchTags();
    if (!AbilitySystem || Tags.Num() == 0)
    {
        return false;
    }
    return AbilitySystem->TryActivateAbilitiesByTag(Tags, true);
}

void AFortPlayerPawn::StopItemInteractionAbility()
{
    UAbilitySystemComponent* const AbilitySystem = AbilitySystemComponent;
    const FGameplayTagContainer& Tags = InteractSearchTags();
    if (!AbilitySystem || Tags.Num() == 0)
    {
        return;
    }
    AbilitySystem->CancelAbilities(&Tags, nullptr, nullptr);
}

bool AFortPlayerPawn::EquipLastWeapon()
{
    if (!Finder::ResolveAbilityWeaponLive(CurrentWeaponListOffset(), LastEquippedWeaponGUIDOffset()))
    {
        return false;
    }
    // 1.7.2 added a bool the game's own callers pass as false; 1.1 and 1.2 ignore it.
    return CallVirtual<bool>(this, Natives::AFortPlayerPawn_EquipLastWeaponIndex, false);
}

bool AFortPlayerPawn::SetStasisMode(uint8_t NewStasisMode)
{
    if (!Natives::AFortPlayerPawn_SetStasisMode)
    {
        return false;
    }
    Natives::AFortPlayerPawn_SetStasisMode(this, NewStasisMode);
    return true;
}

// 7.10 renamed LastEquippedWeaponGUID to LastEquippedWeaponOrGadgetGUID (EquipLastWeapon still reads it).
ptrdiff_t AFortPlayerPawn::LastEquippedWeaponGUIDOffset()
{
    if (Member_LastEquippedWeaponGUID.IsAvailable())
    {
        return Member_LastEquippedWeaponGUID.GetOffsetChecked();
    }
    // 8.40 (CL-6005771) no longer reflects it. Its EquipLastWeapon (0x1618A70) still reads it at +0x1510, 0x20 bytes
    // before VehicleInputComponent (+0x1530), as 7.10 to 8.30 lay it out (8.30: +0x14F8 and +0x1518).
    if (!Member_LastEquippedWeaponOrGadgetGUID.IsAvailable() && Member_VehicleInputComponent.IsAvailable())
    {
        return Member_VehicleInputComponent.GetOffsetChecked() - 0x20;
    }
    return Member_LastEquippedWeaponOrGadgetGUID.GetOffsetChecked();
}

UFortHero* AFortPlayerPawn::GetHero() const
{
    static const bool bWeak = []()
    {
        const UProperty* const Property = StaticClass() ? StaticClass()->FindPropertyByName(FName(L"Hero", FNAME_Find)) : nullptr;
        return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UWeakObjectProperty);
    }();
    return bWeak ? GetMember_Hero().Get() : reinterpret_cast<UFortHero* const&>(GetMember_Hero());
}

void AFortPlayerPawn::ReviveFromDBNO(AController* EventInstigator, UClass* ReviveGameplayEffectOverride)
{
#if WITH_SERVER_CODE
    // 1.8's AFortPlayerPawn::ServerReviveFromDBNO_Implementation (0x7FF160), step by step.
    // The native takes the pawn's IAbilitySystemInterface (+0x7C0), whose GetAbilitySystemComponent returns the
    // pawn's AbilitySystemComponent (1.8.1 0x62D5E0), and keeps it only as a UFortAbilitySystemComponent.
    static UClass* FortAbilitySystemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAbilitySystemComponent");
    UAbilitySystemComponent* AbilitySystem = AbilitySystemComponent;
    if (!AbilitySystem)
    {
        AbilitySystem = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(this);
    }
    if (AbilitySystem && (!FortAbilitySystemClass || !AbilitySystem->IsA(FortAbilitySystemClass)))
    {
        AbilitySystem = nullptr;
    }
    // The reviver must be a teammate who isn't down themselves; a self revive passes the pawn's own controller. The
    // interaction asked the same before it got here (the pawn's interact interface, 1.8.1 0x7E9840).
    const bool bCanRevive = CallVirtual<bool>(this, Natives::AFortPlayerPawn_CanReviveFromDBNOIndex, EventInstigator);
    if (!bCanRevive || !AbilitySystem)
    {
        UE_LOG(LogFort, Warning, TEXT("ReviveFromDBNO: %s can't revive %s (CanReviveFromDBNO %s, DBNO %s, ability system %s)"),
            *GetNameSafe(EventInstigator), *GetNameSafe(this), bCanRevive ? TEXT("yes") : TEXT("no"), bIsDBNO ? TEXT("yes") : TEXT("no"), *GetNameSafe(AbilitySystem));
        return;
    }

    const bool bSelfRevive = EventInstigator == static_cast<AController*>(Controller);
    UClass* ReviveEffect = bSelfRevive ? static_cast<UClass*>(SelfReviveGameplayEffect) : static_cast<UClass*>(TeammateReviveGameplayEffect);
    // 9.00+: the zone's game mode may have its own effect for a teammate's revive. BP_GameModeOutpost's is GE_IronCity_Revive
    // during a wargame: half of the health and shield instead of all of it. No native code of the shipping builds asks for
    // it, so this is the best guess at Epic's place.
    UWorld* const ReviveWorld = bSelfRevive ? nullptr : GetWorld();
    AFortGameModeZone* const ZoneGameMode = ReviveWorld ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(ReviveWorld->GetAuthGameMode())) : nullptr;
    if (UClass* const OverrideEffect = ZoneGameMode ? ZoneGameMode->GetTeammateReviveGameplayEffectOverride() : nullptr)
    {
        UE_LOG(LogFort, Log, TEXT("ReviveFromDBNO: %s is revived with %s's %s"), *GetNameSafe(this), *GetNameSafe(ZoneGameMode), *GetNameSafe(OverrideEffect));
        ReviveEffect = OverrideEffect;
    }
    // 11.00+: the effect ManualReviveFromDBNO's caller gave, over the pawn's own (21.40 keeps the parameter).
    if (ReviveGameplayEffectOverride)
    {
        UE_LOG(LogFort, Log, TEXT("ReviveFromDBNO: %s is revived with the caller's %s"), *GetNameSafe(this), *GetNameSafe(ReviveGameplayEffectOverride));
        ReviveEffect = ReviveGameplayEffectOverride;
    }
    if (!ReviveEffect)
    {
        UE_LOG(LogFort, Warning, TEXT("ReviveFromDBNO: %s has no %s revive effect"), *GetNameSafe(this), bSelfRevive ? TEXT("self") : TEXT("teammate"));
        return;
    }
    const auto Failed = [this, EventInstigator](const wchar_t* Step)
    {
        UE_LOG(LogFort, Warning, TEXT("ReviveFromDBNO: %s can't revive %s, %s failed"), *GetNameSafe(EventInstigator), *GetNameSafe(this), Step);
    };
    Reflection::FParams Context(FindFunctionByPath(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext"), true);
    if (!Context.Call(AbilitySystem))
    {
        Failed(TEXT("MakeEffectContext"));
        return;
    }
    Reflection::FParams Outgoing(FindFunctionByPath(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeOutgoingSpec"), true);
    if (!Outgoing.Set(L"GameplayEffectClass", ReviveEffect) || !Outgoing.Set(L"Level", 0.0f))
    {
        Failed(TEXT("MakeOutgoingSpec's GameplayEffectClass or Level"));
        return;
    }
    if (!Outgoing.CopyStruct(L"Context", Context.GetAddress(L"ReturnValue")))
    {
        Failed(TEXT("MakeOutgoingSpec's Context"));
        return;
    }
    if (!Outgoing.Call(AbilitySystem))
    {
        Failed(TEXT("MakeOutgoingSpec"));
        return;
    }
    // The handle's first member is its spec, null when the effect class is.
    const void* SpecHandle = Outgoing.GetAddress(L"ReturnValue");
    if (!SpecHandle || !*static_cast<void* const*>(SpecHandle))
    {
        UE_LOG(LogFort, Warning, TEXT("ReviveFromDBNO: %s made no spec of %s for %s"), *GetNameSafe(AbilitySystem), *GetNameSafe(ReviveEffect), *GetNameSafe(this));
        return;
    }

    if (Natives::AFortPawn_SetIsDBNOIndex >= 0)
    {
        CallVirtual<void>(this, Natives::AFortPawn_SetIsDBNOIndex, false);
    }
    else if (Natives::AFortPawn_SetIsDBNO)
    {
        // Tells OnDBNOStateChanged, which a store to the bit doesn't: from 8.51 AFortAthenaAIBotController::OnAgentDBNO
        // (10.40 0xFAA8F0) puts it in the brain's AIEvaluator_Global_DBNO, else a revived bot goes on as a downed one.
        Natives::AFortPawn_SetIsDBNO(this, false);
    }
    else
    {
        bIsDBNO = false;
    }
    bPlayedDying = false;

    // The revive effect (GE_Athena_Revive) overrides Healing with "ReviveHeal": what takes the pawn to the revive health.
    const float ReviveHealth = GetValueAtLevel(SetByCallerReviveHealth, 0.0f);
    UObject* AbilityLibrary = DefaultOf(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary");
    if (ReviveHealth > 0.0f && AbilityLibrary)
    {
        UFortHealthSet* Health = HealthSet;
        const float CurrentHealth = Health ? Health->Health.GetCurrentValue() : 0.0f;
        Reflection::FParams SetByCaller(FindFunctionByPath(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:AssignSetByCallerMagnitude"), true);
        if (!SetByCaller.CopyStruct(L"SpecHandle", SpecHandle) || !SetByCaller.Set(L"DataName", FName(L"ReviveHeal")) || !SetByCaller.Set(L"Magnitude", ReviveHealth - CurrentHealth)
            || !SetByCaller.Call(AbilityLibrary))
        {
            Failed(TEXT("AssignSetByCallerMagnitude (ReviveHeal)"));
        }
    }

    // No DBNO, so the box teammates revive through goes.
    Natives::AFortPlayerPawn_UpdateDBNOInteractCollision(this);

    Reflection::FParams Apply(FindFunctionByPath(L"/Script/GameplayAbilities.AbilitySystemComponent:BP_ApplyGameplayEffectSpecToSelf"), true);
    if (!Apply.CopyStruct(L"SpecHandle", SpecHandle) || !Apply.Call(AbilitySystem))
    {
        Failed(TEXT("BP_ApplyGameplayEffectSpecToSelf"));
    }

    // The DBNO abilities end (GAB_AthenaDBNO: Gameplay.Action.Player.DBNOAthena), and the AI forget the downed pawn.
    const FGameplayTag DBNOTag = TagNamed(L"Gameplay.Action.Player.DBNO");
    const FGameplayTag DBNOAthenaTag = TagNamed(L"Gameplay.Action.Player.DBNOAthena");
    FGameplayTagContainer DBNOTags;
    for (const FGameplayTag* Tag : { &DBNOTag, &DBNOAthenaTag })
    {
        if (Tag->IsValid())
        {
            CallVirtual<void>(this, Natives::AFortPawn_StopNativeActionIndex, Tag);
            DBNOTags.GameplayTags.Add(*Tag);
        }
    }
    if (Natives::AFortPawn_ForgetPawnForAllAI)
    {
        Natives::AFortPawn_ForgetPawnForAllAI(this);
    }
    Natives::UAbilitySystemComponent_CancelAbilities(AbilitySystem, &DBNOTags, nullptr, nullptr);

    // The timer that would have killed the pawn when it ran out.
    uint64_t& DBNOTimer = *reinterpret_cast<uint64_t*>(reinterpret_cast<uint8_t*>(this) + Natives::AFortPlayerPawn_DBNOTimerHandle);
    if (DBNOTimer)
    {
        Reflection::FParams ClearTimer(FindFunctionByPath(L"/Script/Engine.KismetSystemLibrary:K2_ClearAndInvalidateTimerHandle"), true);
        UObject* SystemLibrary = DefaultOf(L"/Script/Engine.KismetSystemLibrary");
        if (!SystemLibrary || !ClearTimer.Set(L"WorldContextObject", static_cast<UObject*>(this)) || !ClearTimer.Set(L"Handle", DBNOTimer) || !ClearTimer.Call(SystemLibrary))
        {
            Failed(TEXT("K2_ClearAndInvalidateTimerHandle (the DBNO timer)"));
        }
        DBNOTimer = 0;
    }

    // Getting up (GAB_AthenaDBNORevive triggers on Event.RevivedAthena).
    Reflection::FParams Event(FindFunctionByPath(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor"), true);
    FReviveEventData* Payload = static_cast<FReviveEventData*>(Event.GetAddress(L"Payload"));
    if (AbilityLibrary && Payload && Event.Set(L"Actor", static_cast<AActor*>(this)) && Event.Set(L"EventTag", static_cast<FGameplayTag>(EventReviveTag)))
    {
        Payload->Instigator = EventInstigator;
        Payload->Target = this;
        Event.Call(AbilityLibrary);
    }
    else
    {
        Failed(TEXT("SendGameplayEventToActor (EventReviveTag)"));
    }

    APawn* InstigatorPawn = EventInstigator ? static_cast<APawn*>(EventInstigator->Pawn) : nullptr;
    TriggerFeedbackEvent(FName(L"Resurrected"), Cast<AFortPawn>(InstigatorPawn), this, -1.0f);

    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState && GameState->MissionManager)
    {
        UObject* TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
        if (UFortPlayerDBNORevivedParams* Params = NewObject<UFortPlayerDBNORevivedParams>(TransientPackage, UFortPlayerDBNORevivedParams::StaticClass()))
        {
            Params->SetParams(this, EventInstigator);
            UFortMissionLibrary::ExecuteMissionEvent(this, FName(L"PlayerDBNORevived"), Params);
        }
    }

    AFortPlayerControllerZone* PlayerController = Cast<AFortPlayerControllerZone>(static_cast<AController*>(Controller));
    if (World && PlayerController)
    {
        // The client's revive (ClientOnPawnRevived), SelfRevives or RevivesFromTeammate, and the quickbar focus back.
        CallVirtual<void>(PlayerController, Natives::AFortPlayerControllerZone_OnPawnRevivedIndex, EventInstigator);
        if (Natives::AFortPlayerController_RefocusQuickBars)
        {
            Natives::AFortPlayerController_RefocusQuickBars(PlayerController, false);
        }
        // Save the World's death penalty takes durability off the weapons, except at the end of the zone.
        AFortGameMode* GameMode = Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode()));
        if (GameState && GameState->GameplayState != EFortGameplayState::GetEndOfZone() && GameMode && Natives::AFortPlayerControllerZone_ApplyResurrectDurabilityPenaltyIndex >= 0)
        {
            if (UFortGameDeathPenalty* DeathPenalty = GameMode->GetDeathPenaltyData())
            {
                const float Penalty = bSelfRevive ? DeathPenalty->SelfResurrectDurabilityPenalty : DeathPenalty->TeammateResurrectDurabilityPenalty;
                CallVirtual<void>(PlayerController, Natives::AFortPlayerControllerZone_ApplyResurrectDurabilityPenaltyIndex, Penalty);
            }
        }
    }

    AFortPlayerControllerZone* Reviver = bSelfRevive ? nullptr : Cast<AFortPlayerControllerZone>(EventInstigator);
    UObject* ReviverStats = Reviver ? static_cast<UObject*>(Reviver->StatManager) : nullptr;
    if (ReviverStats && Natives::UStatManager_FindStat && Natives::FStat_Increment)
    {
        // The end-of-match screen's Revives (AFortPlayerController::SendMatchStatsForPlayer). 1.10's change takes the
        // amount as a double.
        if (void* Stat = Natives::UStatManager_FindStat(ReviverStats, FName(L"TeammateRevives"), 3))
        {
            if (Natives::FStat_bDoubleAmount)
            {
                reinterpret_cast<void (*)(void*, double, uint8_t)>(Natives::FStat_Increment)(Stat, 1.0, 0);
            }
            else
            {
                Natives::FStat_Increment(Stat, 1, 0);
            }
        }
    }

    SendRevivePlayerStatEvent(Reviver, this);
    // 15.50's Bodyguard. Best guess at the place: the component's OnPlayerRevived has no caller left.
    if (UBodyguardPlayerComponent* const Bodyguard = UBodyguardPlayerComponent::FindFor(static_cast<AController*>(Controller)))
    {
        Bodyguard->OnPlayerRevived(EventInstigator);
    }

    UE_LOG(LogFort, Log, TEXT("ReviveFromDBNO: %s revived %s to %.0f health"), *GetNameSafe(EventInstigator), *GetNameSafe(this), ReviveHealth);
#endif
}

// AFortPlayerPawnAthena's part of the revive, after AFortPlayerPawn's: ServerReviveFromDBNO_Implementation's tail, and
// ManualReviveFromDBNO's when its 11.00+ effect override takes the revive past the RPC's (21.40) parameters.
static void EndAthenaReviveFromDBNO(AFortPlayerPawn* Pawn, AController* EventInstigator)
{
    AFortPlayerPawnAthena* AthenaPawn = Cast<AFortPlayerPawnAthena>(Pawn);
    if (!AthenaPawn || Pawn->bIsDBNO)
    {
        return;
    }

    // From 6.00 the squad sees the player down for as long as their player state's death info holds the knock
    // (HasDeathInfoSquadStates: the team member widget reads its bInitialized && bDBNO, not the pawn), which the pawn's
    // StartDBNO stored. The revive is what ends it, and this override is stripped with it (6.20: AFortPlayerPawnAthena
    // slot 0x198 is the shared empty function, as AFortPlayerPawn's): in 6.00 and 6.20 only RespawnPlayerAfterDeath and
    // the player state's Reset clear the death info, and neither runs for a revive. Left as it was, a revived player
    // stood up while their squad's HUD kept showing them down (CoreV2 #425) until they died or came back. A death info
    // without bDBNO is a death's or none, and stays.
    AFortPlayerStateAthena* AthenaState = AFortPlayerStateAthena::HasDeathInfoSquadStates() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Pawn->PlayerState))) : nullptr;
    if (AthenaState && AthenaState->DeathInfo.bDBNO)
    {
        AthenaState->ClearDeathInfo();
        UE_LOG(LogFort, Log, TEXT("ServerReviveFromDBNO: %s's death info cleared (bDBNO %s, bInitialized %s), the squad no longer sees them down"), *GetNameSafe(Pawn),
            AthenaState->DeathInfo.bDBNO ? TEXT("true") : TEXT("false"), AthenaState->DeathInfo.bInitialized ? TEXT("true") : TEXT("false"));
    }

    // AFortPlayerPawnAthena's override (1.8 0x44B4F0) then ends the pawn's "being revived" state once it's up: no
    // revivers, no Gameplay.Status.DBNOBeingRevived tag, no GameplayCue.Athena.Player.BeingRevivedFromDBNO.
    // ServerDBNOReviveInterrupted_Implementation does exactly that when its last reviver stops, without using the
    // controller it runs on.
    if (Natives::AFortPlayerControllerAthena_ServerDBNOReviveInterruptedIndex < 0)
    {
        return;
    }
    AFortPlayerControllerAthena* AthenaController = Cast<AFortPlayerControllerAthena>(EventInstigator);
    if (!AthenaController)
    {
        AthenaController = Cast<AFortPlayerControllerAthena>(static_cast<AController*>(Pawn->Controller));
    }
    if (!AthenaController)
    {
        AthenaController = static_cast<AFortPlayerControllerAthena*>(AFortPlayerControllerAthena::StaticClass()->GetDefaultObject());
    }
    AthenaPawn->DBNORevivalStacking = 1;
    CallVirtual<void>(AthenaController, Natives::AFortPlayerControllerAthena_ServerDBNOReviveInterruptedIndex, AthenaPawn);
}

void AFortPlayerPawn::ServerReviveFromDBNO_Implementation(AController* EventInstigator)
{
    UE_LOG(LogFort, Log, TEXT("ServerReviveFromDBNO: %s revives %s"), *GetNameSafe(EventInstigator), *GetNameSafe(this));
    ReviveFromDBNO(EventInstigator, nullptr);
    EndAthenaReviveFromDBNO(this, EventInstigator);
}

void AFortPlayerPawn::SetLastEquippedWeaponOrGadget(const UFortItem* Item, const UFortWorldItemDefinition* ItemDefinition)
{
#if WITH_SERVER_CODE
    // 9.01's body (CL-6428087 0x1771560: on the server, a valid GUID replaces LastEquippedWeaponOrGadgetGUID), given the
    // item instead of its GUID as 9.10 passes it. 9.10's EquipLastWeapon (0x17C44F0) first tries the new TempWeaponsStack,
    // which no code left in the build fills, then this GUID.
    (void)ItemDefinition;
    const UFortWorldItem* WorldItem = Cast<UFortWorldItem>(const_cast<UFortItem*>(Item));
    if (Role != ROLE_Authority || !WorldItem)
    {
        return;
    }
    const FFortItemEntry& Entry = WorldItem->ItemEntry;
    const FGuid Guid = Entry.ItemGuid;
    if (Guid.IsValid())
    {
        *reinterpret_cast<FGuid*>(reinterpret_cast<uint8_t*>(this) + LastEquippedWeaponGUIDOffset()) = Guid;
    }
#endif
}

void AFortPlayerPawn::SetLastEquippedWeaponOrGadgetHK(AFortPlayerPawn* This, const UFortItem* Item, const UFortWorldItemDefinition* ItemDefinition)
{
    This->SetLastEquippedWeaponOrGadget(Item, ItemDefinition);
}

void AFortPlayerPawn::HookLastEquippedWeaponVTables()
{
    // 9.10 (CL-6639283): slot 0x1E2. Builds that keep it (9.01 and earlier take the GUID) are left alone.
    const int32_t Index = Finder::SetLastEquippedWeaponOrGadgetSlot();
    if (Index < 0)
    {
        return;
    }
    UObject* PawnDefault = StaticClass()->GetDefaultObject(false);
    void* const Stub = PawnDefault ? (*reinterpret_cast<void***>(PawnDefault))[Index] : nullptr;
    for (TObjectIterator<UClass> It; It && Stub; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stub)
        {
            Hooks::SwapVTable(L"AFortPlayerPawn::SetLastEquippedWeaponOrGadget", VTable, Index, reinterpret_cast<void*>(&SetLastEquippedWeaponOrGadgetHK));
        }
    }
}

// Save the World, 14.00 on. An emote's montage swaps the pickaxe in the controller's loadout (Wolverine's claws: the 14.60
// notifies 0x1F299E0 and 0x1F2E100, FortAnimNotify(State)_SwapEquippedItem). The pawn gives the harvesting tool the loadout's
// look only as it spawns the weapon (0x2ABF3E0) and keeps the weapon an item already has, so the tool kept its old look (#1300).
// Best guess: SetCosmeticLoadout (0x2B970A0) leaves a "pickaxe changed" bit on the controller (+0x14AD, 2) on the server only,
// which nothing in the exe reads, so what replaced the weapon is stripped. The emote's end (MovingEmoteStopped) stands in for
// it: the montage holsters the weapon until then. The pawn's cosmetics delegate (+0x18F0) only fires when variants differ.
void AFortPlayerPawn::RefreshHarvestingToolCosmetic()
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !AFortPlayerPawnAthena::HasBaseCosmeticLoadout() || !AFortWeapon::HasCosmeticOverrideWeaponData()
        || IsA(AFortPlayerPawnAthena::StaticClass()))
    {
        return;
    }
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Controller)));
    if (!PlayerController || IsDead())
    {
        return;
    }
    // Declared on the Battle Royale controller, a member of AFortPlayerController (14.60 +0x1948).
    const FFortAthenaLoadout* const Loadout = reinterpret_cast<AFortPlayerControllerAthena*>(PlayerController)->GetCosmeticLoadout();
    UAthenaPickaxeItemDefinition* const Pickaxe = Loadout ? static_cast<UAthenaPickaxeItemDefinition*>(Loadout->Pickaxe) : nullptr;
    UFortWeaponItemDefinition* const PickaxeWeapon = Pickaxe ? static_cast<UFortWeaponItemDefinition*>(Pickaxe->WeaponDefinition) : nullptr;
    if (!PickaxeWeapon)
    {
        return;
    }
    TArray<AFortWeapon*>& Weapons = CurrentWeaponList;
    for (int32_t Index = Weapons.Num() - 1; Index >= 0; --Index)
    {
        AFortWeapon* const Weapon = Weapons[Index];
        UFortWeaponItemDefinition* const Tool = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
        UFortWeaponItemDefinition* const Look = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->CosmeticOverrideWeaponData) : nullptr;
        if (!Tool || Look == PickaxeWeapon || Tool->ItemType != EFortItemType::GetWeaponHarvest())
        {
            continue;
        }
        const FGuid ItemGuid = Weapon->ItemEntryGuid;
        const bool bHeld = static_cast<AFortWeapon*>(CurrentWeapon) == Weapon;
        // Out of the list, as the game's own cleanup of an ability's weapon does it; it is gone once the client holds the new one.
        Weapons.RemoveAt(Index);
        Weapon->SetLifeSpan(3.0f);
        AFortPlayerControllerPvE* const ControllerPvE = Cast<AFortPlayerControllerPvE>(reinterpret_cast<UObject*>(PlayerController));
        if (ControllerPvE && Finder::IsCampaignPickaxeFromLoadout())
        {
            // The item follows the loadout too; the client equips the new one.
            ControllerPvE->RefreshHarvestingWeapon();
        }
        else if (bHeld)
        {
            EquipWeaponDefinition(Tool, ItemGuid);
        }
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Item swap: %s's harvesting tool looks like %s, not %s%s"), *PlayerController->GetName(), *PickaxeWeapon->GetName(), *GetNameSafe(Look),
            bHeld ? TEXT("") : TEXT(", from its next equip"));
        break;
    }
#endif
}

void AFortPlayerPawn::HookVTables()
{
    // 1.8.1 (CL-3729133) strips ServerReviveFromDBNO_Implementation, the server half of every DBNO revive: a teammate's
    // interaction, the BlueprintAuthorityOnly ReviveFromDBNO and the RPC all reach the shared empty function, so the
    // downed player never gets up. Builds that keep it (1.7.2, 1.8) are left alone.
    UFunction* ServerReviveFromDBNO = FindStaticFunction_ServerReviveFromDBNO();
    const int32_t Index = ServerReviveFromDBNO ? Finder::ImplementationIndex(ServerReviveFromDBNO) : -1;
    UObject* PawnDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** PawnVTable = PawnDefault ? *reinterpret_cast<void***>(PawnDefault) : nullptr;
    if (Index < 0 || !PawnVTable)
    {
        UE_LOG(LogFortPlayerPawn, Error, TEXT("Finder: AFortPlayerPawn::ServerReviveFromDBNO_Implementation slot not found"));
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(PawnVTable[Index])))
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::ServerReviveFromDBNO_Implementation (slot 0x%X) is native in this build"), Index);
        return;
    }
    if (!Finder::ResolveDBNOReviveLive(IsDBNOOffset(), AFortPlayerController::QuickBarsOffset()))
    {
        UE_LOG(LogFortPlayerPawn, Error, TEXT("DBNO revive: ServerReviveFromDBNO_Implementation is stripped and can't be restored, downed players won't get up"));
        return;
    }

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            Hooks::SwapVTable(L"AFortPlayerPawn::ServerReviveFromDBNO_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerReviveFromDBNO_ImplementationHK));
            bServerReviveRestored = true;
        }
    }
    UE_LOG(LogFortPlayerPawn, Log, TEXT("DBNO revive: %s"), AFortPlayerStateAthena::HasDeathInfoSquadStates()
        ? L"the squad sees a player down from their player state's death info (6.00+), which the revive clears"
        : L"the squad sees a player down from their pawn's bIsDBNO, the revive leaves the death info as it is");
}

void AFortPlayerPawn::ServerReviveFromDBNO_ImplementationHK(AFortPlayerPawn* This, AController* EventInstigator)
{
    This->ServerReviveFromDBNO_Implementation(EventInstigator);
}

#if WITH_SERVER_CODE
// The zipline the pawn's zipline ability last took on the server, in OutZipline, and whether that ability sends the ride's
// quest event itself; false when no ability of the pawn has a Zipline.
static bool FindZiplineOfAbility(AFortPlayerPawn* Pawn, AActor*& OutZipline, bool& bOutSendsEvent)
{
    UAbilitySystemComponent* const AbilitySystem = Pawn->AbilitySystemComponent;
    if (!AbilitySystem)
    {
        return false;
    }
    TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t SpecIndex = 0; SpecIndex < Specs.Num(); ++SpecIndex)
    {
        FGameplayAbilitySpec& Spec = Specs[SpecIndex];
        TArray<UGameplayAbility*>& Replicated = Spec.ReplicatedInstances;
        TArray<UGameplayAbility*>& NonReplicated = Spec.NonReplicatedInstances;
        for (TArray<UGameplayAbility*>* Instances : { &Replicated, &NonReplicated })
        {
            for (UGameplayAbility* Instance : *Instances)
            {
                UObject* const Ability = reinterpret_cast<UObject*>(Instance);
                UProperty* const Property = Ability ? Ability->GetClass()->FindPropertyByName(FName(L"Zipline", FNAME_Find)) : nullptr;
                if (Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty))
                {
                    OutZipline = *Property->ContainerPtrToValuePtr<AActor*>(Ability);
                    bOutSendsEvent = Ability->GetClass()->FindFunctionByName(FName(L"CheckForQuestProgress", FNAME_Find)) != nullptr;
                    return true;
                }
            }
        }
    }
    return false;
}

// "Use a Zipline" (ComplexCustom, source tag Gameplay.Action.Player.Ziplining) and 13.00's ride-each-zipline quest (the
// zipline's own tags as the target's). Epic sends the event from GA_Athena_ZipLine_Smash's CheckForQuestProgress, on the
// server's run of the client's predicted ability (LocalPredicted: the client's ServerTryActivateAbilityWithEventData). In a
// live 13.00 match that event never came for a ride, and why isn't known, so the ride sends it when the ability doesn't.
static void SendRideStatEvent(AFortPlayerPawn* Pawn, UFortQuestManager* QuestManager, AActor* RideZipline)
{
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Zipline: %s rides %s, the ability didn't run here, so the ride sends the quest event"), *Pawn->GetName(),
        RideZipline ? *RideZipline->GetName() : L"an unknown zipline");
    FGameplayTagContainer AdditionalSourceTags;
    AdditionalSourceTags.AddTag(FGameplayTag{ FName(L"Gameplay.Action.Player.Ziplining") });
    FGameplayTagContainer TargetTags;
    UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(RideZipline), TargetTags);
    bool QuestActive = false;
    bool QuestCompleted = false;
    QuestManager->SendComplexCustomStatEvent(nullptr, AdditionalSourceTags, TargetTags, QuestActive, QuestCompleted, 1);
}

static void SendZipliningStatEvent(AFortPlayerPawn* Pawn, AActor* RideZipline)
{
    AActor* AbilityZipline = nullptr;
    bool bAbilitySendsEvent = false;
    const FName ZipliningTag(L"Gameplay.Action.Player.Ziplining", FNAME_Find);
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)));
    UFortRegisteredPlayerInfo* const PlayerInfo = PlayerController ? static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) : nullptr;
    UFortQuestManager* const QuestManager = PlayerInfo && Configuration::Get().IsBattleRoyale() ? PlayerInfo->GetAthenaQuestManager() : nullptr;
    if (!QuestManager || ZipliningTag.IsNone() || !UFortQuestManager::StaticFunction_SendComplexCustomStatEvent() || !FindZiplineOfAbility(Pawn, AbilityZipline, bAbilitySendsEvent))
    {
        return;
    }
    if (!bAbilitySendsEvent)
    {
        // An ability without CheckForQuestProgress: only the zipline it noted tells that it ran.
        if (!AbilityZipline || (RideZipline && AbilityZipline != RideZipline))
        {
            SendRideStatEvent(Pawn, QuestManager, RideZipline);
        }
        return;
    }
    // The ability keeps its Zipline after the ride (13.00 and 13.20 never clear it), so that can't tell a second ride on
    // the same line from the first: its event does. The client asks for the ability before it sends the ride's state, but
    // the two calls are different actors', so the ability's may still come after this one.
    if (QuestManager->TakeZipliningStatEvent())
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Zipline: %s rides %s, the ability ran here and sent the quest event"), *Pawn->GetName(), RideZipline ? *RideZipline->GetName() : L"an unknown zipline");
        return;
    }
    UWorld* const World = Pawn->GetWorld();
    if (!World)
    {
        return;
    }
    constexpr float AbilityEventWait = 1.0f;
    const FWeakObjectPtr WeakPawn(reinterpret_cast<UObject*>(Pawn));
    const FWeakObjectPtr WeakManager(QuestManager);
    const FWeakObjectPtr WeakZipline(reinterpret_cast<UObject*>(RideZipline));
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakPawn, WeakManager, WeakZipline]()
    {
        AFortPlayerPawn* const RidingPawn = Cast<AFortPlayerPawn>(WeakPawn.Get());
        UFortQuestManager* const RiderQuests = Cast<UFortQuestManager>(WeakManager.Get());
        if (RidingPawn && RiderQuests && !RiderQuests->TakeZipliningStatEvent())
        {
            SendRideStatEvent(RidingPawn, RiderQuests, reinterpret_cast<AActor*>(WeakZipline.Get()));
        }
    }), AbilityEventWait, false);
}
#endif

void AFortPlayerPawn::ServerSendZiplineState_Implementation(const FZiplinePawnState& InZiplineState)
{
#if WITH_SERVER_CODE
    // 7.10's (0x129AAB0): the client's state, when newer than the server's (its AuthoritativeValue, which the client raises
    // with each change), replaces the server's; a jump off the line launches the pawn; then OnRep_ZiplineState, which
    // puts the pawn in (or out of) the zipline movement on the server too.
    FZiplinePawnState& State = ZiplineState;
    UScriptStruct* const StateStruct = FZiplinePawnState::StaticStruct();
    if (StateStruct && InZiplineState.AuthoritativeValue > State.AuthoritativeValue)
    {
        // 7.20's two times are RepSkip, so the RPC doesn't carry them: they are kept, and set as the client's own begin
        // (0x136F89D: the world's time) and end (0x1373B98: the time for a jump, else -1) set them.
        const bool bWasZiplining = State.bIsZiplining;
        const bool bHasRideTimes = FZiplinePawnState::HasRideTimes();
        const float Began = bHasRideTimes ? static_cast<float>(State.TimeZipliningBegan) : 0.0f;
        const float EndedFromJump = bHasRideTimes ? static_cast<float>(State.TimeZipliningEndedFromJump) : 0.0f;
        FMemory::Memcpy(&State, &InZiplineState, StateStruct->GetStructureSize());
        UWorld* World = GetWorld();
        const float Now = World ? World->GetTimeSeconds() : 0.0f;
        if (bHasRideTimes)
        {
            State.TimeZipliningBegan = State.bIsZiplining && !bWasZiplining ? Now : Began;
            State.TimeZipliningEndedFromJump = bWasZiplining && !State.bIsZiplining ? (State.bJumped ? Now : -1.0f) : EndedFromJump;
        }
        if (State.bIsZiplining && !bWasZiplining)
        {
            SendZipliningStatEvent(this, FZiplinePawnState::HasZipline() ? static_cast<AActor*>(State.Zipline) : nullptr);
        }
        if (!State.bIsZiplining && State.bJumped && HasZiplineJump())
        {
            // The jump off (7.10 0x1277A90; 7.20's AFortPlayerPawn::ForceLaunchPlayerZiplining, 0x1373840): the pawn's
            // velocity along the ground times ZiplineJumpDampening, each axis within 750, and ZiplineJumpStrength up; the
            // Z override only when falling; no fall damage skipped, the feedback event played. Both are curve table rows
            // the game evaluates with FCurveTableRowHandle::Eval, each 0 when its row isn't found (CoreV2 #419: read as
            // FScalableFloat, the member lookup failed and the server stopped at the first jump off a zipline).
            const FVector Velocity = GetVelocity();
            const wchar_t* const Context = L"AFortPlayerPawn::ForceLaunchPlayerZiplining";
            float Dampening = 0.0f;
            ZiplineJumpDampening.Eval(0.0f, &Dampening, Context);
            float Strength = 0.0f;
            ZiplineJumpStrength.Eval(0.0f, &Strength, Context);
            const FVector Launch(FMath::Clamp(Dampening * Velocity.X, -750.0f, 750.0f), FMath::Clamp(Dampening * Velocity.Y, -750.0f, 750.0f), Strength);
            LaunchCharacterJump(Launch, false, Velocity.Z < 0.0f, false, true);
        }
    }
    // OnRep_ZiplineState is a native function on 7.20, not a UFunction.
    if (UFunction* OnRep = FindStaticFunction_OnRep_ZiplineState())
    {
        Reflection::FParams Params(OnRep, true);
        Params.Call(this);
    }
    else if (Natives::AFortPlayerPawn_OnRep_ZiplineState)
    {
        Natives::AFortPlayerPawn_OnRep_ZiplineState(this);
    }
#endif
}

void AFortPlayerPawn::ServerSendZiplineState_ImplementationHK(AFortPlayerPawn* This, const FZiplinePawnState& InZiplineState)
{
    This->ServerSendZiplineState_Implementation(InZiplineState);
}

#if WITH_SERVER_CODE
// A pawn's last failsafe tick below the landscape: where it was, and when.
struct FUnderLandscapeSample
{
    float Height = 0.0f;
    float Time = 0.0f;
};

// Core's: only pawns that fell below the landscape at their last failsafe tick are in it.
static TMap<FWeakObjectPtr, FUnderLandscapeSample> UnderLandscapeSamples;

// 15.00's sand tunnelling (GA_SurfaceChange_Sand_Burrowed) moves the pawn inside the landscape. No build before has the tag.
static bool IsBurrowedInSand(AFortPlayerPawn* Pawn)
{
    const FName BurrowedTagName(L"Gameplay.Status.Sand.Burrowed", FNAME_Find);
    const UAbilitySystemComponent* const AbilitySystem = BurrowedTagName.IsNone() ? nullptr : UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Pawn);
    if (!AbilitySystem)
    {
        return false;
    }
    FGameplayTagContainer OwnedTags;
    AbilitySystem->GetOwnedGameplayTags(OwnedTags);
    return OwnedTags.HasTag(FGameplayTag{ BurrowedTagName });
}

// The pawn falls (not on its glider, in a vehicle or in the sand) with the landscape above it and nothing below.
static bool IsFallingUnderLandscape(AFortPlayerPawn* Pawn, const FVector& TestLocation, float& OutLandscapeHeight)
{
    constexpr uint8_t MOVE_Falling = 3;
    constexpr float TraceHeight = 200000.0f;
    constexpr int32_t MaxActorsAbove = 16;
    static UClass* const LandscapeClass = FindObject<UClass>(nullptr, L"/Script/Landscape.LandscapeProxy");
    UCharacterMovementComponent* const Movement = static_cast<ACharacter*>(static_cast<APawn*>(Pawn))->CharacterMovement;
    if (!LandscapeClass || !Movement || static_cast<uint8_t>(Movement->MovementMode) != MOVE_Falling || Pawn->GetVehicleActor())
    {
        return false;
    }
    const AFortPlayerPawnAthena* const AthenaPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Pawn));
    if ((AthenaPawn && AFortPlayerPawnAthena::HasIsSkydiving() && (AthenaPawn->bIsSkydiving || AthenaPawn->bIsParachuteOpen)) || IsBurrowedInSand(Pawn))
    {
        return false;
    }
    FVector Ground;
    if (UKismetSystemLibrary::LineTraceSingle(Pawn, TestLocation, FVector(TestLocation.X, TestLocation.Y, TestLocation.Z - TraceHeight), 0, false, true, Ground))
    {
        return false;
    }
    // The heightfield is hit from above only, past whatever stands on it.
    TArray<AActor*> ActorsAbove;
    ActorsAbove.Add(Pawn);
    for (int32_t Try = 0; Try < MaxActorsAbove; ++Try)
    {
        UObject* HitActor = nullptr;
        UObject* HitComponent = nullptr;
        if (!UKismetSystemLibrary::LineTraceSingle(Pawn, FVector(TestLocation.X, TestLocation.Y, TestLocation.Z + TraceHeight), TestLocation, 0, false, true, Ground, HitActor, HitComponent, nullptr,
            ActorsAbove) || !HitActor)
        {
            return false;
        }
        if (HitActor->IsA(LandscapeClass))
        {
            OutLandscapeHeight = Ground.Z;
            return true;
        }
        ActorsAbove.Add(static_cast<AActor*>(HitActor));
    }
    return false;
}
#endif

void AFortPlayerPawn::LandscapeFailsafeKill(uint8_t UnderLandscapeFailsafe)
{
#if WITH_SERVER_CODE
    // Best guess: the body is in no build (21.40 0x14AA07440 is empty too). Known are its caller (every 10 s, each living
    // player), its death (Gameplay.Effect.InstantDeath.Environment.UnderLandscape, EDeathCause::
    // InstantEnvironmentalUnderLandscape) and what its analytics event names: TestLocation, Depth, CanKill, Settings.
    // Epic's depths aren't known, and players do stand below the landscape (caves, vaults, bunkers), so only one who falls
    // with the landscape above and nothing below is killed. Core's caution, not Epic's: two ticks in a row must find that,
    // the second clearly lower, as a player can float below the island in a live event's level.
    constexpr float MaxSampleAge = 15.0f;
    constexpr float MinFall = 1000.0f;
    const UWorld* const World = GetWorld();
    const FName DeathTagName(L"Gameplay.Effect.InstantDeath.Environment.UnderLandscape", FNAME_Find);
    if (!World || DeathTagName.IsNone())
    {
        return;
    }
    const FWeakObjectPtr WeakPawn(reinterpret_cast<UObject*>(this));
    const FVector TestLocation = GetTransform().GetLocation();
    float LandscapeHeight = 0.0f;
    if (!IsFallingUnderLandscape(this, TestLocation, LandscapeHeight))
    {
        UnderLandscapeSamples.Remove(WeakPawn);
        return;
    }
    const float Now = World->GetTimeSeconds();
    const FUnderLandscapeSample* const Last = UnderLandscapeSamples.Find(WeakPawn);
    if (Last && Now - Last->Time <= MaxSampleAge && Last->Height - TestLocation.Z >= MinFall)
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("LandscapeFailsafeKill: %s falls below the landscape (%.0f) with nothing under it, at %.0f and %.1f s before at %.0f (failsafe %d)"), *GetName(),
            LandscapeHeight, TestLocation.Z, Now - Last->Time, Last->Height, static_cast<int32_t>(UnderLandscapeFailsafe));
        UnderLandscapeSamples.Remove(WeakPawn);
        ForceKillWithReason(FGameplayTag{ DeathTagName }, nullptr, nullptr);
        return;
    }
    // A pawn that went away has no tick to drop its own.
    for (auto It = UnderLandscapeSamples.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid())
        {
            It.RemoveCurrent();
        }
    }
    UnderLandscapeSamples.Add(WeakPawn, FUnderLandscapeSample{ TestLocation.Z, Now });
#endif
}

static void LandscapeFailsafeKillCall(AFortPlayerPawn* Pawn, uint8_t UnderLandscapeFailsafe)
{
    if (Pawn)
    {
        Pawn->LandscapeFailsafeKill(UnderLandscapeFailsafe);
    }
}

// 16.00: the pawn's IsDead, whose answer the tick no longer uses, then the kill it asked it for (2: 15.10's argument).
static bool (*OriginalLandscapeFailsafeIsDead)(AFortPlayerPawn* Pawn) = nullptr;

static bool LandscapeFailsafeIsDeadCall(AFortPlayerPawn* Pawn)
{
    const bool bIsDead = OriginalLandscapeFailsafeIsDead(Pawn);
    if (!bIsDead)
    {
        LandscapeFailsafeKillCall(Pawn, 2);
    }
    return bIsDead;
}

void AFortPlayerPawn::HookCallSites()
{
#if WITH_SERVER_CODE
    if (uint8_t* const Call = Finder::LandscapeFailsafeKillCall())
    {
        Hooks::RedirectCall(L"AFortGameModeZone::LandscapeFailsafeKillTick -> AFortPlayerPawn::LandscapeFailsafeKill", Call, reinterpret_cast<void*>(&LandscapeFailsafeKillCall));
    }
    else if (uint8_t* const IsDeadCall = Finder::LandscapeFailsafeIsDeadCall())
    {
        OriginalLandscapeFailsafeIsDead = reinterpret_cast<bool (*)(AFortPlayerPawn*)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(IsDeadCall), 1, 5));
        Hooks::RedirectCall(L"AFortGameModeZone::LandscapeFailsafeKillTick -> AFortPlayerPawn::LandscapeFailsafeKill", IsDeadCall, reinterpret_cast<void*>(&LandscapeFailsafeIsDeadCall));
    }
#endif
}

void AFortPlayerPawn::HookZiplineVTables()
{
#if WITH_SERVER_CODE
    // 7.20 (CL-4727874) strips ServerSendZiplineState_Implementation (slot 0x1BA, the shared empty function in
    // AFortPlayerPawn, AFortPlayerPawnAthena and AFortRemoteControlledPawnAthena), the server half of every zipline ride:
    // the server never took the rider's state, so it kept them in walking movement (corrections, other players not seeing
    // the ride, no launch off the line). 7.00 and 7.10 keep it (7.10 0x129AAB0) and are left alone.
    UFunction* SendZiplineState = FindStaticFunction_ServerSendZiplineState();
    const int32_t Index = SendZiplineState ? Finder::ImplementationIndex(SendZiplineState) : -1;
    UObject* PawnDefault = Index >= 0 && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** PawnVTable = PawnDefault ? *reinterpret_cast<void***>(PawnDefault) : nullptr;
    if (!PawnVTable)
    {
        if (SendZiplineState)
        {
            UE_LOG(LogFortPlayerPawn, Error, TEXT("Finder: AFortPlayerPawn::ServerSendZiplineState_Implementation slot not found"));
        }
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(PawnVTable[Index])))
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::ServerSendZiplineState_Implementation (slot 0x%X) is native in this build"), Index);
        return;
    }
    if (!FZiplinePawnState::StaticStruct() || (!FindStaticFunction_OnRep_ZiplineState() && !Finder::ResolveZiplineStateLive()))
    {
        UE_LOG(LogFortPlayerPawn, Error, TEXT("Zipline: ServerSendZiplineState_Implementation is stripped and FZiplinePawnState or OnRep_ZiplineState wasn't found, so the server never takes a zipline ride"));
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            Hooks::SwapVTable(L"AFortPlayerPawn::ServerSendZiplineState_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerSendZiplineState_ImplementationHK));
        }
    }
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Zipline: ServerSendZiplineState_Implementation (slot 0x%X) is stripped, restored%s"), Index,
        FindStaticFunction_LaunchCharacterJump() ? L"" : L" without the jump's launch (no LaunchCharacterJump)");
#endif
}

namespace
{
    // The pawn's override stacks: AFortPlayerPawn keeps them in members the build doesn't reflect (6.21 +0x1780, cleared
    // by its constructor 0x121C5E0 next to AnimBPOverride +0x1798 and OriginalAnimBP +0x17A0), so Core keeps them per
    // pawn, checked against a weak pointer so a new pawn at a freed one's address starts empty.
    struct FOverrideStack
    {
        TWeakObjectPtr<UObject> Pawn;
        TArray<TPair<int32_t, UObject*>> Entries;
    };
}

// Each stack is used and let go before another pawn's is added, so the TMap moving its values on an add is safe.
static TMap<const UObject*, FOverrideStack> AnimBPOverrideStacks;
static TMap<const UObject*, FOverrideStack> FootstepBankOverrideStacks;

static FOverrideStack& StackOf(TMap<const UObject*, FOverrideStack>& Stacks, UObject* Pawn)
{
    FOverrideStack& Stack = Stacks.FindOrAdd(Pawn);
    if (Stack.Pawn.Get() != Pawn)
    {
        Stack.Pawn = TWeakObjectPtr<UObject>(Pawn);
        Stack.Entries.Empty();
    }
    return Stack;
}

// The top: the highest priority, the latest pushed among equals. Null when empty.
static UObject* TopOf(const FOverrideStack& Stack)
{
    const TPair<int32_t, UObject*>* Top = nullptr;
    for (const TPair<int32_t, UObject*>& Entry : Stack.Entries)
    {
        if (!Top || Entry.Key >= Top->Key)
        {
            Top = &Entry;
        }
    }
    return Top ? Top->Value : nullptr;
}

static void RemoveEntry(FOverrideStack& Stack, int32_t Priority, UObject* Value)
{
    const int32_t Found = Stack.Entries.Find(TPair<int32_t, UObject*>{ Priority, Value });
    if (Found >= 0)
    {
        Stack.Entries.RemoveAt(Found);
    }
}

void AFortPlayerPawn::PushAnimBPOverride(int32_t Priority, UClass* InAnimBPOverride)
{
#if WITH_SERVER_CODE
    // 6.20's (CL-4497486 on; 6.00 to 6.10 and 21.40 have neither, 21.40's gadgets use anim layers): the client builds keep
    // the UFunctions and strip the bodies (6.21: Push's and Pop's exec 0x15EFA60 steps the two parameters and calls the
    // shared empty function, and so do UFortGadgetItemDefinition::ApplyGadgetData's and RemoveGadgetData's calls). What is
    // left shows what they did: AnimBPOverride is replicated, and its OnRep (6.21 0x12400B0) runs on the server too (it logs
    // "[SERVER] ... OnRep_AnimBPOverride - Saving Original Anim BP"): it keeps the mesh's anim class in OriginalAnimBP and
    // plays AnimBPOverride, or the original again once it is null. 🟡 So the body is inferred: the pawn's override is the
    // top of a priority stack, and a change of the top sets it and runs the OnRep here, as the intact predecessor did (6.10's
    // AFortPlayerPawn::SetAnimBPOverride 0x11FD740, ApplyGadgetData 0xFB7E10's call: a different class is set and
    // OnRep_AnimBPOverride runs). Without it 6.21's Butterfly ghost (AGID_Butterfly's Fortnite_Butterfly_Ghost_AnimBlueprint)
    // hung in the In-Between in the default pose (CoreV2 #439).
    if (Role != ROLE_Authority || !InAnimBPOverride || !Member_AnimBPOverride.IsAvailable())
    {
        return;
    }
    FOverrideStack& Stack = StackOf(AnimBPOverrideStacks, this);
    Stack.Entries.Add({ Priority, InAnimBPOverride });
    UClass* const Top = static_cast<UClass*>(TopOf(Stack));
    if (static_cast<UClass*>(AnimBPOverride) != Top)
    {
        FlushNetDormancy();
        AnimBPOverride = Top;
        Reflection::FParams(StaticFunction_OnRep_AnimBPOverride()).Call(this);
    }
    UE_LOG(LogFort, Log, TEXT("PushAnimBPOverride: %s plays %s (priority %d pushed)"), *GetName(), *GetNameSafe(Top), Priority);
#endif
}

void AFortPlayerPawn::PopAnimBPOverride(int32_t Priority, UClass* InAnimBPOverride)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Member_AnimBPOverride.IsAvailable())
    {
        return;
    }
    FOverrideStack& Stack = StackOf(AnimBPOverrideStacks, this);
    RemoveEntry(Stack, Priority, InAnimBPOverride);
    UClass* const Top = static_cast<UClass*>(TopOf(Stack));
    if (static_cast<UClass*>(AnimBPOverride) != Top)
    {
        FlushNetDormancy();
        AnimBPOverride = Top;
        Reflection::FParams(StaticFunction_OnRep_AnimBPOverride()).Call(this);
    }
    UE_LOG(LogFort, Log, TEXT("PopAnimBPOverride: %s plays %s (priority %d popped)"), *GetName(), Top ? *GetNameSafe(Top) : TEXT("its own anim Blueprint"), Priority);
#endif
}

void AFortPlayerPawn::PushFootstepBankOverride(int32_t Priority, UObject* InFootstepBankOverride)
{
#if WITH_SERVER_CODE
    // The footsteps' twin of PushAnimBPOverride (🟡 inferred the same way): FootstepBankOverride is replicated with its
    // own OnRep.
    if (Role != ROLE_Authority || !InFootstepBankOverride || !Member_FootstepBankOverride.IsAvailable())
    {
        return;
    }
    FOverrideStack& Stack = StackOf(FootstepBankOverrideStacks, this);
    Stack.Entries.Add({ Priority, InFootstepBankOverride });
    UObject* const Top = TopOf(Stack);
    if (static_cast<UObject*>(FootstepBankOverride) != Top)
    {
        FlushNetDormancy();
        FootstepBankOverride = Top;
        Reflection::FParams(StaticFunction_OnRep_FootstepBankOverride()).Call(this);
    }
#endif
}

void AFortPlayerPawn::PopFootstepBankOverride(int32_t Priority, UObject* InFootstepBankOverride)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Member_FootstepBankOverride.IsAvailable())
    {
        return;
    }
    FOverrideStack& Stack = StackOf(FootstepBankOverrideStacks, this);
    RemoveEntry(Stack, Priority, InFootstepBankOverride);
    UObject* const Top = TopOf(Stack);
    if (static_cast<UObject*>(FootstepBankOverride) != Top)
    {
        FlushNetDormancy();
        FootstepBankOverride = Top;
        Reflection::FParams(StaticFunction_OnRep_FootstepBankOverride()).Call(this);
    }
#endif
}

DEFINE_FUNCTION(AFortPlayerPawn::execPushAnimBPOverride)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Priority);
    P_GET_OBJECT(UClass, Z_Param_InAnimBPOverride);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->PushAnimBPOverride(Z_Param_Priority, Z_Param_InAnimBPOverride);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerPawn::execPopAnimBPOverride)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Priority);
    P_GET_OBJECT(UClass, Z_Param_InAnimBPOverride);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->PopAnimBPOverride(Z_Param_Priority, Z_Param_InAnimBPOverride);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerPawn::execPushFootstepBankOverride)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Priority);
    P_GET_OBJECT(UObject, Z_Param_InFootstepBankOverride);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->PushFootstepBankOverride(Z_Param_Priority, Z_Param_InFootstepBankOverride);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerPawn::execPopFootstepBankOverride)
{
    P_GET_PROPERTY(UIntProperty, Z_Param_Priority);
    P_GET_OBJECT(UObject, Z_Param_InFootstepBankOverride);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->PopFootstepBankOverride(Z_Param_Priority, Z_Param_InFootstepBankOverride);
    P_NATIVE_END;
}

// Stripped (12.60 to 21.40; 13.00 exec 0x919C90 -> 0x902840, 13.20 0x91DC70 -> 0x906980, 21.40 0x14AA2DA10 empty
// too). Best guess from its name and its one Blueprint caller: the Decoy Grenade (B_Athena_DangerGrape) calls it on the copy
// it has just spawned, with the thrower, so a progressive outfit looks the same on both.
void AFortPlayerPawn::SetClientObservedStatsFromAnotherPawn(AFortPlayerPawn* OtherPawn)
{
#if WITH_SERVER_CODE
    if (!OtherPawn || OtherPawn == this)
    {
        return;
    }
    // Value by value: an item also holds its own replication IDs and its handle on the other pawn's StatManager.
    const TStructArray<FFortClientObservedStat>& OtherStats = OtherPawn->ClientObservedStats.ObservedStats;
    TStructArray<FFortClientObservedStat>& Stats = ClientObservedStats.ObservedStats;
    for (int32_t OtherIndex = 0; OtherIndex < OtherStats.Num(); ++OtherIndex)
    {
        const FFortClientObservedStat& OtherStat = OtherStats[OtherIndex];
        FFortClientObservedStat* Stat = nullptr;
        for (int32_t Index = 0; Index < Stats.Num() && !Stat; ++Index)
        {
            if (Stats[Index].StatName == OtherStat.StatName)
            {
                Stat = &Stats[Index];
            }
        }
        if (!Stat)
        {
            Stat = &Stats.AddDefaulted();
            Stat->StatName = OtherStat.StatName;
        }
        Stat->StatValue = OtherStat.StatValue;
        ClientObservedStats.MarkItemDirty(*Stat);
        UE_LOG(LogFortPlayerPawn, Log, TEXT("SetClientObservedStatsFromAnotherPawn: %s = %d"), *OtherStat.StatName.ToString(), static_cast<int32_t>(OtherStat.StatValue));
    }
#endif
}

DEFINE_FUNCTION(AFortPlayerPawn::execSetClientObservedStatsFromAnotherPawn)
{
    P_GET_OBJECT(AFortPlayerPawn, Z_Param_OtherPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->SetClientObservedStatsFromAnotherPawn(Z_Param_OtherPawn);
    P_NATIVE_END;
}

void AFortPlayerPawn::PushAnimBPOverrideHK(AFortPlayerPawn* This, int32_t Priority, UClass* InAnimBPOverride)
{
    This->PushAnimBPOverride(Priority, InAnimBPOverride);
}

void AFortPlayerPawn::PopAnimBPOverrideHK(AFortPlayerPawn* This, int32_t Priority, UClass* InAnimBPOverride)
{
    This->PopAnimBPOverride(Priority, InAnimBPOverride);
}

void AFortPlayerPawn::PushFootstepBankOverrideHK(AFortPlayerPawn* This, int32_t Priority, UObject* InFootstepBankOverride)
{
    This->PushFootstepBankOverride(Priority, InFootstepBankOverride);
}

void AFortPlayerPawn::PopFootstepBankOverrideHK(AFortPlayerPawn* This, int32_t Priority, UObject* InFootstepBankOverride)
{
    This->PopFootstepBankOverride(Priority, InFootstepBankOverride);
}

void AFortPlayerPawn::ManualReviveFromDBNO(TSubclassOf<UGameplayEffect> ReviveGameplayEffectsOverride)
{
#if WITH_SERVER_CODE
    // 🟡 The body is inferred, as AFortPlayerPawnAthena::ForceReviveFromDBNO's: a revive nobody performs is the build's
    // own revive with the pawn's own controller as the reviver (a self revive), through the ReviveFromDBNO UFunction
    // (ProcessEvent of ServerReviveFromDBNO, which on the server runs its _Implementation in place: Core's restored one
    // where the build strips it, 9.00 among them). 11.00's effect override can't go through the RPC's parameters (21.40's
    // ServerReviveFromDBNO_Implementation takes only the instigator), so a revive with one runs the restored revive's two
    // parts itself with the effect (stripped in every build that has the override).
    if (Role != ROLE_Authority || !bIsDBNO)
    {
        return;
    }
    AController* const PawnController = static_cast<AController*>(Controller);
    UClass* const ReviveEffectClass = ReviveGameplayEffectsOverride;
    if (ReviveEffectClass && PawnController && bServerReviveRestored)
    {
        ReviveFromDBNO(PawnController, ReviveEffectClass);
        EndAthenaReviveFromDBNO(this, PawnController);
        UE_LOG(LogFort, Log, TEXT("ManualReviveFromDBNO: %s %s (with %s)"), *GetName(), bIsDBNO ? TEXT("is still down (its controller's revive was refused)") : TEXT("is up"),
            *GetNameSafe(ReviveEffectClass));
        return;
    }
    static UFunction* const Revive = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawn:ReviveFromDBNO");
    Reflection::FParams Params(Revive, true);
    if (!PawnController || !Revive || !Params.Set(L"EventInstigator", PawnController) || !Params.Call(this))
    {
        UE_LOG(LogFort, Warning, TEXT("ManualReviveFromDBNO: %s can't be revived (controller %s, ReviveFromDBNO %s)"), *GetName(), *GetNameSafe(PawnController),
            Revive ? TEXT("found") : TEXT("not found"));
        return;
    }
    UE_LOG(LogFort, Log, TEXT("ManualReviveFromDBNO: %s %s"), *GetName(), bIsDBNO ? TEXT("is still down (its controller's revive was refused)") : TEXT("is up"));
#endif
}

DEFINE_FUNCTION(AFortPlayerPawn::execManualReviveFromDBNO)
{
    // 11.00 on, the build's own exec (11.11 0x1E7C8D0) steps the effect before calling the stub. A Blueprint's call
    // (11.20 GenMission_TieredWaves' DoTeamRespawn passes nullptr) has the parameter in its bytecode, which an exec that
    // doesn't step it leaves for the VM to run as the next statement.
    UClass* Z_Param_ReviveGameplayEffectsOverride = nullptr;
    if (bManualReviveTakesEffect)
    {
        P_STACK.StepCompiledIn<UObjectPropertyBase>(&Z_Param_ReviveGameplayEffectsOverride);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->ManualReviveFromDBNO(Z_Param_ReviveGameplayEffectsOverride);
    P_NATIVE_END;
}

void AFortPlayerPawn::HookManualReviveNative()
{
    // 8.30 on. 9.00 (CL-6337466): the exec (0xA1E060, folded with UNiagaraScript::execOnCompilationComplete) steps the
    // frame and calls an empty function (0x32B4B0), so GenMission_TieredWaves' DoTeamRespawn got no downed player up at a
    // wave's end (a Wargame's simulation to its amplifier). Builds without it, or that keep it, are left alone.
    UFunction* Function = FindStaticFunction_ManualReviveFromDBNO();
    if (!Function)
    {
        return;
    }
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(Function->GetNativeFunc());
    uintptr_t ExecNative = 0;
    for (uintptr_t Site = Exec; Exec >= Finder::TextBegin() && Site + 5 <= Exec + 0x20 && Site + 5 <= Finder::TextEnd() && !ExecNative; ++Site)
    {
        const uint8_t Opcode = *reinterpret_cast<const uint8_t*>(Site);
        if (Opcode == 0xE8 || Opcode == 0xE9)
        {
            const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
            ExecNative = Target >= Finder::TextBegin() && Target < Finder::TextEnd() ? Target : 0;
        }
    }
    if (!ExecNative && Exec >= Finder::TextBegin())
    {
        // 11.00 (CL-9603448): the exec (0x1E45FB0, shared with every other stripped no-argument function) inlines
        // P_FINISH's frame step first, so its first call is 0x2F bytes in, past the window above, and its stub call
        // (nullsub_4, 0x3C7F70, retn 0) comes last. Look for the stub among all the exec's calls.
        const uintptr_t ExecEnd = Finder::FunctionEnd(Exec);
        ExecNative = 0;
        for (uintptr_t Site = Exec; ExecEnd > Exec && Site + 5 <= ExecEnd && Site + 5 <= Finder::TextEnd() && !ExecNative; ++Site)
        {
            if (*reinterpret_cast<const uint8_t*>(Site) == 0xE8)
            {
                const uintptr_t Target = Finder::RelativeTarget(Site, 1, 5);
                ExecNative = Finder::IsStubFunction(Target) ? Target : 0;
            }
        }
    }
    if ((!ExecNative || !Finder::IsStubFunction(ExecNative)) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::ManualReviveFromDBNO is native in this build (exec +0x%llX)"), Exec ? Exec - Finder::ImageBase() : 0);
        return;
    }
    bManualReviveTakesEffect = Function->NumParms > 0;
    Function->SetNativeFunc(&execManualReviveFromDBNO);
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Hook AFortPlayerPawn::ManualReviveFromDBNO: native (the build's exec +0x%llX has no body)%s"), Exec - Finder::ImageBase(),
        bManualReviveTakesEffect ? L", with its revive effect override" : L"");
}

// The build's exec of ServerThrowCarriedPlayer (12.40 0x...253300: P_FINISH, then the pawn's slot 0x1D4).
static FNativeFuncPtr ServerThrowCarriedPlayerNative = nullptr;

#if WITH_SERVER_CODE
// The handles of the ability system's specs with no active instance.
static TArray<int32_t> InactiveAbilityHandles(UAbilitySystemComponent* AbilitySystem)
{
    TArray<int32_t> Handles;
    TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Specs.Num(); ++Index)
    {
        FGameplayAbilitySpec& Spec = Specs[Index];
        const uint8_t ActiveCount = Spec.ActiveCount;
        if (ActiveCount == 0)
        {
            const FGameplayAbilitySpecHandle Handle = Spec.Handle;
            Handles.Add(Handle.Handle);
        }
    }
    return Handles;
}
#endif

DEFINE_FUNCTION(AFortPlayerPawn::execServerThrowCarriedPlayer)
{
    AFortPlayerPawn* const Hoister = static_cast<AFortPlayerPawn*>(Context);
#if WITH_SERVER_CODE
    UAbilitySystemComponent* const AbilitySystem = Hoister->DBNOHoistee ? static_cast<UAbilitySystemComponent*>(Hoister->AbilitySystemComponent) : nullptr;
    const TArray<int32_t> InactiveBefore = AbilitySystem ? InactiveAbilityHandles(AbilitySystem) : TArray<int32_t>();
#endif
    // The build's own: ServerThrowCarriedPlayer_Implementation, which only starts the throw ability
    // (TryActivateAbilitiesByTag with UFortGlobals' ThrowingPlayer tag; the exec has no parameter to step).
    ServerThrowCarriedPlayerNative(Context, TheStack, Z_Param__Result);
#if WITH_SERVER_CODE
    if (!AbilitySystem || !Hoister->DBNOHoistee)
    {
        return;
    }
    // Only when the build's implementation started the throw ability: one it refused (a blocking tag) throws nobody.
    bool bThrowStarted = false;
    TStructArray<FGameplayAbilitySpec>& Specs = AbilitySystem->ActivatableAbilities.Items;
    for (int32_t Index = 0; Index < Specs.Num() && !bThrowStarted; ++Index)
    {
        FGameplayAbilitySpec& Spec = Specs[Index];
        const uint8_t ActiveCount = Spec.ActiveCount;
        const FGameplayAbilitySpecHandle Handle = Spec.Handle;
        bThrowStarted = ActiveCount > 0 && InactiveBefore.Contains(Handle.Handle);
    }
    if (!bThrowStarted)
    {
        return;
    }
    // Core's: the throw itself, which Epic's server got from the thrower's client. GAB_ThrowPlayer (ServerInitiated) plays
    // FiremansCarry_Throw_CMM_M through UFortAbilityTask_PlayMontageWaitTarget, and calls LocalThrowCarriedPlayer from the
    // task's Triggered. The montage's UFortAnimNotify_TriggerGameplayAbility is a branching point at its very start, and
    // AFortPawn::TriggerAbilityFromAnimation only acts for a locally controlled pawn (21.40 0x14A998DA0), so the server's
    // task waits for the client's ServerSetReplicatedTargetData. On Core that never arrives for this ability (#1157's log:
    // no target data in the 10 s after the request; why isn't found), and the ability throws only as its montage ends,
    // about a second late, after the client had shown the throw. So the throw is made here, when Epic's server made it
    // but for the client's round trip. The ability's later LocalThrowCarriedPlayer finds no carried player and does
    // nothing (12.40 0x...B64FF0), as would a trigger that does arrive.
    Reflection::FParams Params(StaticFunction_LocalThrowCarriedPlayer());
    Params.Call(Hoister);
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Carry: %s throws its carried player as its throw ability starts (ServerThrowCarriedPlayer)"), *Hoister->GetName());
    }
#endif
}

void AFortPlayerPawn::HookServerThrowCarriedPlayerNative()
{
    // 12.00 on (carrying a downed player). Nothing on builds without it. The UFunction gets its own native: the build's
    // exec is folded with another class's (12.40: with ClientUpdatePlayerList's, both jump to their slot 0x1D4).
    UFunction* const Function = FindStaticFunction_ServerThrowCarriedPlayer();
    if (!Function || !FindStaticFunction_LocalThrowCarriedPlayer() || !Member_DBNOHoistee.IsAvailable() || !Function->GetNativeFunc() || Function->NumParms != 0)
    {
        return;
    }
    ServerThrowCarriedPlayerNative = Function->GetNativeFunc();
    Function->SetNativeFunc(&execServerThrowCarriedPlayer);
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Hook AFortPlayerPawn::ServerThrowCarriedPlayer: native, the carried player is thrown as the throw ability starts"));
}

void AFortPlayerPawn::UpdateGameStateModifiedGravity(float GravityMultiplier)
{
#if WITH_SERVER_CODE
    // 🟡 The body is inferred from its name and its caller: the gravity the game state gives a pawn (9.00 CL-6337466
    // 0x1013770 asks the game state's mutators, 0x1048C80, then calls SetGravityJumpMultipliers), 1.0 without a gravity
    // mutator, times GravityMultiplier, set as the leap's SetGravityMultiplier sets it. Asked by pawn, so an island's
    // own gravity comes back; a build without that answer reads the playlist's gravity mutator only.
    if (Role != ROLE_Authority)
    {
        return;
    }
    float GravityZScale = 1.0f;
    UWorld* const World = static_cast<const UObject*>(this)->GetWorld();
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    FGravityMovementData Gravity;
    if (GameState && GameState->GetMutatorGravityData(Gravity, static_cast<const APawn*>(this)))
    {
        GravityZScale = Gravity.GravityZScale;
    }
    SetGravityMultiplier(GravityZScale * GravityMultiplier);
#endif
}

DEFINE_FUNCTION(AFortPlayerPawn::execUpdateGameStateModifiedGravity)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_GravityMultiplier);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->UpdateGameStateModifiedGravity(Z_Param_GravityMultiplier);
    P_NATIVE_END;
}

void AFortPlayerPawn::HookGameStateModifiedGravityNative()
{
    // 8.20 on. 9.00 (CL-6337466): the exec (0x1A68420, folded with UFortCheatManager::execEncounterSetDifficultyLevel)
    // steps the float and calls the empty function; 9.10 (CL-6573057 0x1B00840) the same. AFortPawn::SetGravityMultiplier
    // is intact, so the leap's down slash left the wielder's GravityZScale raised until a respawn (CoreV2 #695). Builds
    // without it, or that keep it, are left alone.
    UFunction* const Function = FindStaticFunction_UpdateGameStateModifiedGravity();
    if (!Function || !FindStaticFunction_SetGravityMultiplier() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const uint8_t* const NativeCall = Finder::ImplementationCall(Function);
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    if (!Finder::IsStubFunction(Native) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::UpdateGameStateModifiedGravity is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execUpdateGameStateModifiedGravity);
    // A scan of the whole code: here, as the server starts, not at a player's first leap in the middle of a match.
    Finder::ResolveGravityDataForPawnLive();
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Hook AFortPlayerPawn::UpdateGameStateModifiedGravity: native"));
}

void AFortPlayerPawn::ForceOpenParachuteAndOverrideGlider(const UAthenaGliderItemDefinition* InGliderOverride, bool bInResetGliderOverrideOnLanding, bool bForceIntoGliderRedeploy)
{
#if WITH_SERVER_CODE
    // The server pushes the override as 10.31's Skydive (0x1791790) does with its own (the stack's Add, 0x1997870),
    // before the glider opens; the replicated stack shows it on every client.
    if (Role == ROLE_Authority && InGliderOverride)
    {
        GliderOverrideStack.Add(const_cast<UAthenaGliderItemDefinition*>(InGliderOverride));
        bResetGliderOverrideOnLanding = bInResetGliderOverrideOnLanding;
    }
#endif
    ForceOpenParachuteAndOverrideGliderOG(this, InGliderOverride, bInResetGliderOverrideOnLanding, bForceIntoGliderRedeploy);
}

DEFINE_FUNCTION(AFortPlayerPawn::execForceOpenParachuteAndOverrideGlider)
{
    P_GET_OBJECT(UAthenaGliderItemDefinition, Z_Param_InGliderOverride);
    P_GET_UBOOL(Z_Param_bResetGliderOverrideOnLanding);
    P_GET_UBOOL(Z_Param_bForceIntoGliderRedeploy);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->ForceOpenParachuteAndOverrideGlider(Z_Param_InGliderOverride, Z_Param_bResetGliderOverrideOnLanding, Z_Param_bForceIntoGliderRedeploy);
    P_NATIVE_END;
}

void AFortPlayerPawn::HookForceOpenParachuteNative()
{
    // 10.30 on. The exec (10.31 0x1F56910, 11.00 CL-9603448 0x20D4E20) steps the three parameters and calls the native
    // (10.31 0x1981A70, 11.00 0x1AACF90): BP_ForceOpenParachute's body, then the glider redeploy when asked. It never
    // touches GliderOverrideStack, so the Batman Grapnel Gun opened the player's own glider, not the Bat Cape
    // (CoreV2 #849). Core's native pushes the override and calls the build's.
    UFunction* const Function = FindStaticFunction_ForceOpenParachuteAndOverrideGlider();
    if (!Function || !Member_GliderOverrideStack.IsAvailable() || !Member_bResetGliderOverrideOnLanding.IsAvailable()
        || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const uint8_t* const NativeCall = Finder::ImplementationCall(Function);
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    if (!Native || Finder::IsStubFunction(Native))
    {
        UE_LOG(LogFortPlayerPawn, Error, TEXT("Finder: AFortPlayerPawn::ForceOpenParachuteAndOverrideGlider's native not found (exec +0x%llX), glider overrides stay unset"),
            reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) - Finder::ImageBase());
        return;
    }
    ForceOpenParachuteAndOverrideGliderOG = reinterpret_cast<decltype(ForceOpenParachuteAndOverrideGliderOG)>(Native);
    Function->SetNativeFunc(&execForceOpenParachuteAndOverrideGlider);
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Hook AFortPlayerPawn::ForceOpenParachuteAndOverrideGlider: native (the build's exec calls +0x%llX), GliderOverrideStack +0x%X"), Native - Finder::ImageBase(),
        Member_GliderOverrideStack.GetOffsetChecked());
}

// Synced emotes (11.00 CL-9603448, Season 11's EID_HiFive and EID_GoatDance). The dance's CustomDanceAbility,
// GAB_GroupEmoteRequest, plays its intro, sets the replicated bIsWaitingForEmoteInteraction (its OnRep, image base
// +0x1ACEE00, gives each client the EmoteInteractCollision box to aim at) and binds the pawn's OnEmoteInteracted. A
// partner's interact reaches the pawn's IFortInteractInterface::ServerOnAttemptInteract (interface at +0x1120, slot 7,
// 0x1ADA260), which is kept: on IT_Simple while waiting it broadcasts OnEmoteInteracted(partner). The ability then sets
// both pawns' GroupEmoteLookTarget, the partner's bShouldSyncAnimationWithEmoteLeader (the dance's bGroupAnimationSync)
// and its own bIsEmoteLeader, and calls PlayGroupEmote on itself with GroupEmoteToStartLeader(IfBothOwn) and on the
// partner with GroupEmoteToStartFollower(IfBothOwn) (UFortKismetLibrary::ValidateOwnershipForGroupEmote picks, kept).
// The exec (0x1E45FB0, folded with ABuildingSMActor::execEditorOnlyRemoveInstanceMaterialVectorParameter) steps the
// emote and calls the empty function, so the pair never played.
//
// 🟡 The body is inferred: the emote plays on this pawn as the emote wheel plays one, through its controller's
// ServerPlayEmoteItem implementation (the ability with the emote as its source object). The pawn's EmoteStarted override
// (0x1AA8550) then takes the dance's GroupEmotePositionOffset and, for the leader, the rotation to its look target.
void AFortPlayerPawn::PlayGroupEmote(const UFortMontageItemDefinitionBase* EmoteAsset)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Controller)));
    UFunction* const PlayEmote = EmoteAsset && PlayerController && Role == ROLE_Authority ? AFortPlayerController::FindStaticFunction_ServerPlayEmoteItem() : nullptr;
    if (!PlayEmote)
    {
        return;
    }
    Reflection::FParams Params(PlayEmote);
    if (!Params.Set(L"EmoteAsset", const_cast<UFortMontageItemDefinitionBase*>(EmoteAsset)) || !Params.Call(PlayerController))
    {
        UE_LOG(LogFortPlayerPawn, Warning, TEXT("Emote: %s couldn't play the group emote %s"), *GetName(), *EmoteAsset->GetName());
        return;
    }
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Emote: %s plays the group emote %s%s"), *GetName(), *EmoteAsset->GetName(),
        *(Member_GroupEmoteLookTarget.IsAvailable() && GroupEmoteLookTarget ? FString(L" with ") + GroupEmoteLookTarget->GetName() : FString()));
#endif
}

DEFINE_FUNCTION(AFortPlayerPawn::execPlayGroupEmote)
{
    P_GET_OBJECT(UFortMontageItemDefinitionBase, Z_Param_EmoteAsset);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPawn*>(Context)->PlayGroupEmote(Z_Param_EmoteAsset);
    P_NATIVE_END;
}

void AFortPlayerPawn::HookGroupEmoteNative()
{
    // 11.00 on. Builds without synced emotes, or that keep the body, are left alone.
    UFunction* const Function = FindStaticFunction_PlayGroupEmote();
    if (!Function || !AFortPlayerController::FindStaticFunction_ServerPlayEmoteItem() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const uint8_t* const NativeCall = Finder::ImplementationCall(Function);
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    if (!Finder::IsStubFunction(Native) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::PlayGroupEmote is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execPlayGroupEmote);
    UE_LOG(LogFortPlayerPawn, Log, TEXT("Hook AFortPlayerPawn::PlayGroupEmote: native"));
}

// ApplyGadgetData's and RemoveGadgetData's ends on the authority (6.21 0x1021AA0, 0x103CE00), where 16.00 has the calls inlined away.
static void PushGadgetOverrides(AFortPlayerPawn* Pawn, UFortGadgetItemDefinition* Gadget)
{
    Pawn->PushAnimBPOverride(Gadget->GadgetPriority, Gadget->AnimBPOverride.LoadSynchronous());
    Pawn->PushFootstepBankOverride(Gadget->GadgetPriority, Gadget->FootstepBankOverride.LoadSynchronous());
}

static void PopGadgetOverrides(AFortPlayerPawn* Pawn, UFortGadgetItemDefinition* Gadget)
{
    Pawn->PopAnimBPOverride(Gadget->GadgetPriority, Gadget->AnimBPOverride.LoadSynchronous());
    Pawn->PopFootstepBankOverride(Gadget->GadgetPriority, Gadget->FootstepBankOverride.LoadSynchronous());
}

void AFortPlayerPawn::HookNatives()
{
    // Its exec is shared with other stubs, so the UFunction gets its own native.
    if (UFunction* const SetObservedStats = FindStaticFunction_SetClientObservedStatsFromAnotherPawn(); SetObservedStats && Finder::ExecRunsStub(SetObservedStats)
        && Member_ClientObservedStats.IsAvailable() && FFortClientObservedStatArray::IsWritable() && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        SetObservedStats->SetNativeFunc(&execSetClientObservedStatsFromAnotherPawn);
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::SetClientObservedStatsFromAnotherPawn is stripped, restored (native)"));
    }
    // The four overrides (6.00 on): each UFunction whose exec calls a stub gets Core's, and the gadget data's direct
    // calls (Finder::GadgetOverrideCalls) go to Core's bodies when they reach that same stub. Builds without them, or
    // that keep them, are left alone.
    UFunction* const Push = FindStaticFunction_PushAnimBPOverride();
    if (!Push || !FindStaticFunction_OnRep_AnimBPOverride() || !Member_AnimBPOverride.IsAvailable() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    const auto StubOf = [](UFunction* Function)
    {
        uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
        const uintptr_t Target = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
        return Finder::IsStubFunction(Target) ? Target : 0;
    };
    // 16.00 has the empty bodies inlined, in the execs and in the gadget data's functions: no stub, and no calls there.
    const uintptr_t Stub = StubOf(Push);
    if (!Stub && !Finder::ExecHasNoBody(Push))
    {
        UE_LOG(LogFortPlayerPawn, Log, TEXT("Finder: AFortPlayerPawn::PushAnimBPOverride is native in this build"));
        return;
    }
    for (const auto& [Function, Native, Name] : {
             MakeTuple(Push, &execPushAnimBPOverride, L"AFortPlayerPawn::PushAnimBPOverride"),
             MakeTuple(FindStaticFunction_PopAnimBPOverride(), &execPopAnimBPOverride, L"AFortPlayerPawn::PopAnimBPOverride"),
             MakeTuple(FindStaticFunction_PushFootstepBankOverride(), &execPushFootstepBankOverride, L"AFortPlayerPawn::PushFootstepBankOverride"),
             MakeTuple(FindStaticFunction_PopFootstepBankOverride(), &execPopFootstepBankOverride, L"AFortPlayerPawn::PopFootstepBankOverride") })
    {
        if (Function && (StubOf(Function) || Finder::ExecHasNoBody(Function)))
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFortPlayerPawn, Log, TEXT("Hook %s: native"), Name);
        }
    }
    if (!UFortGadgetItemDefinition::HasOverrides() || !FindStaticFunction_OnRep_FootstepBankOverride() || !Member_FootstepBankOverride.IsAvailable())
    {
        return;
    }
    const Finder::FGadgetOverrideCalls Calls = Finder::GadgetOverrideCalls(UFortGadgetItemDefinition::GadgetPriorityOffset(),
        UFortGadgetItemDefinition::AnimBPOverrideOffset(), UFortGadgetItemDefinition::FootstepBankOverrideOffset());
    for (const auto& [Site, Destination, Name] : {
             MakeTuple(Calls.PushAnim, reinterpret_cast<void*>(&PushAnimBPOverrideHK), L"UFortGadgetItemDefinition::ApplyGadgetData -> AFortPlayerPawn::PushAnimBPOverride"),
             MakeTuple(Calls.PushFootstep, reinterpret_cast<void*>(&PushFootstepBankOverrideHK), L"UFortGadgetItemDefinition::ApplyGadgetData -> AFortPlayerPawn::PushFootstepBankOverride"),
             MakeTuple(Calls.PopAnim, reinterpret_cast<void*>(&PopAnimBPOverrideHK), L"UFortGadgetItemDefinition::RemoveGadgetData -> AFortPlayerPawn::PopAnimBPOverride"),
             MakeTuple(Calls.PopFootstep, reinterpret_cast<void*>(&PopFootstepBankOverrideHK), L"UFortGadgetItemDefinition::RemoveGadgetData -> AFortPlayerPawn::PopFootstepBankOverride") })
    {
        if (Site && Stub && Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Site), 1, 5) == Stub)
        {
            Hooks::RedirectCall(Name, Site, Destination);
        }
    }
    for (const auto& [Inlined, Destination, Name] : {
             MakeTuple(Calls.InlinedPush, reinterpret_cast<void*>(&PushGadgetOverrides), L"UFortGadgetItemDefinition::ApplyGadgetData -> AFortPlayerPawn's override pushes (inlined away)"),
             MakeTuple(Calls.InlinedPop, reinterpret_cast<void*>(&PopGadgetOverrides), L"UFortGadgetItemDefinition::RemoveGadgetData -> AFortPlayerPawn's override pops (inlined away)") })
    {
        if (Inlined.Site)
        {
            // mov rcx, <pawn>; mov rdx, <definition>
            const uint8_t Arguments[] = { static_cast<uint8_t>(0x48 | (Inlined.PawnRegister >> 3)), 0x8B, static_cast<uint8_t>(0xC8 | (Inlined.PawnRegister & 7)),
                static_cast<uint8_t>(0x48 | (Inlined.DefinitionRegister >> 3)), 0x8B, static_cast<uint8_t>(0xD0 | (Inlined.DefinitionRegister & 7)) };
            Hooks::InsertCall(Name, Inlined.Site, Arguments, sizeof(Arguments), Destination, Inlined.Return);
        }
    }
}

void AFortPlayerPawn::TryToAutoPickupWeapon(AFortPickup* Pickup)
{
    // The game's walk-over check (7.40 0x13DF580) hands each overlapped pickup here when the pawn IsLocallyControlled:
    // on a player's own game for their pawn, and on a dedicated server for a pawn an AIController drives, since that
    // controller is local to the server (AController::IsLocalController, 7.40 0x2809E20). The tick asks it too for
    // every pickup in the pawn's overlaps (AFortPlayerPawn::Tick, 0x13C6237). The game's body opens by looking up the
    // world's local player controller (0x10A9FA0) and reading its Player (0x13FD260, [PC+0x3B0]) without checking it. A
    // dedicated server has no local player controller, so a Core bot walking over a pickup crashed the server there
    // (CoreV2 #523, #524). With none, there's no local player whose settings or interact the pickup could go through,
    // so it returns as the game's own body does when it finds no settings: nothing is picked up. Bots take pickups
    // through their own controller (FCoreAthenaBotController::TakePickup).
    UWorld* World = static_cast<const UObject*>(this)->GetWorld();
    if (!World || !Natives::AFortPlayerPawn_AutoPickupLocalPlayerController(World, true, true))
    {
        return;
    }
    TryToAutoPickupWeaponOG(this, Pickup);
}

void AFortPlayerPawn::TryToAutoPickupWeaponHK(AFortPlayerPawn* This, AFortPickup* Pickup)
{
    This->TryToAutoPickupWeapon(Pickup);
}

void AFortPlayerPawn::Hook()
{
    // An exception the owner OK'd (2026-11-21) to "no hooks on intact engine code" and, for CoreClient.dll, to "no
    // client fixes": the game's own TryToAutoPickupWeapon is intact, but its client-side check runs for AI-controlled
    // bot pawns, and a dedicated server has no local player controller for it to read (CoreV2 #523, #524). Only where
    // the pawn's tick reaches it (7.40, 8.00; Finder::ResolveAutoPickupLive), so other builds are untouched.
    if (!Finder::ResolveAutoPickupLive())
    {
        return;
    }
    Hooks::Detour(L"AFortPlayerPawn::TryToAutoPickupWeapon", reinterpret_cast<void*>(Natives::AFortPlayerPawn_TryToAutoPickupWeapon), &TryToAutoPickupWeaponHK, &TryToAutoPickupWeaponOG);
}
