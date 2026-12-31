#include "pch.h"
#include "DeployableBases/FortDeployableBaseLibrary.h"
#include "AbilitySystemComponent.h"
#include "Building/BuildingTrapDefender.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "DeployableBases/FortDeployableBaseManager.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameModeZone.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "GameFramework/GameModeBase.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Misc/Optional.h"
#include "Natives.h"
#include "Online/FortGameSession.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerControllerDeployableBase.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "StructArray.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogDeployableBase, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDeployableBase)

namespace
{
    // An exec's parameters, stepped into a buffer laid out as the function's (arrays and structs included).
    class FExecParms
    {
    public:
        FExecParms(void* TheStack, UFunction* InFunction)
            : Function(InFunction)
        {
            if (!Function)
            {
                return;
            }
            Buffer.AddZeroed(static_cast<int32_t>(FMath::Max<size_t>(Function->ParmsSize, Function->GetPropertiesSize()) + sizeof(uint64_t)));
            Function->InitializeStruct(Buffer.GetData());
            for (UProperty* Property = Function->GetChildProperties(); Property; Property = Property->Next)
            {
                if ((Property->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm)
                {
                    P_STACK.StepCompiledIn<UProperty>(Buffer.GetData() + Property->GetOffset_ForInternal());
                }
            }
            P_FINISH;
        }

        FExecParms(const FExecParms&) = delete;
        FExecParms& operator=(const FExecParms&) = delete;

        ~FExecParms()
        {
            if (Function)
            {
                Function->DestroyStruct(Buffer.GetData());
            }
        }

        template <typename T>
        T* Find(const wchar_t* Name)
        {
            UProperty* Property = Function ? Function->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
            return Property && static_cast<size_t>(Property->GetSize()) == sizeof(T) ? reinterpret_cast<T*>(Buffer.GetData() + Property->GetOffset_ForInternal()) : nullptr;
        }

    private:
        UFunction* Function;
        TArray<uint8_t> Buffer;
    };
}

static int32_t WorldLevelOf(UObject* WorldContextObject)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0;
}

static TArray<AFortPlayerController*> PlayerControllersOf(UObject* WorldContextObject)
{
    TArray<AFortPlayerController*> PlayerControllers;
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World)
    {
        return PlayerControllers;
    }
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (PlayerController)
        {
            PlayerControllers.Add(PlayerController);
        }
    }
    return PlayerControllers;
}

// The Horde Skill Tree's unlocks a player owns are gameplay tags on their ability system (the homebase nodes' tags,
// Unlocks.Horde.*). It is the player state's, so a player waiting to respawn, who has no pawn, still has it.
static bool OwnsUnlock(AFortPlayerController* PlayerController, const FGameplayTag& RequiredTag)
{
    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    UAbilitySystemComponent* AbilitySystem = Pawn ? static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent) : nullptr;
    if (!AbilitySystem)
    {
        AFortPlayerState* PlayerState = PlayerController ? Cast<AFortPlayerState>(static_cast<APlayerState*>(PlayerController->PlayerState)) : nullptr;
        AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
    }
    if (!AbilitySystem || !RequiredTag.IsValid())
    {
        return !RequiredTag.IsValid();
    }
    FGameplayTagContainer OwnedTags;
    AbilitySystem->GetOwnedGameplayTags(OwnedTags);
    return OwnedTags.HasTag(RequiredTag);
}

// The tier groups plus the manager's skill tree unlocks (CombatZoneStart... or CombatZoneWaveComplete...) the player
// owns.
static TArray<FName> TierGroupsFor(AFortPlayerController* PlayerController, const TArray<FName>& TierGroups, AFortDeployableBaseManager* Manager, bool bWaveComplete)
{
    TArray<FName> Groups = TierGroups;
    UFortDeployableBaseSkillTreeUnlocks* Unlocks = Manager ? static_cast<UFortDeployableBaseSkillTreeUnlocks*>(Manager->SupportedSkillTreeBasedUnlocks) : nullptr;
    if (!Unlocks)
    {
        return Groups;
    }
    TStructArray<FFortTaggedDeployableBaseLootUnlock>& LootUnlocks = bWaveComplete ? static_cast<TStructArray<FFortTaggedDeployableBaseLootUnlock>&>(Unlocks->CombatZoneWaveCompleteLootGrantUnlocks)
                                                                                    : static_cast<TStructArray<FFortTaggedDeployableBaseLootUnlock>&>(Unlocks->CombatZoneStartLootGrantUnlocks);
    for (int32_t Index = 0; Index < LootUnlocks.Num(); ++Index)
    {
        FFortTaggedDeployableBaseLootUnlock& Unlock = LootUnlocks[Index];
        if (OwnsUnlock(PlayerController, Unlock.RequiredTag))
        {
            Groups.Add(Unlock.LootTierGroup);
        }
    }
    return Groups;
}

// Rolls each tier group at the world's level and gives the player what it drops. Returns the items given, which also go
// to OutItems.
static int32_t GiveTierGroupLoot(UObject* WorldContextObject, AFortPlayerController* PlayerController, const TArray<FName>& TierGroups, FString& OutGiven,
    TStructArray<FItemAndCount>& OutItems)
{
    const int32_t WorldLevel = WorldLevelOf(WorldContextObject);
    int32_t Given = 0;
    for (const FName& TierGroup : TierGroups)
    {
        TStructArray<FFortItemEntry> LootDrops{};
        UFortKismetLibrary::PickLootDrops(WorldContextObject, LootDrops, TierGroup, WorldLevel, -1);
        for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
        {
            FFortItemEntry& Entry = LootDrops[Index];
            UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition));
            const int32_t Count = Entry.Count;
            if (!ItemDefinition || Count <= 0)
            {
                continue;
            }
            UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, ItemDefinition, Count, true, FMath::Max<int32_t>(Entry.Level, 1));
            if (FItemAndCount::StaticStruct())
            {
                FItemAndCount& GivenItem = OutItems.AddDefaulted();
                GivenItem.Count = Count;
                GivenItem.Item = ItemDefinition;
            }
            OutGiven += FString::Printf(L"%s%s x%d", OutGiven.IsEmpty() ? L"" : L", ", *ItemDefinition->GetName(), Count);
            ++Given;
        }
        LootDrops.Empty();
    }
    return Given;
}

bool UFortDeployableBaseLibrary::IsWorldItemDefValidToPersistForDeployableBasePlayerInventory(const UFortWorldItemDefinition* ItemDefinition)
{
    Reflection::FParams Params(StaticFunction_IsWorldItemDefValidToPersistForDeployableBasePlayerInventory());
    Params.Set(L"ItemDefinition", ItemDefinition);
    return Params.Call(StaticClass()->GetDefaultObject()) && Params.Take<bool>(L"ReturnValue");
}

void UFortDeployableBaseLibrary::SetupDeployableBaseCombatZoneInventoriesOnPlayers(UObject* WorldContextObject, const TArray<FName>& TierGroups, const TArray<AFortPlayerController*>& PlayerControllers)
{
#if WITH_SERVER_CODE
    AFortDeployableBaseManager* Manager = AFortDeployableBaseManager::GetCurrent(WorldContextObject);
    for (int32_t Index = 0; Index < PlayerControllers.Num(); ++Index)
    {
        AFortPlayerController* PlayerController = PlayerControllers[Index];
        if (!PlayerController)
        {
            continue;
        }
        FString Given;
        TStructArray<FItemAndCount> Items;
        const TArray<FName> Groups = TierGroupsFor(PlayerController, TierGroups, Manager, false);
        const int32_t Count = GiveTierGroupLoot(WorldContextObject, PlayerController, Groups, Given, Items);
        UE_LOG(LogDeployableBase, Log, TEXT("Horde: tier start inventory for %s: %d item(s) from %d tier group(s) at world level %d: %s"), *PlayerController->GetName(), Count, Groups.Num(),
            WorldLevelOf(WorldContextObject), Given.IsEmpty() ? L"none" : *Given);
        // Best guess at Epic's site: the HUD's "Starting Items Granted" alert goes with the grant it announces.
        if (AFortPlayerControllerDeployableBase* HordePlayer = AFortPlayerControllerDeployableBase::HasHordeAlerts() ? Cast<AFortPlayerControllerDeployableBase>(PlayerController) : nullptr)
        {
            HordePlayer->ClientOnHordeTierInitialized(Items);
        }
        Items.Empty();
    }
#endif
}

void UFortDeployableBaseLibrary::GrantPlayersCompletedWaveRewards(UObject* WorldContextObject, int32_t Tier, int32_t Wave, int32_t NumberOfPlayers, const TArray<FName>& TierGroups)
{
#if WITH_SERVER_CODE
    AFortDeployableBaseManager* Manager = AFortDeployableBaseManager::GetCurrent(WorldContextObject);
    const TArray<AFortPlayerController*> PlayerControllers = PlayerControllersOf(WorldContextObject);
    UE_LOG(LogDeployableBase, Log, TEXT("Horde: wave %d of tier %d won (%d player(s) at its start, %d now), granting its rewards"), Wave, Tier, NumberOfPlayers, PlayerControllers.Num());
    for (AFortPlayerController* PlayerController : PlayerControllers)
    {
        FString Given;
        TStructArray<FItemAndCount> Rewards;
        const TArray<FName> Groups = TierGroupsFor(PlayerController, TierGroups, Manager, true);
        const int32_t Count = GiveTierGroupLoot(WorldContextObject, PlayerController, Groups, Given, Rewards);
        UE_LOG(LogDeployableBase, Log, TEXT("Horde: wave %d rewards for %s: %d item(s): %s"), Wave, *PlayerController->GetName(), Count, Given.IsEmpty() ? L"none" : *Given);
        // Best guess at Epic's site: the HUD's "Wave {X} Complete, New resources Added to Inventory!" goes with the rewards.
        if (AFortPlayerControllerDeployableBase* HordePlayer = AFortPlayerControllerDeployableBase::HasHordeAlerts() ? Cast<AFortPlayerControllerDeployableBase>(PlayerController) : nullptr)
        {
            HordePlayer->ClientOnHordeWaveComplete(Wave, Rewards);
        }
        Rewards.Empty();
    }
#endif
}

void UFortDeployableBaseLibrary::ResetDeployableBaseHordePlayerInventories(UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    for (AFortPlayerController* PlayerController : PlayerControllersOf(WorldContextObject))
    {
        AFortInventory* Inventory = PlayerController->WorldInventory;
        if (!Inventory)
        {
            continue;
        }
        TArray<TPair<FGuid, int32_t>> Removing;
        FFortItemList& ItemList = Inventory->Inventory;
        TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
        for (int32_t Index = 0; Index < Instances.Num(); ++Index)
        {
            UFortWorldItem* WorldItem = Instances[Index];
            FFortItemEntry* ItemEntry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
            UFortWorldItemDefinition* ItemDefinition = ItemEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry->ItemDefinition)) : nullptr;
            if (ItemDefinition && IsWorldItemDefValidToPersistForDeployableBasePlayerInventory(ItemDefinition))
            {
                Removing.Add({ ItemEntry->ItemGuid, static_cast<int32_t>(ItemEntry->Count) });
            }
        }
        int32_t Removed = 0;
        for (const auto& [ItemGuid, Count] : Removing)
        {
            Removed += PlayerController->RemoveInventoryItem(ItemGuid, Count, true) ? 1 : 0;
        }
        UE_LOG(LogDeployableBase, Log, TEXT("Horde: reset %s's combat zone inventory (%d of %d item stack(s) removed)"), *PlayerController->GetName(), Removed, Removing.Num());
    }
#endif
}

// Best guess: the name's "reset" is the revive's health and the inventories' (ResetDeployableBaseHordePlayerInventories runs
// after it); the respawn is the game mode's own.
void UFortDeployableBaseLibrary::ForceDeployableBaseHordePlayersToResetAndRespawn(UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AGameModeBase* const GameMode = World ? reinterpret_cast<AGameModeBase*>(World->GetAuthGameMode()) : nullptr;
    for (AFortPlayerController* PlayerController : PlayerControllersOf(WorldContextObject))
    {
        AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(PlayerController->MyFortPawn)));
        if (Pawn && !Pawn->IsPendingKill() && !Pawn->IsDead())
        {
            if (Pawn->bIsDBNO)
            {
                Pawn->ManualReviveFromDBNO();
                UE_LOG(LogDeployableBase, Log, TEXT("Horde: the tier is over, %s is %s"), *PlayerController->GetName(), Pawn->bIsDBNO ? L"still down" : L"up again");
            }
        }
        else if (GameMode)
        {
            GameMode->RestartPlayer(reinterpret_cast<AController*>(PlayerController));
            UE_LOG(LogDeployableBase, Log, TEXT("Horde: the tier is over, %s comes back as %s"), *PlayerController->GetName(), *GetNameSafe(static_cast<AFortPawn*>(PlayerController->MyFortPawn)));
        }
    }
#endif
}

// Best guess: each post's own ClearCurrentDefender (Trap_Floor_Defender_Master_C), what a player's taking the defender back runs.
void UFortDeployableBaseLibrary::ForceClearAllDefenders(UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    int32_t Cleared = 0;
    for (TObjectIterator<ABuildingTrapDefender> It; World && It; ++It)
    {
        if (It->GetWorld() != World || It->IsPendingKill() || !static_cast<AFortAIPawn*>(It->DefenderPawn))
        {
            continue;
        }
        Reflection::FParams Params(It->FindFunction(FName(L"ClearCurrentDefender", FNAME_Find)));
        Params.Set(L"bForceKillDefender", false);
        Cleared += Params.Call(*It) ? 1 : 0;
    }
    UE_LOG(LogDeployableBase, Log, TEXT("Horde: the tier is over, %d defender(s) leave"), Cleared);
#endif
}

// How the match could be joined before the tier that closed it, and whose match that was.
static TOptional<FJoinabilitySettings> JoinabilityBeforeTier;
static TWeakObjectPtr<AFortGameModeZone> JoinabilityBeforeTierGameMode;

void UFortDeployableBaseLibrary::SetDeployableBaseMatchJoinability(UObject* WorldContextObject, bool bMatchJoinable)
{
#if WITH_SERVER_CODE
    // Best guess: the body is gone from every build. What it can have called is the zone's own SetJoinability, which 15.10
    // keeps whole (0x26E0840: the session's advertising, its GATHERABLE setting and the game state's flag, then the session
    // update) and which no code of the client build calls.
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    AFortGameModeZone* const GameMode = World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (!GameMode)
    {
        return;
    }
    // SetJoinability writes one value to the session's advertising, invites, join via presence and friends only flags, so
    // true alone would open a match its players keep private. The flags from before the tier go back after it.
    const FName SessionName(L"GameSession");
    AFortGameSession* const GameSession = AFortGameSession::MaxPlayersOffset() > 0 ? static_cast<AFortGameSession*>(GameMode->FortGameSession) : nullptr;
    const bool bHasJoinability = GameSession && Finder::ResolveSessionJoinabilityLive(AFortGameSession::MaxPlayersOffset());
    if (JoinabilityBeforeTierGameMode.Get() != GameMode)
    {
        JoinabilityBeforeTierGameMode = GameMode;
        JoinabilityBeforeTier.Reset();
    }
    if (!bMatchJoinable)
    {
        FJoinabilitySettings Joinability;
        if (!JoinabilityBeforeTier.IsSet() && bHasJoinability && GameSession->GetSessionJoinability(SessionName, Joinability))
        {
            JoinabilityBeforeTier = Joinability;
        }
        GameMode->SetJoinability(false);
        UE_LOG(LogDeployableBase, Log, TEXT("Horde: the match is closed to new players"));
        return;
    }
    const bool bWasPrivate = JoinabilityBeforeTier.IsSet() && !JoinabilityBeforeTier.GetValue().bPublicSearchable;
    if (!bWasPrivate)
    {
        GameMode->SetJoinability(true);
    }
    if (JoinabilityBeforeTier.IsSet())
    {
        const FJoinabilitySettings& Before = JoinabilityBeforeTier.GetValue();
        GameSession->UpdateSessionJoinability(SessionName, Before.bPublicSearchable, Before.bAllowInvites, Before.bJoinViaPresence, Before.bJoinViaPresenceFriendsOnly);
        JoinabilityBeforeTier.Reset();
    }
    UE_LOG(LogDeployableBase, Log, TEXT("Horde: the match is %s"), bWasPrivate ? TEXT("private again") : TEXT("open to new players"));
#endif
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execSetDeployableBaseMatchJoinability)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_UBOOL(Z_Param_bMatchJoinable);
    P_FINISH;
    P_NATIVE_BEGIN;
    SetDeployableBaseMatchJoinability(Z_Param_WorldContextObject, Z_Param_bMatchJoinable);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execForceDeployableBaseHordePlayersToResetAndRespawn)
{
    FExecParms Parms(TheStack, StaticFunction_ForceDeployableBaseHordePlayersToResetAndRespawn());
    UObject** WorldContextObject = Parms.Find<UObject*>(L"WorldContextObject");
    P_NATIVE_BEGIN;
    if (WorldContextObject)
    {
        ForceDeployableBaseHordePlayersToResetAndRespawn(*WorldContextObject);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execForceClearAllDefenders)
{
    FExecParms Parms(TheStack, StaticFunction_ForceClearAllDefenders());
    UObject** WorldContextObject = Parms.Find<UObject*>(L"WorldContextObject");
    P_NATIVE_BEGIN;
    if (WorldContextObject)
    {
        ForceClearAllDefenders(*WorldContextObject);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execSetupDeployableBaseCombatZoneInventoriesOnPlayers)
{
    FExecParms Parms(TheStack, StaticFunction_SetupDeployableBaseCombatZoneInventoriesOnPlayers());
    UObject** WorldContextObject = Parms.Find<UObject*>(L"WorldContextObject");
    TArray<FName>* TierGroups = Parms.Find<TArray<FName>>(L"TierGroups");
    TArray<AFortPlayerController*>* PlayerControllers = Parms.Find<TArray<AFortPlayerController*>>(L"PlayerControllers");
    P_NATIVE_BEGIN;
    if (WorldContextObject && TierGroups && PlayerControllers)
    {
        SetupDeployableBaseCombatZoneInventoriesOnPlayers(*WorldContextObject, *TierGroups, *PlayerControllers);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execGrantPlayersCompletedWaveRewards)
{
    FExecParms Parms(TheStack, StaticFunction_GrantPlayersCompletedWaveRewards());
    UObject** WorldContextObject = Parms.Find<UObject*>(L"WorldContextObject");
    int32_t* Tier = Parms.Find<int32_t>(L"Tier");
    int32_t* Wave = Parms.Find<int32_t>(L"Wave");
    int32_t* NumberOfPlayers = Parms.Find<int32_t>(L"NumberOfPlayers");
    TArray<FName>* TierGroups = Parms.Find<TArray<FName>>(L"TierGroups");
    P_NATIVE_BEGIN;
    if (WorldContextObject && Tier && Wave && NumberOfPlayers && TierGroups)
    {
        GrantPlayersCompletedWaveRewards(*WorldContextObject, *Tier, *Wave, *NumberOfPlayers, *TierGroups);
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execResetDeployableBaseHordePlayerInventories)
{
    FExecParms Parms(TheStack, StaticFunction_ResetDeployableBaseHordePlayerInventories());
    UObject** WorldContextObject = Parms.Find<UObject*>(L"WorldContextObject");
    P_NATIVE_BEGIN;
    if (WorldContextObject)
    {
        ResetDeployableBaseHordePlayerInventories(*WorldContextObject);
    }
    P_NATIVE_END;
}

// 15.50's (0x2FD3C80), 16.00's is inlined into its exec (0x4D38C94) and has lost its call.
void UFortDeployableBaseLibrary::ApplyTieredModifierSet(UObject* WorldContextObject, const TStructArray<FTieredModifierSetData>& ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers, TArray<FActiveGameplayModifierHandle>& OutAppliedModifiers)
{
#if WITH_SERVER_CODE
    AFortDeployableBaseManager* const Manager = ModifierSetData.Num() > 0 ? AFortDeployableBaseManager::GetCurrent(WorldContextObject) : nullptr;
    UWorld* const World = Manager ? Manager->GetWorld() : nullptr;
    AFortGameStateZone* const GameStateZone = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameStateZone)
    {
        const ptrdiff_t RandomList = Finder::DeployableBaseManagerModifiersRRVOffset();
        GameStateZone->ApplyWaveBasedModifiers(ModifierSetData, Tier, WaveNum, bDeferTemporaryModifiers, RandomList > 0 ? reinterpret_cast<FFortBuildingRandomList*>(reinterpret_cast<uint8_t*>(Manager) + RandomList) : nullptr, OutAppliedModifiers);
    }
#endif
}

DEFINE_FUNCTION(UFortDeployableBaseLibrary::execApplyTieredModifierSet)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    TStructArray<FTieredModifierSetData> Z_Param_ModifierSetDataTemp{};
    const TStructArray<FTieredModifierSetData>& Z_Param_Out_ModifierSetData = P_STACK.StepCompiledInRef<UArrayProperty, TStructArray<FTieredModifierSetData>>(&Z_Param_ModifierSetDataTemp);
    P_GET_PROPERTY(UIntProperty, Z_Param_Tier);
    P_GET_PROPERTY(UIntProperty, Z_Param_WaveNum);
    P_GET_UBOOL(Z_Param_bDeferTemporaryModifiers);
    TArray<FActiveGameplayModifierHandle> Z_Param_OutAppliedModifiersTemp;
    TArray<FActiveGameplayModifierHandle>& Z_Param_Out_OutAppliedModifiers = P_STACK.StepCompiledInRef<UArrayProperty, TArray<FActiveGameplayModifierHandle>>(&Z_Param_OutAppliedModifiersTemp);
    P_FINISH;
    P_NATIVE_BEGIN;
    ApplyTieredModifierSet(Z_Param_WorldContextObject, Z_Param_Out_ModifierSetData, Z_Param_Tier, Z_Param_WaveNum, Z_Param_bDeferTemporaryModifiers, Z_Param_Out_OutAppliedModifiers);
    P_NATIVE_END;
    Z_Param_ModifierSetDataTemp.Empty();
}

void UFortDeployableBaseLibrary::HookNatives()
{
    // Only 5.0's deployable base library has these, and only where the exec's native call is a stub (stripped).
    if (!StaticClass() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }

    struct FStrippedNative
    {
        UFunction* Function;
        FNativeFuncPtr Native;
        const wchar_t* Name;
    };
    const FStrippedNative StrippedNatives[] = {
        { FindStaticFunction_SetupDeployableBaseCombatZoneInventoriesOnPlayers(), &execSetupDeployableBaseCombatZoneInventoriesOnPlayers, L"UFortDeployableBaseLibrary::SetupDeployableBaseCombatZoneInventoriesOnPlayers" },
        { FindStaticFunction_GrantPlayersCompletedWaveRewards(), &execGrantPlayersCompletedWaveRewards, L"UFortDeployableBaseLibrary::GrantPlayersCompletedWaveRewards" },
        { FindStaticFunction_ResetDeployableBaseHordePlayerInventories(), &execResetDeployableBaseHordePlayerInventories, L"UFortDeployableBaseLibrary::ResetDeployableBaseHordePlayerInventories" },
        { FindStaticFunction_ForceDeployableBaseHordePlayersToResetAndRespawn(), &execForceDeployableBaseHordePlayersToResetAndRespawn, L"UFortDeployableBaseLibrary::ForceDeployableBaseHordePlayersToResetAndRespawn" },
        { FindStaticFunction_ForceClearAllDefenders(), &execForceClearAllDefenders, L"UFortDeployableBaseLibrary::ForceClearAllDefenders" },
        { FindStaticFunction_SetDeployableBaseMatchJoinability(), &execSetDeployableBaseMatchJoinability, L"UFortDeployableBaseLibrary::SetDeployableBaseMatchJoinability" },
    };
    for (const FStrippedNative& Entry : StrippedNatives)
    {
        UFunction* const Function = Entry.Function;
        uint8_t* Call = Function ? Finder::ImplementationCall(Function) : nullptr;
        if (!Finder::ExecHasNoBody(Function) && (!Call || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5))))
        {
            if (Function)
            {
                UE_LOG(LogDeployableBase, Log, TEXT("Hook %s: the build's own (not stripped)"), Entry.Name);
            }
            continue;
        }
        Function->SetNativeFunc(Entry.Native);
        UE_LOG(LogDeployableBase, Log, TEXT("Hook %s: native (stripped)"), Entry.Name);
    }
}
