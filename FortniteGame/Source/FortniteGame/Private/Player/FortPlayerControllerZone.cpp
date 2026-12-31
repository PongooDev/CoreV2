#include "pch.h"
#include "Player/FortPlayerControllerZone.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "AttributeSet.h"
#include "Abilities/FortAbilitySet.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtGamePhaseStep.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtPhase.h"
#include "Creative/FortPropertyOverrideReplComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortRuntimeOptions.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Missions/FortMissionLibrary.h"
#include "Natives.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerState.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"
#include "McpProfile.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "UObject/StructOnScope.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerController, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerController)

void AFortPlayerControllerZone::ServerTriggerSetupTeleportCameraEvent_Implementation()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState || GameState->GameplayState != EFortGameplayState::GetEndOfZone() || SetupTeleportOutCameraGameState.Get() == GameState)
    {
        return;
    }

    SetupTeleportOutCameraGameState = FWeakObjectPtr(GameState);
    UFortMissionLibrary::ExecuteMissionEvent(this, FName(L"SetupTeleportOutCamera", FNAME_Find), nullptr);
#endif
}

void AFortPlayerControllerZone::HookPossessionVTables()
{
#if WITH_SERVER_CODE
    // A client that takes a pawn (ClientRestart) answers with ServerAcknowledgePossession, and the server keeps the pawn
    // as the controller's AcknowledgedPawn. The server moves a pawn only for a client that has acknowledged it:
    // UCharacterMovementComponent::ServerMove_Implementation (CL-4204761 0x22A6890) asks
    // APlayerController::NotifyServerReceivedClientData (0x2608D30, slot 0x191), which is false while AcknowledgedPawn
    // isn't the pawn, and then drops the move. 5.0 overrides _Implementation in this class (slot 0x104, the exec
    // 0x28C2DD0's last call) and strips it to the shared empty function, which Battle Royale's controller inherits;
    // 4.5's classes (CL-4166199) all kept APlayerController's (0x23A51C0). No 5.0 pawn was ever acknowledged, so the
    // server never moved one: it hung where it spawned, and after the bus it kept skydiving where it left the bus
    // (#345, #346, #347, #348). Its abilities were refused (Jump and Sprint need a pawn on the ground, interacting one
    // that isn't skydiving), auto pickup saw a pawn that never moved, and the glider couldn't open.
    UFunction* const Function = APlayerController::FindStaticFunction_ServerAcknowledgePossession();
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    UClass* const SuperClass = StaticClass()->GetSuperClass();
    UObject* const SuperDefault = SuperClass ? SuperClass->GetDefaultObject(false) : nullptr;
    void* const Super = SuperDefault && Index >= 0 ? (*reinterpret_cast<void***>(SuperDefault))[Index] : nullptr;
    if (!Super || Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Super)))
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: APlayerController::ServerAcknowledgePossession_Implementation slot not found"));
        return;
    }

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            ServerAcknowledgePossession_ImplementationSuper = reinterpret_cast<decltype(ServerAcknowledgePossession_ImplementationSuper)>(Super);
            Hooks::SwapVTable(L"AFortPlayerControllerZone::ServerAcknowledgePossession_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerAcknowledgePossession_ImplementationHK));
        }
    }
#endif
}

void AFortPlayerControllerZone::ServerAcknowledgePossession_ImplementationHK(AFortPlayerControllerZone* This, APawn* P)
{
    This->ServerAcknowledgePossession_Implementation(P);
}

void AFortPlayerControllerZone::ServerAcknowledgePossession_Implementation(APawn* P)
{
    // Super: APlayerController's, which sets AcknowledgedPawn.
    ServerAcknowledgePossession_ImplementationSuper(this, P);
#if WITH_SERVER_CODE
    // "cheat disguise" and "cheat possessplayer" (#154): the client has taken the pawn they gave it.
    UFortCheatManager::RestoreKeptView(this, P);
    // The client is in: a spawned island's option values are linked from here (Core-Backend #613).
    UFortPropertyOverrideReplComponent::ResendHoldersAfterVolumes(this);
#endif
}

AFortGameStateZone* AFortPlayerControllerZone::GetVoteGameState(const FUniqueNetIdRepl*& OutPlayerNetId) const
{
    UWorld* World = GetWorld();
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    APlayerState* const Player = PlayerState;
    OutPlayerNetId = Player ? &Player->GetMember_UniqueId() : nullptr;
    return OutPlayerNetId ? GameState : nullptr;
}

void AFortPlayerControllerZone::ServerBeginGameplayVote_Implementation(EFortVoteType VoteType, float VoteDuration, float FailedVoteLockOutDuration, EFortVoteArbitratorType VoteArbitratorType)
{
    const FUniqueNetIdRepl* PlayerNetId = nullptr;
    if (AFortGameStateZone* GameState = GetVoteGameState(PlayerNetId))
    {
        GameState->ServerBeginGameplayVote(VoteType, *PlayerNetId, VoteDuration, FailedVoteLockOutDuration, VoteArbitratorType);
    }
}

void AFortPlayerControllerZone::ServerBeginGameplayVote_Implementation(EFortVoteType VoteType, const FFortVoteConfig& VoteConfig)
{
    const FUniqueNetIdRepl* PlayerNetId = nullptr;
    if (AFortGameStateZone* GameState = GetVoteGameState(PlayerNetId))
    {
        GameState->ServerBeginGameplayVote(VoteType, *PlayerNetId, VoteConfig);
    }
}

void AFortPlayerControllerZone::ServerSubmitGameplayVote_Implementation(EFortVoteType VoteType, int32_t VoteDecision)
{
    const FUniqueNetIdRepl* PlayerNetId = nullptr;
    if (AFortGameStateZone* GameState = GetVoteGameState(PlayerNetId))
    {
        GameState->ServerSubmitGameplayVote(VoteType, VoteDecision, *PlayerNetId);
    }
}

void AFortPlayerControllerZone::ServerEndGameplayVote_Implementation(EFortVoteType VoteType)
{
    const FUniqueNetIdRepl* PlayerNetId = nullptr;
    if (AFortGameStateZone* GameState = GetVoteGameState(PlayerNetId))
    {
        GameState->ServerEndGameplayVote(VoteType, *PlayerNetId);
    }
}

void AFortPlayerControllerZone::ServerBeginGameplayVote_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType, float VoteDuration, float FailedVoteLockOutDuration, uint8_t VoteArbitratorType)
{
    This->ServerBeginGameplayVote_Implementation(EFortVoteType{ VoteType }, VoteDuration, FailedVoteLockOutDuration, EFortVoteArbitratorType{ VoteArbitratorType });
}

void AFortPlayerControllerZone::ServerBeginGameplayVoteConfig_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType, const FFortVoteConfig* VoteConfig)
{
    if (VoteConfig)
    {
        This->ServerBeginGameplayVote_Implementation(EFortVoteType{ VoteType }, *VoteConfig);
    }
}

void AFortPlayerControllerZone::ServerSubmitGameplayVote_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType, int32_t VoteDecision)
{
    This->ServerSubmitGameplayVote_Implementation(EFortVoteType{ VoteType }, VoteDecision);
}

void AFortPlayerControllerZone::ServerEndGameplayVote_ImplementationHK(AFortPlayerControllerZone* This, uint8_t VoteType)
{
    This->ServerEndGameplayVote_Implementation(EFortVoteType{ VoteType });
}

void AFortPlayerControllerZone::HookGameplayVoteVTables()
{
#if WITH_SERVER_CODE
    // 5.10 CL-4240749: the RPCs' execs (0x1452710, 0x1453040, 0x1452940) call the _Implementations in slots 0x37B, 0x379
    // and 0x377 (0x11AF870, 0x11B0430, 0x11AFB90), which find the game state and the player's UniqueId and call the game
    // state's stripped functions. 5.0 (CL-4204761) has the same code (OnRep_GameplayVotes 0xE03A50, the same FVoteData)
    // but its UFortRuntimeOptions::bEnableMissionActivationVote is off, so no mission uses it; builds before 5.0 have
    // no votes. 6.00-6.20 (and, by their SDKs, 5.30-5.41) have the same _Implementations, Begin's taking the
    // FFortVoteConfig its exec copies (6.02
    // CL-4461277: execs 0x1538BC0, 0x15393A0, 0x1538DA0, slots 0x397, 0x395, 0x393: 0x1241620, 0x12421D0, 0x1241930,
    // each calling nullsub_3 for the game state's function).
    if (!FindStaticFunction_ServerBeginGameplayVote() || !AFortGameStateZone::AreGameplayVotesStripped())
    {
        return;
    }
    // The settings Begin takes: 5.0-5.21's VoteDuration, FailedVoteLockOutDuration and VoteArbitratorType, or 5.30's
    // FFortVoteConfig (which the first would read as floats).
    const bool bVoteConfig = FVoteData::HasVoteConfig();
    if (!bVoteConfig && !FVoteData::HasVoteSettings())
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("Mission Control: this build's vote settings are neither in FVoteData nor an FFortVoteConfig; gameplay votes stay as the build has them"));
        return;
    }
    struct FVoteRestore
    {
        UFunction* Function;
        const wchar_t* Name;
        void* Implementation;
    };
    void* const BeginImplementation = bVoteConfig ? reinterpret_cast<void*>(&ServerBeginGameplayVoteConfig_ImplementationHK) : reinterpret_cast<void*>(&ServerBeginGameplayVote_ImplementationHK);
    const FVoteRestore Restores[] = {
        { StaticFunction_ServerBeginGameplayVote(), L"AFortPlayerControllerZone::ServerBeginGameplayVote_Implementation", BeginImplementation },
        { StaticFunction_ServerSubmitGameplayVote(), L"AFortPlayerControllerZone::ServerSubmitGameplayVote_Implementation", reinterpret_cast<void*>(&ServerSubmitGameplayVote_ImplementationHK) },
        { StaticFunction_ServerEndGameplayVote(), L"AFortPlayerControllerZone::ServerEndGameplayVote_Implementation", reinterpret_cast<void*>(&ServerEndGameplayVote_ImplementationHK) },
    };
    UObject* const ZoneDefault = StaticClass()->GetDefaultObject(false);
    void** const ZoneVTable = ZoneDefault ? *reinterpret_cast<void***>(ZoneDefault) : nullptr;
    for (const FVoteRestore& Restore : Restores)
    {
        const int32_t Index = Restore.Function ? Finder::ImplementationIndex(Restore.Function) : -1;
        void* const Original = ZoneVTable && Index >= 0 ? ZoneVTable[Index] : nullptr;
        if (!Original)
        {
            UE_LOG(LogFortPlayerController, Error, TEXT("Finder: %s slot not found"), Restore.Name);
            return;
        }
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Original)
            {
                Hooks::SwapVTable(Restore.Name, VTable, Index, Restore.Implementation);
            }
        }
    }
    const UFortRuntimeOptions* Options = UFortRuntimeOptions::Get();
    UE_LOG(LogFortPlayerController, Log, TEXT("Mission Control: gameplay votes restored (%s; bEnableMissionActivationVote %s)"), bVoteConfig ? L"FFortVoteConfig" : L"FVoteData's settings",
        Options && UFortRuntimeOptions::HasMissionActivationVote() ? (Options->bEnableMissionActivationVote ? L"on" : L"off") : L"unknown");
#endif
}

namespace
{
    // An element of the controller's map of applied gadgets with tracked attributes (TMap<const
    // UFortGadgetItemDefinition*, FGuid>'s sparse array): the gadget, its item, then the hash's links.
    struct FGadgetTrackedAttributeItem
    {
        const UFortGadgetItemDefinition* Gadget;
        FGuid ItemGuid;
        int32_t HashNextId;
        int32_t HashIndex;
    };
    static_assert(sizeof(FGadgetTrackedAttributeItem) == 0x20);

    // 7.30+ (Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeItemGuidSet): an element of the controller's
    // TSet<FGuid> of the applied gadgets' items, the gadget being the item's definition (7.30 Add 0x142BA00).
    struct FGadgetTrackedAttributeItemGuid
    {
        FGuid ItemGuid;
        int32_t HashNextId;
        int32_t HashIndex;
    };
    static_assert(sizeof(FGadgetTrackedAttributeItemGuid) == 0x18);
}

// The attribute's base value on the ability system (what ApplyGadgetItemAttributeSet sets back, through
// SetNumericAttributeBase): the FGameplayAttributeData its property holds in the ability system's set of the
// attribute's class.
static bool GetNumericAttributeBase(const UAbilitySystemComponent* AbilitySystemComponent, const FGameplayAttribute& Attribute, float& OutValue)
{
    UProperty* Property = Attribute.GetUProperty();
    UClass* AttributeOwner = reinterpret_cast<UClass*>(Attribute.GetAttributeSetClass());
    if (!Property || !AttributeOwner || !Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty))
    {
        return false;
    }
    const TArray<UAttributeSet*>& Sets = AbilitySystemComponent->SpawnedAttributes;
    for (int32_t Index = 0; Index < Sets.Num(); ++Index)
    {
        if (Sets[Index] && Sets[Index]->IsA(AttributeOwner))
        {
            OutValue = Property->ContainerPtrToValuePtr<FGameplayAttributeData>(Sets[Index])->GetBaseValue();
            return true;
        }
    }
    return false;
}

// bDestroyGadgetWhenTrackedAttributesIsZero: every tracked attribute at 0. 8.40's jetpack (AGID_BoostJumpPack) tracks
// Fuel and ReserveFuel: Fuel at 0 is its overheat, which UFortGameplayAbility_JumpBoostPack's tick (CL-6005771 0xCDF650)
// refills from ReserveFuel after FuelRegenDelay; only with the reserve gone too does the pack break off.
static bool AreTrackedAttributesZero(const TArray<float>& Values, int32_t NumTrackedAttributes)
{
    if (NumTrackedAttributes <= 0 || Values.Num() < NumTrackedAttributes)
    {
        return false;
    }
    for (int32_t Index = 0; Index < NumTrackedAttributes; ++Index)
    {
        if (Values[Index] > 0.0f)
        {
            return false;
        }
    }
    return true;
}

void AFortPlayerControllerZone::OnGadgetTrackedAttributeChangedHK(AFortPlayerControllerZone* This, float NewValue, const void* ModCallbackData)
{
    This->OnGadgetTrackedAttributeChanged(NewValue, ModCallbackData, nullptr);
}

void AFortPlayerControllerZone::OnGadgetTrackedAttributeChangedPayloadHK(uint8_t* This, float NewValue, const void* ModCallbackData, FGameplayAttribute* Attribute)
{
    reinterpret_cast<AFortPlayerControllerZone*>(This - GadgetOwnerOffset)->OnGadgetTrackedAttributeChanged(NewValue, ModCallbackData, Attribute);
    // MSVC's callee destroys a by-value argument: the stripped stub only did this (frees AttributeName's buffer).
    if (Attribute)
    {
        Attribute->~FGameplayAttribute();
    }
}

void AFortPlayerControllerZone::OnGadgetTrackedAttributeChanged(float NewValue, const void* ModCallbackData, const FGameplayAttribute* ChangedAttribute)
{
#if WITH_SERVER_CODE
    // The values are read again from the ability system: the delegate gives only the new current value (and, for an
    // effect's execution, the modifier's data). Which item keeps them is the map's (the gadget's latest item), as
    // ApplyGadgetItemAttributeSet records it.
    const ptrdiff_t ItemInstanceIdsOffset = Natives::AFortPlayerControllerZone_GadgetTrackedAttributeItemInstanceIds;
    AFortInventory* Inventory = Role == ROLE_Authority ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    AFortPawn* Pawn = MyFortPawn;
    UAbilitySystemComponent* AbilitySystemComponent = Pawn ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(reinterpret_cast<AActor*>(Pawn)) : nullptr;
    if (ItemInstanceIdsOffset < 0 || !Inventory || !AbilitySystemComponent)
    {
        return;
    }

    // 3.5-6.10 keep the one applied gadget's item (GadgetTrackedAttributeItemInstanceId); 6.20-7.20 keep a map of each
    // gadget to its item's guid; 7.30+ keep a set of the items' guids, whose gadget is the item's definition
    // (Finder::GadgetTrackedAttributeBind tells which). The containers are a sparse array read element by element.
    const uint8_t* const Container = reinterpret_cast<const uint8_t*>(this) + ItemInstanceIdsOffset;
    const bool bSingleItemGuid = HasGadgetTrackedAttributeItemInstanceId();
    const bool bItemGuidSet = Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeItemGuidSet;
    const int32_t NumElements = bSingleItemGuid ? 1
        : bItemGuidSet ? reinterpret_cast<const TArray<FGadgetTrackedAttributeItemGuid>*>(Container)->Num()
        : reinterpret_cast<const TArray<FGadgetTrackedAttributeItem>*>(Container)->Num();
    struct FUsedUpGadget
    {
        FGuid ItemGuid;
        const UFortGadgetItemDefinition* Gadget;
    };
    TArray<FUsedUpGadget> UsedUp;
    for (int32_t Index = 0; Index < NumElements; ++Index)
    {
        // A free slot of the sparse array holds its free list's indices where the gadget or the guid would be, which
        // never is an item's definition or an item's guid: only the slots whose item the inventory holds (with that
        // definition, for the map) are read further.
        FGuid ItemGuid;
        const UFortGadgetItemDefinition* Gadget = nullptr;
        if (bSingleItemGuid)
        {
            ItemGuid = *reinterpret_cast<const FGuid*>(Container);
        }
        else if (bItemGuidSet)
        {
            ItemGuid = (*reinterpret_cast<const TArray<FGadgetTrackedAttributeItemGuid>*>(Container))[Index].ItemGuid;
        }
        else
        {
            const FGadgetTrackedAttributeItem& Applied = (*reinterpret_cast<const TArray<FGadgetTrackedAttributeItem>*>(Container))[Index];
            ItemGuid = Applied.ItemGuid;
            Gadget = Applied.Gadget;
        }
        UFortWorldItem* Item = Inventory->FindWorldItem(ItemGuid);
        FFortItemEntry* Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        if (Entry && (bSingleItemGuid || bItemGuidSet))
        {
            Gadget = Cast<UFortGadgetItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition));
        }
        if (!Entry || !Gadget || static_cast<UFortItemDefinition*>(Entry->ItemDefinition) != static_cast<const UFortItemDefinition*>(Gadget))
        {
            continue;
        }

        const TArray<FGameplayAttribute>& TrackedAttributes = Gadget->TrackedAttributes;
        TArray<float>& Values = Entry->GenericAttributeValues;
        if (Values.Num() < TrackedAttributes.Num())
        {
            Values.AddZeroed(TrackedAttributes.Num() - Values.Num());
        }
        // ApplyGadgetItemAttributeSet (14.50 0x2802C70) binds and sets back one attribute after the other, so the first
        // one's change comes while the next still has its set's initial value: once the entry has its values, only the
        // changed one is written. Without the payload the changed one is the one that has NewValue, else all are written.
        const bool bHasValues = Entry->GetIntValue(EFortItemEntryState::GetGenericAttributeValueSet()) != 0;
        TArray<int32_t> Changed;
        for (int32_t Attribute = 0; bHasValues && Attribute < TrackedAttributes.Num(); ++Attribute)
        {
            const FGameplayAttribute& Tracked = FGameplayAttribute::At(TrackedAttributes, Attribute);
            float Value = 0.0f;
            if (ChangedAttribute ? Tracked.GetUProperty() == ChangedAttribute->GetUProperty()
                    : GetNumericAttributeBase(AbilitySystemComponent, Tracked, Value) && Value == NewValue)
            {
                Changed.Add(Attribute);
            }
        }
        for (int32_t Attribute = 0; Attribute < TrackedAttributes.Num(); ++Attribute)
        {
            if (Changed.Num() > 0 && !Changed.Contains(Attribute))
            {
                continue;
            }
            float Value = 0.0f;
            if (GetNumericAttributeBase(AbilitySystemComponent, FGameplayAttribute::At(TrackedAttributes, Attribute), Value))
            {
                Values[Attribute] = Value;
            }
        }
        Entry->SetStateValue(EFortItemEntryState::GetGenericAttributeValueSet(), 1);

        static bool bLoggedOnce = false;
        if (!bLoggedOnce)
        {
            bLoggedOnce = true;
            UE_LOG(LogFortPlayerController, Log, TEXT("Gadget: %s's %s keeps its tracked attributes (%d attributes, the first now %.0f)"), *GetName(), *Gadget->GetName(),
                TrackedAttributes.Num(), Values.Num() > 0 ? Values[0] : 0.0f);
        }
        if (Gadget->bDestroyGadgetWhenTrackedAttributesIsZero && AreTrackedAttributesZero(Values, TrackedAttributes.Num()))
        {
            UsedUp.Add({ static_cast<FGuid>(Entry->ItemGuid), Gadget });
        }
    }
    for (int32_t Index = 0; Index < UsedUp.Num(); ++Index)
    {
        DestroyGadgetTrackedAttributeItem(UsedUp[Index].ItemGuid, UsedUp[Index].Gadget);
    }
#endif
}

bool AFortPlayerControllerZone::KeepGadgetTrackedAttributes(UFortWorldItem* Item, AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    // 11.00 (CL-9562734 IDB): ApplyGadgetItemAttributeSet (0xD9F8A4F0) binds the tracked attributes' change delegate only
    // for a gadget with bDestroyGadgetWhenTrackedAttributesIsZero (test byte [gadget+6ACh], 1), and the bound handler is
    // stripped (0xD9F9C480 only frees its FGameplayAttribute payload), while it still sets each tracked attribute back
    // from the entry's GenericAttributeValues when the entry has GenericAttributeValueSet (state 12). RemoveGadgetData's
    // RemoveGadgetItemAttributeSet (0xD9FA49F0) saves nothing, so the Bandage Bazooka (AGID_Lotus_Mustache, the Charge of
    // FortChargingSet_HealGun, no destroy flag) came back from a drop at its AttributeInitKey's 5. The server code that
    // filled the entry isn't in the build; Core writes it from the stripped drop, before RemoveGadgetData takes the set.
    FFortItemEntry* Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
    const UFortGadgetItemDefinition* Gadget = Entry ? Cast<UFortGadgetItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
    // Where Core's OnGadgetTrackedAttributeChanged is bound it keeps the entry current already; 11.00 binds it only for a
    // gadget with bDestroyGadgetWhenTrackedAttributesIsZero (the glider item, not the Bandage Bazooka), and so do the
    // builds with the one GadgetTrackedAttributeItemInstanceId (4.1 0xFA4A1A).
    if (!Gadget || !Pawn || !UFortGadgetItemDefinition::HasTrackedAttributes() || !FFortItemEntry::HasGenericAttributeValues()
        || EFortItemEntryState::GetGenericAttributeValueSet() == Reflection::InvalidEnumValue
        || (Natives::AFortPlayerControllerZone_GadgetTrackedAttributeItemInstanceIds >= 0
            && ((!Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeHandlerHasPayload && !HasGadgetTrackedAttributeItemInstanceId())
                || Gadget->bDestroyGadgetWhenTrackedAttributesIsZero)))
    {
        return false;
    }
    const TArray<FGameplayAttribute>& TrackedAttributes = Gadget->TrackedAttributes;
    UAbilitySystemComponent* AbilitySystemComponent = TrackedAttributes.Num() > 0 ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(reinterpret_cast<AActor*>(Pawn)) : nullptr;
    if (!AbilitySystemComponent)
    {
        return false;
    }
    TArray<float> Values;
    Values.AddZeroed(TrackedAttributes.Num());
    for (int32_t Attribute = 0; Attribute < TrackedAttributes.Num(); ++Attribute)
    {
        if (!GetNumericAttributeBase(AbilitySystemComponent, FGameplayAttribute::At(TrackedAttributes, Attribute), Values[Attribute]))
        {
            return false;
        }
    }
    TArray<float>& EntryValues = Entry->GenericAttributeValues;
    if (EntryValues.Num() < Values.Num())
    {
        EntryValues.AddZeroed(Values.Num() - EntryValues.Num());
    }
    for (int32_t Attribute = 0; Attribute < Values.Num(); ++Attribute)
    {
        EntryValues[Attribute] = Values[Attribute];
    }
    Entry->SetStateValue(EFortItemEntryState::GetGenericAttributeValueSet(), 1);
    UE_LOG(LogFortPlayerController, Log, TEXT("Gadget: %s's %s keeps its tracked attributes as it leaves the inventory (%d attributes, the first %.0f)"), *reinterpret_cast<UObject*>(Pawn)->GetName(),
        *Gadget->GetName(), Values.Num(), Values[0]);
    return true;
#else
    return false;
#endif
}

bool AFortPlayerControllerZone::CanApplyInventoryGadgetData()
{
    return Natives::UFortGadgetItemDefinition_ApplyGadgetData && Natives::UObject_GetInterfaceAddress && AppliedGadgetItemsOffset() >= 0;
}

ptrdiff_t AFortPlayerControllerZone::AppliedGadgetItemsOffset()
{
    if (Natives::AFortPlayerControllerZone_GadgetTrackedAttributeItemInstanceIds >= 0)
    {
        return Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeItemGuidSet ? Natives::AFortPlayerControllerZone_GadgetTrackedAttributeItemInstanceIds : -1;
    }
    return Member_GadgetTrackedAttributeItemInstanceIds.IsAvailable() ? Member_GadgetTrackedAttributeItemInstanceIds.GetOffsetChecked() : -1;
}

int32_t AFortPlayerControllerZone::ApplyInventoryGadgetData()
{
    int32_t Applied = 0;
#if WITH_SERVER_CODE
    // 9.00 (CL-6337466) Playground's and Food Fight's big team glider (Athena_Glider_Item_BigTeamMode, CoreV2 #672) is
    // given at BusFlying by the restored give-items mutator, to players still in the aircraft. Its definition's
    // OnItemInstanceAdded (slot 0x73, 0x1508C00) calls ApplyGadgetData (0x14F62B0), whose ability set
    // (ApplyGadgetItemAbilitySet 0x17D5490) and attribute set (ApplyGadgetItemAttributeSet 0x17D5620, the glider's
    // CurrentCharges from AttributeInitKey GliderPack.BigTeamMode) both return without the controller's pawn. Nothing in
    // the build applies them later (both have ApplyGadgetData as their only caller), so the glider had no charges and no
    // ability: on its death the server logged "RemoveGadgetItemAbilitySet - Gadget Item [Athena_Glider_Item_BigTeamMode]
    // has an ability set, but applied ability set handle was invalid!". 🟡 Where Epic's server applied it once the pawn
    // came isn't in the build; Core applies it as the pawn is possessed. Only where Core restores the give-items
    // mutators, the only way the server gives a gadget to a player without a pawn.
    //
    // A kept gadget after a respawn (#689, Playground without "Drop items when eliminated"): the player pawn's death
    // (9.00 0x1752130, 8.51 0x16A04C0, 9.10 CL-6573057 0x17D2E10) empties AppliedInGameModifierAbilitySetHandles, and
    // the ability system (the player state's, which outlives the pawn) loses the ability set's grants: the glider's
    // AS_Athena_Glider_Item and its GE_Athena_GliderPackEquipped, without which the glider doesn't deploy. Its
    // FortGliderPackSet stays on that ability system and the item stays in the set of applied items, so nothing applies
    // it again. An applied item whose gadget has an ability set that isn't in the map gets RemoveGadgetData and then
    // ApplyGadgetData, the same pair a drop and pick-up runs; the charges come back from the entry's GenericAttributeValues.
    // A kept gadget without tracked attributes loses its ability set the same way (#1192, 8.51 Endgame: the hero packs
    // AGID_AshtonPack_Indigo/Turbo/Chicago/Hippo kept their weapon but lost hover, the jump attack, the block and the
    // grapple until a drop and pick-up). It is never in the set of applied items, which only ApplyGadgetItemAttributeSet
    // fills for tracked attributes, so the map alone says whether its ability set is still applied. 🟡 Epic's server
    // re-applied kept gadgets somewhere the build strips (ApplyGadgetItemAbilitySet's only caller is ApplyGadgetData,
    // whose is OnItemInstanceAdded); best guess, the new pawn's possession, where Core runs this.
    //
    // 13.20 (0x27FAEC0), 13.30 (0x286ECD0), 13.40 (0x28FF160) and 14.00 (0x296B0A0): AFortPawn's death empties the map as
    // 9.00's does, so Creative's Jetpack, kept with "Eliminated Player's Items: Keep", lost its ability. A possession without
    // a death finds the gadget still in the map and leaves it: the build records every set its getter (14.00 0x1B4C7C0)
    // loads, so one that can't be loaded is skipped here. From 11.00 on RemoveGadgetData doesn't save the tracked
    // attributes; KeepGadgetTrackedAttributes writes them to the entry first (it does nothing on the builds that save them).
    const ptrdiff_t ItemInstanceIdsOffset = AppliedGadgetItemsOffset();
    AFortPawn* const Pawn = MyFortPawn;
    AFortInventory* Inventory = Role == ROLE_Authority && Pawn ? static_cast<AFortInventory*>(WorldInventory) : nullptr;
    static UClass* const InventoryOwnerInterfaceClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInventoryOwnerInterface");
    if (!Inventory || !CanApplyInventoryGadgetData() || !InventoryOwnerInterfaceClass || !Natives::UObject_GetInterfaceAddress
        || (!AFortAthenaMutator_GiveItemsAtGamePhaseStep::AreNativesRestored() && !AFortAthenaMutator_GiveItemsAtPhase::AreNativesRestored()))
    {
        return 0;
    }
    void* const InventoryOwner = Natives::UObject_GetInterfaceAddress(this, InventoryOwnerInterfaceClass);
    const bool bCanReapply = Natives::UFortGadgetItemDefinition_RemoveGadgetData && UFortGadgetItemDefinition::HasAbilitySet() && HasAppliedInGameModifierAbilitySetHandles();
    if (!InventoryOwner)
    {
        return 0;
    }
    // The applied items, a sparse array read element by element (a free slot never holds an item's guid).
    const TArray<FGadgetTrackedAttributeItemGuid>& AppliedItems = *reinterpret_cast<const TArray<FGadgetTrackedAttributeItemGuid>*>(reinterpret_cast<const uint8_t*>(this) + ItemInstanceIdsOffset);
    const auto IsApplied = [&AppliedItems](const FGuid& ItemGuid)
    {
        for (int32_t Index = 0; Index < AppliedItems.Num(); ++Index)
        {
            if (AppliedItems[Index].ItemGuid == ItemGuid)
            {
                return true;
            }
        }
        return false;
    };

    struct FPendingGadget
    {
        UFortWorldItem* Item;
        bool bAppliedToOldPawn;
    };
    TArray<FPendingGadget> Pending;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* Item = Instances[Index];
        FFortItemEntry* Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortGadgetItemDefinition* Gadget = Entry ? Cast<UFortGadgetItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (!Gadget)
        {
            continue;
        }
        if (Gadget->TrackedAttributes.Num() > 0 && !IsApplied(static_cast<FGuid>(Entry->ItemGuid)))
        {
            Pending.Add({ Item, false });
            continue;
        }
        if (bCanReapply && Gadget->AbilitySet.ToStringReference().IsValid() && !HasItemInAppliedInGameModifierAbilitySetHandles(static_cast<FGuid>(Entry->ItemGuid))
            && Gadget->AbilitySet.LoadSynchronous())
        {
            Pending.Add({ Item, true });
        }
    }
    for (int32_t Index = 0; Index < Pending.Num(); ++Index)
    {
        UFortWorldItem* Item = Pending[Index].Item;
        UObject* Gadget = static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition);
        if (Pending[Index].bAppliedToOldPawn)
        {
            KeepGadgetTrackedAttributes(Item, Pawn);
            Natives::UFortGadgetItemDefinition_RemoveGadgetData(Gadget, InventoryOwner, Item);
        }
        Natives::UFortGadgetItemDefinition_ApplyGadgetData(Gadget, InventoryOwner, Item, false);
        ++Applied;
        UE_LOG(LogFortPlayerController, Log, TEXT("Gadget: %s's %s %s; its gadget data goes on %s now"), *GetName(), *Gadget->GetName(),
            Pending[Index].bAppliedToOldPawn ? L"has lost its applied ability set" : L"was given without a pawn", *reinterpret_cast<UObject*>(Pawn)->GetName());
    }
#endif
    return Applied;
}

// Each applied ability set of the controller's AppliedInGameModifierAbilitySetHandles, until Visit returns true.
static bool ForEachAppliedAbilitySet(const FScriptMap& Handles, TFunctionRef<bool(const FGuid& ItemGuid, FFortAbilitySetHandle& Handle)> Visit)
{
    UScriptStruct* const HandleStruct = FFortAbilitySetHandle::StaticStruct();
    if (!HandleStruct)
    {
        return false;
    }
    const FScriptMapLayout Layout = FScriptMap::GetScriptLayout(sizeof(FGuid), alignof(FGuid), HandleStruct->GetStructureSize(), HandleStruct->GetMinAlignment());
    for (int32_t Index = 0; Index < Handles.GetMaxIndex(); ++Index)
    {
        uint8_t* const Pair = Handles.IsValidIndex(Index) ? Handles.GetData(Index, Layout) : nullptr;
        if (Pair && Visit(*reinterpret_cast<const FGuid*>(Pair), *reinterpret_cast<FFortAbilitySetHandle*>(Pair + Layout.ValueOffset)))
        {
            return true;
        }
    }
    return false;
}

FFortAbilitySetHandle* AFortPlayerControllerZone::FindAppliedAbilitySetHandle(const FGuid& ItemGuid) const
{
    FFortAbilitySetHandle* Found = nullptr;
    if (HasAppliedInGameModifierAbilitySetHandles())
    {
        ForEachAppliedAbilitySet(AppliedInGameModifierAbilitySetHandles, [&](const FGuid& AppliedGuid, FFortAbilitySetHandle& Handle)
        {
            Found = AppliedGuid == ItemGuid ? &Handle : nullptr;
            return Found != nullptr;
        });
    }
    return Found;
}

bool AFortPlayerControllerZone::HasItemInAppliedInGameModifierAbilitySetHandles(const FGuid& ItemGuid) const
{
    return FindAppliedAbilitySetHandle(ItemGuid) != nullptr;
}

bool AFortPlayerControllerZone::IsAdditionalItemOfAbilitySet(const FGuid& ItemGuid) const
{
    return ForEachAppliedAbilitySet(AppliedInGameModifierAbilitySetHandles, [&ItemGuid](const FGuid&, FFortAbilitySetHandle& Handle)
    {
        return static_cast<TArray<FGuid>&>(Handle.ItemGuidsForAdditionalItems).Contains(ItemGuid);
    });
}

static UFortWorldItem* FindItemByDefinition(AFortInventory* Inventory, const UFortItemDefinition* ItemDefinition)
{
    FFortItemList& ItemList = Inventory->Inventory;
    const TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (UFortWorldItem* const Item : Instances)
    {
        if (Item && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) == ItemDefinition)
        {
            return Item;
        }
    }
    return nullptr;
}

void AFortPlayerControllerZone::GiveAdditionalItems(UFortAbilitySet* AbilitySet, const FGuid& ItemGuid)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = WorldInventory;
    // Taken away again in the same tick.
    if (!Inventory || !Inventory->FindWorldItem(ItemGuid) || !FindAppliedAbilitySetHandle(ItemGuid))
    {
        return;
    }
    const TArray<UFortWorldItemDefinition*>& AdditionalItems = AbilitySet->AdditionalItemsToAdd;
    for (UFortWorldItemDefinition* const ItemDefinition : AdditionalItems)
    {
        if (!ItemDefinition)
        {
            continue;
        }
        // One the inventory still has serves this set too: a gadget kept through a respawn has its set applied again
        // (ApplyInventoryGadgetData), and the death emptied the handles.
        UFortWorldItem* Item = FindItemByDefinition(Inventory, ItemDefinition);
        if (!Item)
        {
            UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(this, nullptr), ItemDefinition, 1, false);
            Item = FindItemByDefinition(Inventory, ItemDefinition);
        }
        // Looked up after the give: the item's own ability set may have grown the map.
        FFortAbilitySetHandle* const Handle = Item ? FindAppliedAbilitySetHandle(ItemGuid) : nullptr;
        if (Handle)
        {
            const FGuid AdditionalGuid = static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid;
            static_cast<TArray<FGuid>&>(Handle->ItemGuidsForAdditionalItems).AddUnique(AdditionalGuid);
        }
        UE_LOG(LogFortPlayerController, Log, TEXT("Ability set: %s's %s comes with %s%s"), *GetName(), *AbilitySet->GetName(), *ItemDefinition->GetName(), Handle ? L"" : L" (not given)");
    }
#endif
}

void AFortPlayerControllerZone::RemoveAdditionalItems(UFortAbilitySet* AbilitySet)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = WorldInventory;
    const TArray<UFortWorldItemDefinition*>& AdditionalItems = AbilitySet->AdditionalItemsToAdd;
    for (UFortWorldItemDefinition* const ItemDefinition : AdditionalItems)
    {
        // By definition, not by the handle's guids, which a death has emptied; one another applied set names stays.
        UFortWorldItem* const Item = Inventory && ItemDefinition ? FindItemByDefinition(Inventory, ItemDefinition) : nullptr;
        if (!Item)
        {
            continue;
        }
        const FFortItemEntry& Entry = Item->ItemEntry;
        const FGuid AdditionalGuid = Entry.ItemGuid;
        if (!IsAdditionalItemOfAbilitySet(AdditionalGuid) && RemoveInventoryItem(AdditionalGuid, Entry.Count, true, true))
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Ability set: %s's %s goes with %s"), *GetName(), *ItemDefinition->GetName(), *AbilitySet->GetName());
        }
    }
#endif
}

bool AFortPlayerControllerZone::ApplyItemAbilitySet(UFortAbilitySet* AbilitySet, UFortItem* Item)
{
    const bool bApplied = ApplyItemAbilitySetOG(reinterpret_cast<uint8_t*>(this) + GadgetOwnerOffset, AbilitySet, Item);
#if WITH_SERVER_CODE
    UFortWorldItem* const WorldItem = bApplied && AbilitySet && static_cast<TArray<UFortWorldItemDefinition*>&>(AbilitySet->AdditionalItemsToAdd).Num() > 0 ? Cast<UFortWorldItem>(Item) : nullptr;
    if (WorldItem && GetWorld())
    {
        // On the next tick, out of the inventory's update that adds the item (OnItemInstanceAdded), as for the removal below.
        const TWeakObjectPtr<AFortPlayerControllerZone> WeakThis(this);
        const TWeakObjectPtr<UFortAbilitySet> WeakSet(AbilitySet);
        const FGuid ItemGuid = static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemGuid;
        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakSet, ItemGuid]()
        {
            if (WeakThis.Get() && WeakSet.Get())
            {
                WeakThis.Get()->GiveAdditionalItems(WeakSet.Get(), ItemGuid);
            }
        }));
    }
#endif
    return bApplied;
}

bool AFortPlayerControllerZone::RemoveItemAbilitySet(UFortAbilitySet* AbilitySet, UFortItem* Item)
{
    const bool bRemoved = RemoveItemAbilitySetOG(reinterpret_cast<uint8_t*>(this) + GadgetOwnerOffset, AbilitySet, Item);
#if WITH_SERVER_CODE
    if (AbilitySet && static_cast<TArray<UFortWorldItemDefinition*>&>(AbilitySet->AdditionalItemsToAdd).Num() > 0 && GetWorld())
    {
        const TWeakObjectPtr<AFortPlayerControllerZone> WeakThis(this);
        const TWeakObjectPtr<UFortAbilitySet> WeakSet(AbilitySet);
        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, WeakSet]()
        {
            if (WeakThis.Get() && WeakSet.Get())
            {
                WeakThis.Get()->RemoveAdditionalItems(WeakSet.Get());
            }
        }));
    }
#endif
    return bRemoved;
}

bool AFortPlayerControllerZone::ApplyItemAbilitySetHK(uint8_t* This, UFortAbilitySet* AbilitySet, UFortItem* Item)
{
    return reinterpret_cast<AFortPlayerControllerZone*>(This - GadgetOwnerOffset)->ApplyItemAbilitySet(AbilitySet, Item);
}

bool AFortPlayerControllerZone::RemoveItemAbilitySetHK(uint8_t* This, UFortAbilitySet* AbilitySet, UFortItem* Item)
{
    return reinterpret_cast<AFortPlayerControllerZone*>(This - GadgetOwnerOffset)->RemoveItemAbilitySet(AbilitySet, Item);
}

// Where the controller's IFortInventoryOwnerInterface starts, 0 where it isn't found.
static ptrdiff_t InventoryOwnerInterfaceOffset(UClass* ControllerClass)
{
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    UObject* const Default = ControllerClass && UFortInventoryOwnerInterface::StaticClass() && Natives::UObject_GetInterfaceAddress ? ControllerClass->GetDefaultObject(false) : nullptr;
    const auto* const Interface = Default ? static_cast<const uint8_t*>(Natives::UObject_GetInterfaceAddress(Default, UFortInventoryOwnerInterface::StaticClass())) : nullptr;
    return Interface ? Interface - reinterpret_cast<const uint8_t*>(Default) : 0;
}

void AFortPlayerControllerZone::HookItemAbilitySets()
{
#if WITH_SERVER_CODE
    // 14.10 (CL-14312695) adds UFortAbilitySet::AdditionalItemsToAdd and the handle's ItemGuidsForAdditionalItems. In the
    // Marvel modes Iron Man's repulsors, Doctor Doom's chain lightning, She-Hulk's fists and Wolverine's claws name their
    // jump's gadget there (the Battle Royale versions don't). Epic fills and empties them in UFortAbilitySet::EquipAbilitySet
    // (0x1BE2F90) and UnequipAbilitySet (0x1BE7AC0), where the build compiled it out with no call left. Best guess: the
    // controller's two virtuals that call those for a gadget, whose bodies are the build's own and run first.
    if (!UFortAbilitySet::StaticClass() || !UFortAbilitySet::HasAdditionalItemsToAdd() || !FFortAbilitySetHandle::StaticStruct() || !FFortAbilitySetHandle::HasItemGuidsForAdditionalItems()
        || !HasAppliedInGameModifierAbilitySetHandles() || ApplyItemAbilitySetOG)
    {
        return;
    }
    // Adjacent slots (0x411, 0x412): the one displacement ApplyGadgetData (0x26F85F0) calls whose next RemoveGadgetData
    // (0x2712080) calls. Above UObject::ProcessEvent's, as a controller's own are: the two also call an interface's +0x8 and
    // a soft pointer's +0x10.
    int32_t ApplyIndex = -1;
    int32_t Pairs = 0;
    if (Natives::UFortGadgetItemDefinition_ApplyGadgetData && Natives::UFortGadgetItemDefinition_RemoveGadgetData && (Natives::ProcessEventIndex >= 0 || Finder::ResolveProcessEvent()))
    {
        const auto Removes = Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Natives::UFortGadgetItemDefinition_RemoveGadgetData));
        for (const int32_t Displacement : Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Natives::UFortGadgetItemDefinition_ApplyGadgetData)))
        {
            for (const int32_t Remove : Removes)
            {
                if (Displacement % 8 == 0 && Displacement / 8 > Natives::ProcessEventIndex && Remove == Displacement + 8 && ApplyIndex != Displacement / 8)
                {
                    ApplyIndex = Displacement / 8;
                    ++Pairs;
                }
            }
        }
        // 14.30 (CL-14456520) makes them IFortInventoryOwnerInterface's (ApplyGadgetData 0x279A730 calls +0x120, RemoveGadgetData
        // 0x27B4900 +0x128; the controller's 0x2B63910 and 0x2B7F4A0), for the AI's controllers as well.
        const ptrdiff_t InterfaceOffset = Pairs == 0 ? InventoryOwnerInterfaceOffset(StaticClass()) : 0;
        for (const int32_t Displacement : InterfaceOffset > 0 ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(Natives::UFortGadgetItemDefinition_ApplyGadgetData)) : std::vector<int32_t>())
        {
            for (const int32_t Remove : Removes)
            {
                if (Displacement % 8 == 0 && Displacement > 0x10 && Displacement / 8 < Natives::ProcessEventIndex && Remove == Displacement + 8 && ApplyIndex != Displacement / 8)
                {
                    ApplyIndex = Displacement / 8;
                    GadgetOwnerOffset = InterfaceOffset;
                    ++Pairs;
                }
            }
        }
    }
    if (Pairs != 1)
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerControllerGameplay::ApplyItemAbilitySet slot not found (%d candidates); ability sets give no additional items"), Pairs);
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + GadgetOwnerOffset) : nullptr;
        if (!VTable || VTable[ApplyIndex] == reinterpret_cast<void*>(&ApplyItemAbilitySetHK))
        {
            continue;
        }
        const auto Apply = reinterpret_cast<decltype(ApplyItemAbilitySetOG)>(VTable[ApplyIndex]);
        const auto Remove = reinterpret_cast<decltype(RemoveItemAbilitySetOG)>(VTable[ApplyIndex + 1]);
        ApplyItemAbilitySetOG = ApplyItemAbilitySetOG ? ApplyItemAbilitySetOG : Apply;
        RemoveItemAbilitySetOG = RemoveItemAbilitySetOG ? RemoveItemAbilitySetOG : Remove;
        // A class with bodies of its own keeps them (none on 14.10).
        if (Apply == ApplyItemAbilitySetOG && Remove == RemoveItemAbilitySetOG)
        {
            Hooks::SwapVTable(L"AFortPlayerControllerGameplay::ApplyItemAbilitySet", VTable, ApplyIndex, reinterpret_cast<void*>(&ApplyItemAbilitySetHK));
            Hooks::SwapVTable(L"AFortPlayerControllerGameplay::RemoveItemAbilitySet", VTable, ApplyIndex + 1, reinterpret_cast<void*>(&RemoveItemAbilitySetHK));
        }
    }
#endif
}

void AFortPlayerControllerZone::DestroyGadgetTrackedAttributeItem(const FGuid& ItemGuid, const UFortGadgetItemDefinition* GadgetItemDefinition)
{
#if WITH_SERVER_CODE
    // Core's: on the next tick (the engine's FTimerManager). The change comes in the middle of the ability system's
    // attribute update, and the item's removal takes the gadget's ability set and this delegate's binding away
    // (UFortGadgetItemDefinition::RemoveGadgetData).
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }
    const TWeakObjectPtr<AFortPlayerControllerZone> WeakThis(this);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakThis, ItemGuid, GadgetItemDefinition]
    {
        AFortPlayerControllerZone* Controller = WeakThis.Get();
        AFortInventory* Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
        UFortWorldItem* Item = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
        FFortItemEntry* Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        // Gone already (a second change at 0 in the same tick).
        if (!Entry || static_cast<UFortItemDefinition*>(Entry->ItemDefinition) != static_cast<const UFortItemDefinition*>(GadgetItemDefinition))
        {
            return;
        }
        // Still used up: nothing gave it back in between.
        if (!AreTrackedAttributesZero(Entry->GenericAttributeValues, GadgetItemDefinition->TrackedAttributes.Num()) || !Controller->RemoveInventoryItem(ItemGuid, Entry->Count, true, true))
        {
            return;
        }
        AFortPlayerStateZone* FortPlayerState = Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
        const bool bEffects = FortPlayerState && AFortPlayerStateZone::FindStaticFunction_MulticastTriggerOnGadgetTrackedAttributeDestroyedFX();
        if (bEffects)
        {
            FortPlayerState->MulticastTriggerOnGadgetTrackedAttributeDestroyedFX(GadgetItemDefinition);
        }
        UE_LOG(LogFortPlayerController, Log, TEXT("Gadget: %s's %s is used up and goes%s"), *Controller->GetName(), *GadgetItemDefinition->GetName(), bEffects ? L"" : L" (no destroy effects)");
    }));
#endif
}

void AFortPlayerControllerZone::HookGadgetTrackedAttributeDelegate()
{
    // 4.0+ (FFortItemEntry::GenericAttributeValues, the gadget's TrackedAttributes): restored only where the build binds
    // the shared empty function (Finder::GadgetTrackedAttributeBind says which).
    if (!UFortGadgetItemDefinition::HasTrackedAttributes() || !FFortItemEntry::HasGenericAttributeValues()
        || EFortItemEntryState::GetGenericAttributeValueSet() == Reflection::InvalidEnumValue)
    {
        return;
    }
    const bool bSingleItemGuid = HasGadgetTrackedAttributeItemInstanceId();
    Finder::FGadgetTrackedAttributeBind Bind = Finder::GadgetTrackedAttributeBind(UFortGadgetItemDefinition::TrackedAttributesOffset(), bSingleItemGuid);
    if (Bind.Function)
    {
        const ptrdiff_t InterfaceOffset = InventoryOwnerInterfaceOffset(StaticClass());
        if (InterfaceOffset > 0 && Finder::GadgetTrackedAttributeBindOfInterface(Bind, *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(StaticClass()->GetDefaultObject(false)) + InterfaceOffset)))
        {
            GadgetOwnerOffset = InterfaceOffset;
            Bind.ItemInstanceIds += InterfaceOffset;
        }
        else
        {
            UE_LOG(LogFortPlayerController, Log, TEXT("Finder: ApplyGadgetItemAttributeSet binds no stripped handler: the tracked attributes' handler is native in this build"));
        }
    }
    const ptrdiff_t ItemInstanceIds = bSingleItemGuid ? GadgetTrackedAttributeItemInstanceIdOffset() : Bind.ItemInstanceIds;
    if (!Bind.Lea || ItemInstanceIds < 0)
    {
        return;
    }
    Natives::AFortPlayerControllerZone_GadgetTrackedAttributeItemInstanceIds = ItemInstanceIds;
    Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeItemGuidSet = Bind.bItemGuidSet;
    Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeHandlerHasPayload = Bind.bAttributePayload;
    Hooks::RedirectAddress(L"AFortPlayerControllerZone::OnGadgetTrackedAttributeChanged (ApplyGadgetItemAttributeSet's binding)", Bind.Lea,
        Bind.bAttributePayload ? reinterpret_cast<void*>(&OnGadgetTrackedAttributeChangedPayloadHK) : reinterpret_cast<void*>(&OnGadgetTrackedAttributeChangedHK));
}

// AFortPlayerControllerZone's allow flag for ServerRequestLoadoutRefresh, which AllowLoadoutRefresh sets. 12.50's layout
// has no member for it (the class's reflected members end before its stripped server state, and 21.40's layout names
// none), so the controllers allowed are kept here.
static TArray<FWeakObjectPtr> LoadoutRefreshAllowedControllers;

void AFortPlayerControllerZone::AllowLoadoutRefresh()
{
#if WITH_SERVER_CODE
    LoadoutRefreshAllowedControllers.RemoveAll([](const FWeakObjectPtr& Controller) { return !Controller.IsValid(); });
    const FWeakObjectPtr Self(reinterpret_cast<UObject*>(this));
    if (!LoadoutRefreshAllowedControllers.ContainsByPredicate([&Self](const FWeakObjectPtr& Controller) { return Controller == Self; }))
    {
        LoadoutRefreshAllowedControllers.Add(Self);
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("AllowLoadoutRefresh: %s may refresh their loadout"), *GetNameSafe(this));
#endif
}

DEFINE_FUNCTION(AFortPlayerControllerZone::execAllowLoadoutRefresh)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    reinterpret_cast<AFortPlayerControllerZone*>(Context)->AllowLoadoutRefresh();
    P_NATIVE_END;
}

void AFortPlayerControllerZone::ServerRequestLoadoutRefresh_ImplementationHK(AFortPlayerControllerZone* This)
{
    This->ServerRequestLoadoutRefresh_Implementation();
}

void AFortPlayerControllerZone::ServerRequestLoadoutRefresh_Implementation()
{
#if WITH_SERVER_CODE
    // Only after the booth allowed it, once: the locker's changes (SetCosmeticLockerSlot) went to the backend from the
    // client, so the server's copy of the athena profile is queried again before the loadout is built from it.
    const FWeakObjectPtr Self(reinterpret_cast<UObject*>(this));
    const int32_t Allowed = LoadoutRefreshAllowedControllers.IndexOfByPredicate([&Self](const FWeakObjectPtr& Controller) { return Controller == Self; });
    if (Allowed == INDEX_NONE)
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("ServerRequestLoadoutRefresh: %s asked without AllowLoadoutRefresh; ignored"), *GetNameSafe(this));
        return;
    }
    LoadoutRefreshAllowedControllers.RemoveAtSwap(Allowed);

    UObject* const ProfileObject = AFortPlayerController::HasAthenaProfile() ? static_cast<UObject*>(AthenaProfile) : nullptr;
    UMcpProfile* const Profile = ProfileObject && UMcpProfile::StaticClass() && ProfileObject->IsA(UMcpProfile::StaticClass()) ? static_cast<UMcpProfile*>(ProfileObject) : nullptr;
    using FOnQueryComplete = TBaseDelegate<void, const FMcpQueryResult&>;
    const FOnQueryComplete OnComplete = FOnQueryComplete::CreateUObject(this, &AFortPlayerControllerZone::OnLoadoutRefreshQueryComplete);
    if (!Profile || !Profile->QueryProfile(OnComplete))
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("ServerRequestLoadoutRefresh: %s's athena profile can't be queried (%s); their loadout is built from the profile as it is"),
            *GetNameSafe(this), Profile ? L"UMcpProfile::QueryProfile not found" : L"no profile");
        // The profile as the server has it: a succeeded answer.
        alignas(16) uint8_t Result[0x40] = {};
        Result[0] = 1;
        OnLoadoutRefreshQueryComplete(*reinterpret_cast<const FMcpQueryResult*>(Result));
        return;
    }
    UE_LOG(LogFortPlayerController, Log, TEXT("ServerRequestLoadoutRefresh: %s's athena profile is queried again"), *GetNameSafe(this));
#endif
}

void AFortPlayerControllerZone::OnLoadoutRefreshQueryComplete(const FMcpQueryResult& Result)
{
#if WITH_SERVER_CODE
    // FMcpQueryResult begins with FOnlineError: bSucceeded, then ErrorCode at +0x18. A failed query still rebuilds the
    // loadout from the profile as the server has it, so the client's booth ability (waiting for the pawn's
    // OnFinishedCharacterCustomization) can end.
    const bool bSucceeded = *reinterpret_cast<const bool*>(&Result);
    if (!bSucceeded)
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("ServerRequestLoadoutRefresh: %s's athena profile query failed (%s)"), *GetNameSafe(this),
            **reinterpret_cast<const FString*>(reinterpret_cast<const uint8_t*>(&Result) + 0x18));
    }

    // As AFortPlayerController::GetOrInitializeHero (12.50 0x2341040) sets it at spawn, with bForceRefresh so the profile
    // builds its loadout from the locker again.
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(this));
    UScriptStruct* const LoadoutStruct = Controller && AFortPlayerControllerAthena::HasCosmeticLoadout() ? FFortAthenaLoadout::StaticStruct() : nullptr;
    if (!LoadoutStruct || !Finder::ResolveAthenaLoadoutWithOverridesLive())
    {
        return;
    }
    FStructOnScope Loadout(LoadoutStruct);
    bool bValid = false;
    Natives::AFortPlayerController_GetAthenaLoadoutWithOverridesInternal(this, reinterpret_cast<FFortAthenaLoadout*>(Loadout.GetStructMemory()), true, &bValid);
    if (!bValid)
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("ServerRequestLoadoutRefresh: %s has no valid athena loadout; it stays as it was"), *GetNameSafe(this));
        return;
    }
    LoadoutStruct->CopyScriptStruct(Controller->GetCosmeticLoadout(), Loadout.GetStructMemory());

    // The new outfit's hero (#1160: the outfit only changed after the match). The player state's parts are the hero's:
    // ApplyCharacterCustomizationToPlayerOnAuthority (12.50 0x23C6700) dresses it from GetOrInitializeHero's hero and
    // takes only the variants from the loadout, and AFortPlayerControllerAthena::GetOrInitializeHero (0x19A8670)
    // returns the controller's hero for as long as its weak pointer holds one, so the spawn's hero kept dressing the
    // player. With the pointer empty it does what it did at spawn: the loadout from the profile, a hero of the
    // loadout's Character (HeroDefinition), and TrySetHero (the player state's hero and the controller's pointer).
    // Core's: what Epic's stripped refresh did to the hero isn't in any build Core has.
    const ptrdiff_t HeroOffset = Finder::AthenaControllerHeroOffset();
    if (HeroOffset > 0)
    {
        reinterpret_cast<FWeakObjectPtr*>(reinterpret_cast<uint8_t*>(this) + HeroOffset)->Reset();
        Controller->GetOrInitializeHero();
    }
    else
    {
        UE_LOG(LogFortPlayerController, Warning, TEXT("ServerRequestLoadoutRefresh: %s keeps their hero (the controller's hero pointer wasn't found); the new outfit's parts won't show"), *GetNameSafe(this));
    }
    Controller->ForceNetUpdate();

    AFortPlayerPawnAthena* const Pawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Controller->GetPawn()));
    if (Pawn && Pawn->HasCustomizationLoadout())
    {
        LoadoutStruct->CopyScriptStruct(Pawn->GetCosmeticLoadout(), Loadout.GetStructMemory());
        Pawn->CallCosmeticLoadoutOnRep();
        Pawn->ForceNetUpdate();
    }

    // The outfit's and back bling's parts, as Possess has them dressed (ApplyCharacterCustomization reads the
    // controller's hero and cosmetic loadout).
    AFortPlayerState* const PartsState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    if (PartsState && Pawn && AFortPlayerState::CanApplyCharacterCustomization())
    {
        PartsState->ApplyCharacterCustomization(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)));
        PartsState->OnRep_CharacterParts();
        PartsState->ForceNetUpdate();
    }

    Controller->SwapLoadoutPickaxe();
    UE_LOG(LogFortPlayerController, Log, TEXT("ServerRequestLoadoutRefresh: %s's loadout refreshed (outfit %s)"), *GetNameSafe(this),
        *GetNameSafe(reinterpret_cast<UObject*>(static_cast<UAthenaCharacterItemDefinition*>(Controller->GetCosmeticLoadout()->Character))));
#endif
}

void AFortPlayerControllerZone::HookLoadoutRefresh()
{
#if WITH_SERVER_CODE
    // 12.50 on: the booths' AllowLoadoutRefresh. 12.21-12.41 have ServerRequestLoadoutRefresh without it (and no booth);
    // they keep it as the build has it.
    UFunction* const AllowFunction = FindStaticFunction_AllowLoadoutRefresh();
    UFunction* const RequestFunction = AllowFunction ? FindStaticFunction_ServerRequestLoadoutRefresh() : nullptr;
    if (!RequestFunction || !(Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        return;
    }
    // Its exec is shared with other empty natives: the UFunction gets its own.
    AllowFunction->SetNativeFunc(&execAllowLoadoutRefresh);
    UE_LOG(LogFortPlayerController, Log, TEXT("Hook AFortPlayerControllerZone::AllowLoadoutRefresh: native"));

    // The RPC's exec (12.50 0x2A2A0D0) calls the _Implementation through the vtable.
    const int32_t Index = Finder::ImplementationIndex(RequestFunction);
    if (Index < 0)
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerControllerZone::ServerRequestLoadoutRefresh_Implementation slot not found"));
        return;
    }
    Finder::ResolveMcpProfileQuery();
    Finder::ResolveAthenaLoadoutWithOverridesLive();
    Finder::AthenaControllerHeroOffset();
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
        {
            Hooks::SwapVTable(L"AFortPlayerControllerZone::ServerRequestLoadoutRefresh_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerRequestLoadoutRefresh_ImplementationHK));
        }
    }
#endif
}

void AFortPlayerControllerZone::HookVTables()
{
    HookPossessionVTables();
    HookGameplayVoteVTables();
    HookGadgetTrackedAttributeDelegate();
    HookItemAbilitySets();
    HookLoadoutRefresh();

    // 8.00 (CL-5203069) moves the RPC to AFortPlayerControllerPvE, which restores it there.
    UFunction* TeleportCameraFunction = FindStaticFunction_ServerTriggerSetupTeleportCameraEvent();
    if (!TeleportCameraFunction)
    {
        return;
    }
    const int32_t Index = Finder::ImplementationIndex(TeleportCameraFunction);
    if (Index < 0)
    {
        UE_LOG(LogFortPlayerController, Error, TEXT("Finder: AFortPlayerControllerZone::ServerTriggerSetupTeleportCameraEvent_Implementation slot not found"));
        return;
    }

    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortPlayerControllerZone::ServerTriggerSetupTeleportCameraEvent_Implementation", VTable, Index, reinterpret_cast<void*>(&ServerTriggerSetupTeleportCameraEvent_ImplementationHK));
        }
    }
}

void AFortPlayerControllerZone::ServerTriggerSetupTeleportCameraEvent_ImplementationHK(AFortPlayerControllerZone* This)
{
    This->ServerTriggerSetupTeleportCameraEvent_Implementation();
}
