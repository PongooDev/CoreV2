#include "pch.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/AthenaFillFloor.h"
#include "AbilitySystemComponent.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "AI/Navigation/NavCollision.h"
#include "Athena/AI/AthenaAISystem.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/CoreGalileoMeshRoot.h"
#include "Athena/CorePapayaMeshRoot.h"
#include "Athena/CoreSnowMeshRoot.h"
#include "Athena/FortAthenaAircraft.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaPlaylistBase.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortAthenaVehicleSpawner.h"
#include "Athena/FortControllerComponent_MapDiscoverability.h"
#include "Athena/FortPlaylistAthena.h"
#if WITH_SERVER_CODE
#include "FortDagwoodVehicle.h"
#include "FortGameStateComponent_Crafting.h"
#endif
#include "FortGameFeaturePluginManager.h"
#include "FortGlobals.h"
#include "FortKismetLibrary.h"
#include "FortRuntimeOptions.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator_StormVehicleHelper.h"
#include "Athena/Mutators/FortAthenaMutator_Ashton.h"
#include "Athena/Mutators/FortAthenaMutator_Barrier.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "Athena/Mutators/FortAthenaMutator_Crucible.h"
#include "Athena/Mutators/FortAthenaMutator_DadBro.h"
#include "Athena/Mutators/FortAthenaMutator_Encounter.h"
#include "Athena/Mutators/FortAthenaMutator_Fill.h"
#include "Athena/Mutators/FortAthenaMutator_GG.h"
#include "Athena/Mutators/FortAthenaMutator_Gibson.h"
#include "Athena/Mutators/FortAthenaMutator_Heist.h"
#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyData.h"
#include "Athena/FortAthenaSpawningPolicyManager.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Athena/Mutators/FortAthenaMutator_WarmupMovie.h"
#include "Athena/Tutorial/FortAthenaTutorialBase.h"
#include "Athena/Mutators/FortMutatorListComponent.h"
#include "Building/BGAConsumableSpawner.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingGameplayActorSpawnMachine.h"
#include "Building/BuildingPropMusicPlayer.h"
#include "Building/BuildingRift.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Minigame/FortMinigame.h"
#include "Minigame/FortMinigameState.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Misc/Char.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "Athena/FortGameSessionDedicatedAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Creative/FortCreativePortalManager.h"
#include "Creative/FortVolume.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Payback.h"
#include "Athena/Mutators/FortAthenaMutator_PlayerMarker.h"
#include "Athena/Mutators/FortAthenaMutator_RoundHelper.h"
#include "Athena/Mutators/FortAthenaMutator_SkinChangeOnWin.h"
#include "BackendRequest.h"
#include "Packed.h"
#include "Building/BuildingSMActor.h"
#include "Configuration.h"
#include "CoreGlobals.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "Engine/EngineTypes.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/ReplicationDriver.h"
#include "Engine/World.h"
#if WITH_SERVER_CODE
#include "ArsenicCorePlayerComponent.h"
#endif
#include "GameFramework/Controller.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameThread.h"
#include "HAL/PlatformProcess.h"
#include "HAL/IConsoleManager.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Transform.h"
#include "Misc/Guid.h"
#include "Finder.h"
#include "FortReplicationGraph.h"
#include "FortTeamInfo.h"
#include "FortZoneTheme.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetTextLibrary.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Quests/FortQuestManager.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "Online/FortGameSession.h"
#include "Online/FortPartyBeaconHost.h"
#include "Player/FortCheatManager.h"
#include "ReflectionParams.h"
#include "ReplicationGraph.h"
#include "RemoteControlledPawn/FortRemoteControlledPawnAthena.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Class.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Bodyguard.h"
#include "FortAthenaMutator_CobaltHighTower.h"
#include "FortAthenaMutator_Daybreak.h"
#include "Athena/Mutators/FortAthenaMutator_AdHocSquads.h"
#endif

#if WITH_SERVER_CODE
#include "FortPlayerConversationComponent.h"
#endif

// Core's helpers declared ahead of the members and file statics that call them.
static void StartTimeElapsedStatEvents(AFortGameModeAthena* GameMode);
static void ReportGamePhaseStep(AFortGameModeAthena* GameMode, const wchar_t* Event);

DEFINE_LOG_CATEGORY_STATIC(LogFortGameModeAthena, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortGameModeAthena)

// 5.41 (CL-4363240): the first build whose own IsRespawningAllowed Core asks without a reflected bAllowRespawning.
// Older 5.x game modes weren't read, so those builds keep the playlist rule (AFortGameModeAthena::IsRespawningAllowed).
static constexpr uint32_t FirstOwnRespawnRuleChangelist = 4363240;

FString AFortGameModeAthena::DefaultMatchURL()
{
    // BP_ZT_Athena: the zone theme of Battle Royale's map (ZoneToUse /Game/Athena/Maps/Athena_Terrain, ZoneGameMode
    // Athena_GameMode_C, PlaylistId 2 solo; Core-Docs Athena-Boot-1.7.2.md §1 D5). The match's own playlist comes with
    // its matchmaking assignment. Chapter 2 (11.00 CL-9603448) drops BP_ZT_Athena for BP_ZT_Apollo (ZoneToUse
    // /Game/Athena/Apollo/Maps/Apollo_Terrain, the same game mode, PlaylistId 2).
    // The engine asks for its default map many times while it starts.
    static FString Cached;
    if (Cached.Len() > 0)
    {
        return Cached;
    }

    const wchar_t* ThemeClassPath = L"/Game/World/ZoneThemes/PvP/BP_ZT_Athena.BP_ZT_Athena_C";
    UClass* ThemeClass = LoadObject<UClass>(nullptr, ThemeClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!ThemeClass)
    {
        ThemeClassPath = L"/Game/World/ZoneThemes/PvP/BP_ZT_Apollo.BP_ZT_Apollo_C";
        ThemeClass = LoadObject<UClass>(nullptr, ThemeClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    }
    UFortZoneTheme* Theme = ThemeClass ? Cast<UFortZoneTheme>(ThemeClass->GetDefaultObject()) : nullptr;
    const TAssetPtr<UWorld>* Zone = Theme ? &static_cast<TAssetPtr<UWorld>&>(Theme->ZoneToUse) : nullptr;
    FString Map = Zone ? Zone->ToStringReference().GetLongPackageName() : FString();
    // 15.30 (CL-15341163) has no Battle Royale zone theme any more: the map UFortGlobals' config names
    // (DefaultGame.ini [/Script/FortniteGame.FortGlobals] BRMapFullName).
    const UFortGlobals* const Globals = Map.Len() == 0 && UFortGlobals::StaticClass() ? static_cast<const UFortGlobals*>(UFortGlobals::StaticClass()->GetDefaultObject()) : nullptr;
    if (Globals)
    {
        Map = Globals->BRMapFullName;
    }
    if (Map.Len() == 0)
    {
        UE_LOG(LogFortGameModeAthena, Error, TEXT("Battle Royale: no map from %s, the server starts on its default map"), ThemeClassPath);
        return FString();
    }

    // The themes' PlaylistId, both of them.
    constexpr int32_t SoloPlaylistId = 2;
    const FString URL = FString::Printf(L"%s?playlistId=%d", *Map, Zone ? static_cast<int32_t>(Theme->PlaylistId) : SoloPlaylistId);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the server starts on %s"), *URL);
    Cached = URL;
    return Cached;
}

AFortGameModeAthena* AFortGameModeAthena::GetCurrent(const UObject* WorldContextObject)
{
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    return World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
}

// 21.40's name; no build on hand keeps the body. The answer is the player's own, in their MatchAbandonState: Continue
// Match locks them in (TeamLocked), Leave Match leaves them CanAbandon. OnMatchAbandonTimeout (9.41 0x114D790) ORs
// the state of every player of a reservation, so per-player answers are what it reads: the team stays only if each of
// its players chose to continue, and is kicked as having "chosen to abandon" otherwise (no answer is a leave, the
// dialog's own countdown, Text_LeaveMatchTime).
void AFortGameModeAthena::RespondToAbandonMatch(AFortPlayerControllerAthena* PlayerController, bool bAbandon)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* PlayerState = PlayerController && AFortPlayerStateAthena::HasMatchAbandonState()
        ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    const FString Name = PlayerState->GetPlayerName();
    const EMatchAbandonState State = PlayerState->MatchAbandonState;
    if (State != EMatchAbandonState::GetCanAbandon())
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Match abandon: %s answered %s while their team can't abandon (%s)"), *Name, bAbandon ? L"leave" : L"continue", *State.ToString());
        return;
    }
    if (bAbandon)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Match abandon: %s chose to leave the match; their team is kicked when the timeout runs"), *Name);
        return;
    }
    PlayerState->MatchAbandonState = EMatchAbandonState::GetTeamLocked();
    PlayerState->ForceNetUpdate();
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Match abandon: %s chose to continue the match (TeamLocked)"), *Name);
#endif
}

TSubclassOf<AGameSession> AFortGameModeAthena::GetGameSessionClass() const
{
    // Core-Backend #301: with 5.0's base AFortGameSessionDedicated the session was created but never registered with the
    // matchmaking service, so no ticket reached a server.
    if (IsRunningDedicatedServer())
    {
        if (UClass* SessionClass = AFortGameSessionDedicatedAthena::StaticClass())
        {
            return SessionClass;
        }
    }

    return AFortGameModeZone::GetGameSessionClass();
}

static AFortAthenaMapInfo* FindMapInfo(UWorld* World)
{
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState && static_cast<AFortAthenaMapInfo*>(GameState->MapInfo))
    {
        return GameState->MapInfo;
    }
    // Core runs before AFortGameModeAthena's own FinishWorldInitialization, which sets MapInfo: take the placed one.
    for (TObjectIterator<AFortAthenaMapInfo> It; It; ++It)
    {
        AFortAthenaMapInfo* MapInfo = *It;
        if (MapInfo->GetWorld() == World && !MapInfo->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
        {
            return MapInfo;
        }
    }
    return nullptr;
}

// The world's placed containers. One walk of every object there is, for all the spawn percents (about 45 ms on 13.00).
static TArray<ABuildingContainer*> GetPlacedContainers(UWorld* World)
{
    TArray<ABuildingContainer*> Containers;
    for (TObjectIterator<ABuildingContainer> It; It; ++It)
    {
        ABuildingContainer* Container = *It;
        if (Container->GetWorld() == World && !Container->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
        {
            Containers.Add(Container);
        }
    }
    return Containers;
}

// False while a streamed level isn't in the world yet: its containers can still be at the world's origin
// (WaitForLevelShown, Building/BuildingContainer.cpp), outside any Hot Spot, and initialize again as it is shown.
static bool IsInShownLevel(const ABuildingContainer* Container)
{
    ULevel* const Level = ULevel::HasIsVisible() ? Container->GetLevel() : nullptr;
    UWorld* const World = Level ? Container->GetWorld() : nullptr;
    return !World || Level == World->PersistentLevel || Level->bIsVisible;
}

// Destroys the containers from FirstIndex on, as ones the match doesn't spawn. Returns how many.
static int32_t CullContainers(const TArray<ABuildingContainer*>& Containers, int32_t FirstIndex)
{
    // ABuildingActor's K2_DestroyActor override kills the building (bDestroyed, hidden; it replicates) rather than
    // destroying the actor. It has no loot tier from then on, as a container that rolled no loot.
    // From 10.10 a container's OnDeathServer opens it as it dies (Finder::ContainerOpensOnDestruction), unless the
    // death is a cull: K2_DestroyActor's Gameplay.Effect.InstantDeath counts as one on 10.10, only
    // Gameplay.Effect.InstantDeath.Culled on 10.40. These die culled, with no tier left to open.
    const bool bCull = Finder::ContainerOpensOnDestruction();
    if (bCull && Natives::ABuildingActor_DieIndex < 0)
    {
        Finder::ResolveBuildingRestorationLive(ABuildingSMActor::EditingPlayerOffset());
    }
    int32_t Destroyed = 0;
    for (int32_t Index = FirstIndex; Index < Containers.Num(); ++Index)
    {
        ABuildingContainer* Container = Containers[Index];
        const FName LootTierKey = static_cast<FName>(Container->ContainerLootTierKey);
        if (bCull)
        {
            Container->ContainerLootTierKey = FName();
        }
        if (bCull && Natives::ABuildingActor_DieIndex >= 0)
        {
            Container->Die(FGameplayTag{ FName(L"Gameplay.Effect.InstantDeath.Culled") }, nullptr, Container);
        }
        else
        {
            Container->K2_DestroyActor();
        }
        Container->ContainerLootTierKey = Container->bDestroyed ? FName() : LootTierKey;
        Destroyed += Container->bDestroyed ? 1 : 0;
    }
    return Destroyed;
}

// The placed containers of ContainerClass that still stand, without the children that are of an Excluded class: a child
// of ContainerClass, not a parent (15.00's spawn infos have Tiered_Safe_Athena and its parent Tiered_Chest_Athena).
static TArray<ABuildingContainer*> GetStandingContainers(const TArray<ABuildingContainer*>& PlacedContainers, UClass* ContainerClass, const TArray<UClass*>& Excluded)
{
    TArray<ABuildingContainer*> Containers;
    for (ABuildingContainer* const Container : PlacedContainers)
    {
        // An earlier spawn percent may have taken it.
        if (!Container->IsPendingKill() && Container->IsA(ContainerClass) && !Container->bDestroyed
            && !Excluded.ContainsByPredicate([Container, ContainerClass](UClass* Other) { return Other && Other != ContainerClass && Other->IsChildOf(ContainerClass) && Container->IsA(Other); }))
        {
            Containers.Add(Container);
        }
    }
    return Containers;
}

// Keeps a share of the world's placed ContainerClass between the two spawn percents, picked at random once a match,
// and destroys the rest, picked at random. A treasure chest's are percents: the map info's TreasureChest floats
// (Default__DefaultMapInfo_C, Value 1 on 2.4.2 to 7.00) read AthenaGameData's Default.TreasureChest rows, percents in
// every playlist's game data of the builds read for CoreV2 #216 (2.4.2, 2.5, 3.0 to 3.5, 6.21 to 7.00): 50 and 70,
// Blitz 80 and 90, Sky Supply 1 and 1 on 3.0 to 3.3 and 0 and 0 on 3.5. An ammo box's rows are fractions (0.65 and
// 0.8) read through the map info's own scale (65 and 80 on 6.30), so its value is read by its size: over 1 a percent.
// Read that way, Sky Supply's 1% of the chests was every chest.
// Excluded: the classes of the other spawn infos (TreasureChestSpawnInfos), whose own percents roll their containers even
// where they are children of ContainerClass.
static void ApplySpawnPercent(const TArray<ABuildingContainer*>& PlacedContainers, UClass* ContainerClass, const FScalableFloat& MinSpawnPercent, const FScalableFloat& MaxSpawnPercent, bool bPercent, const wchar_t* What,
    const TArray<UClass*>& Excluded = TArray<UClass*>())
{
    if (!ContainerClass)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the map info has no %s class, every placed one spawns"), What);
        return;
    }
    const auto ToFraction = [bPercent](float Value) { return FMath::Clamp(bPercent || Value > 1.0f ? Value / 100.0f : Value, 0.0f, 1.0f); };
    const float MinFraction = ToFraction(MinSpawnPercent.GetValueAtLevel(0.0f));
    const float MaxFraction = ToFraction(MaxSpawnPercent.GetValueAtLevel(0.0f));
    const float SpawnFraction = MinFraction + (FMath::Max(MaxFraction, MinFraction) - MinFraction) * FMath::FRand();

    TArray<ABuildingContainer*> Containers = GetStandingContainers(PlacedContainers, ContainerClass, Excluded);
    const int32_t Placed = Containers.Num();
    const int32_t Kept = FMath::RoundToInt(static_cast<float>(Placed) * SpawnFraction);
    for (int32_t Index = Placed - 1; Index > 0; --Index)
    {
        Swap(Containers[Index], Containers[FMath::Rand() % (Index + 1)]);
    }
    const int32_t Destroyed = CullContainers(Containers, Kept);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d of %d %s spawn (%.0f%%, spawn percents %.0f-%.0f%%), %d destroyed"), Placed - Destroyed, Placed, What, SpawnFraction * 100.0f, MinFraction * 100.0f, MaxFraction * 100.0f, Destroyed);
}

// The entry of Details for VehicleClass: its own, else the first of a parent class, else null.
static const FVehicleClassDetails* FindVehicleClassDetails(const TStructArray<FVehicleClassDetails>& Details, UClass* VehicleClass)
{
    const FVehicleClassDetails* Found = nullptr;
    for (int32_t Index = 0; VehicleClass && Index < Details.Num(); ++Index)
    {
        UClass* DetailClass = Details[Index].GetVehicleClass();
        if (DetailClass == VehicleClass)
        {
            return &Details[Index];
        }
        if (!Found && DetailClass && VehicleClass->IsChildOf(DetailClass))
        {
            Found = &Details[Index];
        }
    }
    return Found;
}

// 5.0 to 7.10: the vehicles the map info's VehicleClassDetails doesn't keep in this match. These builds have the list and
// its percents, and no code that reads it (5.41 +0x3D8, 6.00 +0x3B8: no function walks it; the same search finds 7.40's
// ShouldSpawnVehicle, 0xD582E0), so the roll went with the server code and every placed vehicle stayed. Best guess at
// Epic's: 7.20's ShouldSpawnVehiclePostPlaylistLoad, the oldest body a client has (0xD19C10), at the moment Core gives
// that one. Two differences, as 5.x and 6.x paks weren't at hand: the world's vehicles are taken rather than the
// spawner Blueprint's, and a vehicle that isn't listed stays (7.20: goes). An entry without a row keeps its vehicles too:
// one never filled in (Value 0), and one whose row is missing (Value alone, 1: up to 1 is read as a fraction, as for the
// ammo boxes). A row that reads 0 takes them all, as in 7.20: 14.00's paks still have the game data of modes from then,
// Team Rumble's with no shopping cart (golf cart and Quadcrasher 10), Slide's and the tournaments' with no land vehicle.
// The log line gives each class's percents.
static void RollListedVehicles(AFortGameModeAthena* GameMode)
{
    UWorld* World = GameMode->GetWorld();
    UClass* VehicleBaseClass = AFortAthenaVehicle::StaticClass();
    AFortAthenaMapInfo* MapInfo = World && VehicleBaseClass ? FindMapInfo(World) : nullptr;
    if (!MapInfo || MapInfo->VehicleClassDetails.Num() == 0)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the map info lists no vehicles, every placed one stays"));
        return;
    }
    TArray<AActor*> Vehicles;
    for (TObjectIterator<AActor> It; It; ++It)
    {
        AActor* Vehicle = *It;
        if (Vehicle->GetWorld() == World && !Vehicle->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) && Vehicle->IsA(VehicleBaseClass) && !Vehicle->IsPendingKill())
        {
            Vehicles.Add(Vehicle);
        }
    }
    // Per vehicle class: how many were placed, and how many of them stay.
    TMap<FName, TPair<int32_t, int32_t>> Classes;
    // Per listed vehicle class: its minimum and maximum as the build's data gives them.
    TMap<FName, TPair<float, float>> Percents;
    int32_t Destroyed = 0;
    for (AActor* Vehicle : Vehicles)
    {
        TPair<int32_t, int32_t>& Counts = Classes.FindOrAdd(Vehicle->GetClass()->GetFName());
        ++Counts.Key;
        if (const FVehicleClassDetails* Details = FindVehicleClassDetails(MapInfo->VehicleClassDetails, Vehicle->GetClass()))
        {
            const FScalableFloat& Min = Details->VehicleMinSpawnPercent;
            const FScalableFloat& Max = Details->VehicleMaxSpawnPercent;
            const float MinValue = Min.GetValueAtLevel(0.0f);
            const float MaxValue = Max.GetValueAtLevel(0.0f);
            Percents.FindOrAdd(Vehicle->GetClass()->GetFName()) = TPair<float, float>(MinValue, MaxValue);
            const float Scale = MaxValue > 1.0f ? 0.01f : 1.0f;
            const float MinPercent = FMath::Clamp(MinValue * Scale, 0.0f, 1.0f);
            const float MaxPercent = FMath::Clamp(MaxValue * Scale, 0.0f, 1.0f);
            const float SpawnPercent = FMath::FRand() * (MaxPercent - MinPercent) + MinPercent;
            // Only a row can make 0 of a Value that isn't.
            const bool bHasPercent = MaxValue > 0.0f || static_cast<float>(Max.Value) != 0.0f;
            if (bHasPercent && SpawnPercent < FMath::FRand() && Vehicle->Destroy())
            {
                ++Destroyed;
                continue;
            }
        }
        ++Counts.Value;
    }
    FString ClassesText;
    for (const TPair<FName, TPair<int32_t, int32_t>>& Pair : Classes)
    {
        ClassesText += FString::Printf(L"%s%s %d of %d", ClassesText.IsEmpty() ? L"" : L", ", *Pair.Key.ToString(), Pair.Value.Value, Pair.Value.Key);
        const TPair<float, float>* ClassPercents = Percents.Find(Pair.Key);
        ClassesText += ClassPercents ? FString::Printf(L" (percents %g to %g)", ClassPercents->Key, ClassPercents->Value) : FString(L" (not listed)");
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d of %d placed vehicles spawn (the map info's %d vehicle spawn percents), %d destroyed%s%s"), Vehicles.Num() - Destroyed, Vehicles.Num(),
        MapInfo->VehicleClassDetails.Num(), Destroyed, ClassesText.IsEmpty() ? L"" : L": ", *ClassesText);
}

// The map's placed vehicles this match doesn't keep (#498). 7.20's placed vehicle spawners (Athena_VehicleSpawner_C,
// Athena_JackalSpawner_C among them: 30 of the map's levels place Driftboard spawners, a month before 7.40 brought
// the Driftboard) spawn their VehicleClass once the game mode's map info is initialized, with no check of their own;
// the check is the game mode's ShouldSpawnVehiclePostPlaylistLoad, intact but with no caller left in the client build
// (no Blueprint or native calls it). Each spawner's vehicle stays when it says so for the spawner's VehicleClass (the
// class the map info lists, whatever GetVehicleClassOverride gave it), else goes. 7.20's DefaultMapInfo lists the
// shopping cart and golf cart (20%), the Quadcrasher (100%), the Stormwing (80%) and, as the native
// FortAthenaJackalVehicle that no spawner spawns, the Driftboard (0%): no Driftboard stays. Not in Creative, whose
// islands' vehicles are the players' own.
// From 7.30 the spawners roll the playlist's percents themselves (ShouldSpawnVehicle, RollGatedPlacedVehicles). 5.0 to
// 7.10 have the map info's list but neither function (RollListedVehicles), and 1.1 to 4.5 have no list to roll.
static void ApplyVehicleSpawnPercents(AFortGameModeAthena* GameMode)
{
    if (AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        return;
    }
    if (!AFortGameModeAthena::HasShouldSpawnVehiclePostPlaylistLoad())
    {
        if (!AFortGameModeAthena::HasShouldSpawnVehicle() && !AFortAthenaVehicleSpawner::HasNativeSpawnVehicle() && AFortAthenaMapInfo::HasVehicleClassDetails())
        {
            RollListedVehicles(GameMode);
        }
        return;
    }
    UClass* SpawnerClass = FindObject<UClass>(nullptr, L"/Game/Athena/DrivableVehicles/Athena_VehicleSpawner.Athena_VehicleSpawner_C");
    const UProperty* VehicleClassProperty = SpawnerClass ? SpawnerClass->FindPropertyByName(FName(L"VehicleClass", FNAME_Find)) : nullptr;
    const UProperty* SpawnedVehicleProperty = SpawnerClass ? SpawnerClass->FindPropertyByName(FName(L"SpawnedVehicle", FNAME_Find)) : nullptr;
    if (!VehicleClassProperty || !SpawnedVehicleProperty || VehicleClassProperty->GetSize() != sizeof(UClass*) || SpawnedVehicleProperty->GetSize() != sizeof(AActor*))
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: no placed vehicle spawners, every vehicle stays"));
        return;
    }
    UWorld* World = GameMode->GetWorld();
    int32_t Placed = 0;
    int32_t Destroyed = 0;
    for (TObjectIterator<AActor> It; It; ++It)
    {
        AActor* Spawner = *It;
        if (Spawner->GetWorld() != World || Spawner->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || !Spawner->IsA(SpawnerClass))
        {
            continue;
        }
        uint8_t* const SpawnerData = reinterpret_cast<uint8_t*>(Spawner);
        UClass* VehicleClass = *reinterpret_cast<UClass**>(SpawnerData + VehicleClassProperty->GetOffset_ForInternal());
        AActor*& Vehicle = *reinterpret_cast<AActor**>(SpawnerData + SpawnedVehicleProperty->GetOffset_ForInternal());
        if (!Vehicle || Vehicle->IsPendingKill())
        {
            continue;
        }
        ++Placed;
        if (!GameMode->ShouldSpawnVehiclePostPlaylistLoad(VehicleClass) && Vehicle->Destroy())
        {
            Vehicle = nullptr;
            ++Destroyed;
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d of %d placed vehicles spawn (ShouldSpawnVehiclePostPlaylistLoad), %d destroyed"), Placed - Destroyed, Placed, Destroyed);
}

// Whether a kind of container whose spawn percents are both 0 keeps every placed one: the playlist didn't make them 0
// (AFortAthenaMapInfo::IsZeroedByPlaylist). Says so in the log.
static bool KeepsAllAtZero(const FScalableFloat& MinSpawnPercent, const FScalableFloat& MaxSpawnPercent, const FString& What)
{
    if (MinSpawnPercent.GetValueAtLevel(0.0f) > 0.0f || MaxSpawnPercent.GetValueAtLevel(0.0f) > 0.0f)
    {
        return false;
    }
    const bool bKeepsAll = !AFortAthenaMapInfo::IsZeroedByPlaylist(MaxSpawnPercent);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s placed %s spawns (spawn percents 0, base %g, -1 when it has no row)"), bKeepsAll ? L"every" : L"no", *What,
        AFortAthenaMapInfo::GetBaseSpawnValue(MaxSpawnPercent));
    return bKeepsAll;
}

// The chests of a kind kept at 0 (KeepsAllAtZero) whose loot group has rows that all weigh 0 in the match's tables: Epic's
// data gives them neither a spawn percent nor loot, and they would open onto nothing. On 13.40 and 14.00 the faction
// chests in Solid Gold, Close Encounters, Sneaky, 50v50SAU and Antares, and the Blue and Red ones in Knockout (Cobalt, Mira).
static void CullChestsWithoutLoot(const TArray<ABuildingContainer*>& PlacedContainers, UClass* ContainerClass, const TArray<UClass*>& Excluded, const FString& What)
{
    if (!ContainerClass)
    {
        return;
    }
    const TArray<ABuildingContainer*> Containers = GetStandingContainers(PlacedContainers, ContainerClass, Excluded);
    TArray<ABuildingContainer*> Empty;
    for (ABuildingContainer* const Container : Containers)
    {
        if (Container->IsLootTierGroupZeroed())
        {
            Empty.Add(Container);
        }
    }
    if (Empty.Num() > 0)
    {
        const int32_t Destroyed = CullContainers(Empty, 0);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d of %d %s have no loot in this mode (every row of their loot group weighs 0), %d destroyed"), Empty.Num(), Containers.Num(), *What, Destroyed);
    }
}

// Core's name. Athena.EnableDestroySubmergedContainers (13.00 on, set, no code reads it): "Enables the desruction of all
// containers that are submerged in water (happens before culling, and is recorded seperately for logging)." Best guess at the
// test: the build's own IsActorSubmergedInOcean (13.00 on; 15.20 0x2756E60 asks the ocean's water body at the actor), which no
// code of the build calls. Only the map's own containers: the match spawns its buried chests itself, some on the shore.
static void DestroySubmergedContainers(const TArray<ABuildingContainer*>& PlacedContainers)
{
    IConsoleVariable* const EnableDestroySubmergedContainers = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"Athena.EnableDestroySubmergedContainers") : nullptr;
    if (!EnableDestroySubmergedContainers || EnableDestroySubmergedContainers->GetInt() == 0 || !UFortKismetLibrary::HasIsActorSubmergedInOcean())
    {
        return;
    }
    TArray<ABuildingContainer*> Submerged;
    for (ABuildingContainer* const Container : PlacedContainers)
    {
        if (Container->HasAnyFlags(RF_WasLoaded) && !Container->IsPendingKill() && !Container->bDestroyed && UFortKismetLibrary::IsActorSubmergedInOcean(reinterpret_cast<AActor*>(Container)))
        {
            const FVector Location = reinterpret_cast<AActor*>(Container)->GetTransform().GetLocation();
            UE_LOG(LogFortGameModeAthena, Verbose, TEXT("Battle Royale: %s is submerged at %.0f %.0f %.0f"), *Container->GetName(), Location.X, Location.Y, Location.Z);
            Submerged.Add(Container);
        }
    }
    if (Submerged.Num() == 0)
    {
        return;
    }
    const int32_t Destroyed = CullContainers(Submerged, 0);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d of %d containers are submerged, %d destroyed"), Submerged.Num(), PlacedContainers.Num(), Destroyed);
}

// The spawn percents of the match's playlist, for PlacedContainers.
static void ApplySpawnPercents(AFortGameModeAthena* GameMode, TArray<ABuildingContainer*> PlacedContainers)
{
    UWorld* World = GameMode->GetWorld();
    AFortAthenaMapInfo* MapInfo = AFortAthenaMapInfo::StaticClass() ? FindMapInfo(World) : nullptr;
    if (!MapInfo)
    {
        return;
    }
    DestroySubmergedContainers(PlacedContainers);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the chests' and ammo boxes' spawn percents are playlist %d's"), static_cast<int32_t>(GameMode->CurrentPlaylistId));
    // The Hot Spots' containers have percents of their own, which no client code reads, as with the others'. The places are
    // the build's pick: AFortPoiManager::BuildPOIGrid (9.41 0x1207650, 10.40 0x1298380), from OnPlaylistDataLoaded, which
    // the game state calls before it broadcasts OnCurrentPlaylistLoaded (9.41 0x1192754 then 0x119F380, 10.40 0x1218BFA
    // then 0x1225580): known from the tick after that broadcast on. Its GoldenPoiPercents are the chance of none (level 0)
    // and the weights of one, two and three places.
    if (AFortAthenaMapInfo::HasGoldenPoiSpawnPercents() && AFortAthenaMapInfo::HasTreasureChestSpawnPercent() && AFortAthenaMapInfo::HasAmmoBoxSpawnPercent()
        && MapInfo->GoldenPoiTreasureChestMaxSpawnPercent.GetValueAtLevel(0.0f) > 1.0f && MapInfo->GoldenPoiAmmoBoxMaxSpawnPercent.GetValueAtLevel(0.0f) > 0.0f)
    {
        TArray<ABuildingContainer*> GoldenContainers;
        TArray<ABuildingContainer*> OtherContainers;
        for (ABuildingContainer* const Container : PlacedContainers)
        {
            const bool bGolden = UFortKismetLibrary::IsActorWithinGoldenPOI(reinterpret_cast<UObject*>(GameMode), reinterpret_cast<AActor*>(Container));
            (bGolden ? GoldenContainers : OtherContainers).Add(Container);
        }
        if (GoldenContainers.Num() > 0)
        {
            ApplySpawnPercent(GoldenContainers, MapInfo->TreasureChestClass, MapInfo->GoldenPoiTreasureChestMinSpawnPercent, MapInfo->GoldenPoiTreasureChestMaxSpawnPercent, true, L"Hot Spot treasure chests");
            ApplySpawnPercent(GoldenContainers, MapInfo->AmmoBoxClass, MapInfo->GoldenPoiAmmoBoxMinSpawnPercent, MapInfo->GoldenPoiAmmoBoxMaxSpawnPercent, false, L"Hot Spot ammo boxes");
            PlacedContainers = MoveTemp(OtherContainers);
        }
    }
    if (AFortAthenaMapInfo::HasTreasureChestSpawnPercent())
    {
        ApplySpawnPercent(PlacedContainers, MapInfo->TreasureChestClass, MapInfo->TreasureChestMinSpawnPercent, MapInfo->TreasureChestMaxSpawnPercent, true, L"treasure chests");
    }
    if (AFortAthenaMapInfo::HasAmmoBoxSpawnPercent())
    {
        ApplySpawnPercent(PlacedContainers, MapInfo->AmmoBoxClass, MapInfo->AmmoBoxMinSpawnPercent, MapInfo->AmmoBoxMaxSpawnPercent, false, L"ammo boxes");
    }
    // 12.21 and 12.30 (FFortTreasureChestSpawnInfo, FFortAmmoBoxSpawnInfo; the 21.40 PDB still has them) keep a list per
    // kind instead, read the same way: their DefaultMapInfo has Tiered_Chest_Athena at Default.TreasureChest (100%),
    // Tiered_Ammo_Athena at Default.AmmoBox (65-70%), and the two faction chests at Default.FactionTreasure, which is 0.
    // Season 12's faction chests stood in the henchmen's bases on Epic's servers (#1083 is about their loot). On 13.30
    // the default playlists' own game data (OverrideGameData, OverrideGameDataDuo, OverrideGameDataSquad) sets that row to
    // 100, over a base of 0. So a kind at 0 keeps every placed one where the base is 0 too, and has none where the playlist
    // made it 0: 13.30's Swap, Race, Goose, Infiltration and others have no chests or ammo boxes. The
    // golden POI percents (Default.TreasureChest.GoldenPoi.*: 50-70%) are left alone: Default.GoldenPoi.Percents is 100 at
    // level 0 there, so BuildPOIGrid picks no Hot Spot.
    if (AFortAthenaMapInfo::HasTreasureChestSpawnInfos())
    {
        const TStructArray<FFortTreasureChestSpawnInfo>& Infos = MapInfo->TreasureChestSpawnInfos;
        TArray<UClass*> Classes;
        for (int32_t Index = 0; Index < Infos.Num(); ++Index)
        {
            Classes.Add(Infos[Index].TreasureChestClass);
        }
        for (int32_t Index = 0; Index < Infos.Num(); ++Index)
        {
            const FFortTreasureChestSpawnInfo& Info = Infos[Index];
            const FString What = Info.TreasureChestClass ? Info.TreasureChestClass->GetName() : FString(TEXT("treasure chest"));
            if (KeepsAllAtZero(Info.TreasureChestMinSpawnPercent, Info.TreasureChestMaxSpawnPercent, What))
            {
                CullChestsWithoutLoot(PlacedContainers, Info.TreasureChestClass, Classes, What);
                continue;
            }
            ApplySpawnPercent(PlacedContainers, Info.TreasureChestClass, Info.TreasureChestMinSpawnPercent, Info.TreasureChestMaxSpawnPercent, true, *What, Classes);
        }
    }
    if (AFortAthenaMapInfo::HasAmmoBoxSpawnInfos())
    {
        const TStructArray<FFortAmmoBoxSpawnInfo>& Infos = MapInfo->AmmoBoxSpawnInfos;
        TArray<UClass*> Classes;
        for (int32_t Index = 0; Index < Infos.Num(); ++Index)
        {
            Classes.Add(Infos[Index].AmmoBoxClass);
        }
        for (int32_t Index = 0; Index < Infos.Num(); ++Index)
        {
            const FFortAmmoBoxSpawnInfo& Info = Infos[Index];
            const FString What = Info.AmmoBoxClass ? Info.AmmoBoxClass->GetName() : FString(TEXT("ammo box"));
            if (KeepsAllAtZero(Info.AmmoBoxMinSpawnPercent, Info.AmmoBoxMaxSpawnPercent, What))
            {
                continue;
            }
            ApplySpawnPercent(PlacedContainers, Info.AmmoBoxClass, Info.AmmoBoxMinSpawnPercent, Info.AmmoBoxMaxSpawnPercent, false, *What, Classes);
        }
    }
}

static AFortGameStateAthena* AthenaGameStateOf(AFortGameModeAthena* GameMode)
{
    UWorld* World = GameMode->GetWorld();
    return World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
}
namespace
{

    // Core's record of this world's match: the work that waits for one of the game's events, and the timers Core set on
    // the world's timer manager. Each timer is a one-off that sets itself again while it is needed, so it stops with the
    // game mode (the game instance's timer manager outlives the world). A new game mode starts it over.
    struct FMatchEvents
    {
        FWeakObjectPtr GameMode;
        // The game phase HandleGamePhaseChanged last handled.
        uint8_t HandledPhase = 0xFF;
        // Whether the game state's GamePhaseChanged calls HandleGamePhaseChanged, and the pawns' OnDied HandlePawnDied.
        bool bPhaseBound = false;
        bool bPawnsBound = false;
        // ApplyContainerSpawnPercents left the spawn percents to the bus.
        bool bSpawnPercentsWaitForAircraft = false;
        // SpawnMapItemsFromPlaylist rolled these containers (the bus rolls the later ones) and placed the llamas, for
        // this playlist.
        TSet<FWeakObjectPtr> PlaylistRolledContainers;
        bool bPlaylistSpawnedLlamas = false;
        int32_t PlaylistRolledFor = -1;
        bool bAircraftHandled = false;
        // A player left since the last CheckMatchPlayers (HandlePlayerStateDestroyed), or died where the build's own handler
        // takes them out (PrepareAlivePlayerRemoval): the game's Logout took them out of
        // the alive players, which is one of the moments the game checks the win.
        bool bPlayerLeft = false;
        // The tick after GamePhaseChanged (RunGamePhase); where it can't be bound, CheckGamePhase's.
        FTimerHandle PhaseTimer;
        // The tick after a pawn of the match died or a player left (CheckMatchPlayers).
        FTimerHandle PlayersTimer;
        // Each minute from the bus on: the players' TimeElapsed events (StartTimeElapsedStatEvents).
        FTimerHandle TimeElapsedTimer;
        // The tick after OnCurrentPlaylistLoaded; before 4.4, CheckMatchPlaylist's.
        FTimerHandle PlaylistTimer;
        // 7.30+: the placed spawners' vehicles spawned while ShouldSpawnVehicle's gate was open, rolled the tick after
        // (RollGatedPlacedVehicles), once a world.
        TArray<FWeakObjectPtr> GatedPlacedVehicles;
        FTimerHandle GatedVehiclesTimer;
        bool bGatedVehiclesTaken = false;
        // Creative's hub, logged once its levels are in.
        FTimerHandle CreativeHubTimer;
        // What the calendar put on the island, logged once the playlist's actors have asked for it (ReportIslandEvent).
        FTimerHandle IslandEventTimer;
        // 12.61's water storm: who swims in it (UpdateFloatingPlayers).
        FTimerHandle FloatingTimer;
        // The playlist context tags SetPlaylistContextTags put in the game mode's GameContextTags, which the next
        // playlist's replace.
        TArray<FName> PlaylistContextTagNames;
        // The game state gave the match's playlist context tags (SetPlaylistContextTags), so AddPlaylistContextTag's
        // table, the stand-in for builds without them, adds nothing.
        bool bHasPlaylistContextTags = false;
    };
}

// A delegate's work runs the tick after the game's broadcast, outside the game function that broadcast it (the
// game mode's StartAircraftPhase, a pawn's death, the game state's OnPlaylistDataLoadCompleted), as Core's timers do.
static constexpr float NextTickDelay = 0.001f;
static FMatchEvents MatchEvents;

// Core's natives on the Battle Royale game mode's class, which the game's delegates call
// (AFortGameModeAthena::AddDelegateHandlers, at boot); null where the build has no such delegate or Core couldn't
// add one.
static UFunction* GamePhaseChangedHandler = nullptr;
static UFunction* GamePhaseStepChangedHandler = nullptr;
static UFunction* SafeZoneUpdatedHandler = nullptr;
static UFunction* CurrentPlaylistLoadedHandler = nullptr;
static UFunction* PawnDiedHandler = nullptr;
static UFunction* PlayerStateDestroyedHandler = nullptr;
static UFunction* PawnDestroyedHandler = nullptr;
static UFunction* PlayerDestroyedHandler = nullptr;

static FMatchEvents& MatchEventsOf(const AFortGameModeAthena* GameMode)
{
    if (MatchEvents.GameMode.Get() != GameMode)
    {
        MatchEvents = FMatchEvents();
        MatchEvents.GameMode = FWeakObjectPtr(GameMode);
    }
    return MatchEvents;
}

// A one-off timer on the game mode's world (its game instance's timer manager): Then runs Delay seconds from now, as
// long as the game mode is still there. A timer already in Handle is replaced.
static void SetGameModeTimer(AFortGameModeAthena* GameMode, FTimerHandle& Handle, float Delay, void (*Then)(AFortGameModeAthena*))
{
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const FWeakObjectPtr WeakGameMode(GameMode);
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakGameMode, Then]()
    {
        if (AFortGameModeAthena* Athena = static_cast<AFortGameModeAthena*>(WeakGameMode.Get()))
        {
            Then(Athena);
        }
    }), Delay, false);
}

static void ClearGameModeTimer(AFortGameModeAthena* GameMode, FTimerHandle& Handle)
{
    UWorld* World = GameMode && Handle.IsValid() ? GameMode->GetWorld() : nullptr;
    if (World)
    {
        World->GetTimerManager().ClearTimer(Handle);
    }
    Handle.Invalidate();
}

// 7.30+ (#648): the placed vehicles the playlist doesn't allow. Athena_VehicleSpawner_C binds SpawnVehicle to the
// game mode's OnMapInfoInitialized, and SpawnVehicle spawns when ShouldSpawnVehicle says so. The game broadcasts it
// from AFortGameStateAthena::OnPlaylistDataLoadCompleted (8.51 0xFE6E80) -> the game mode's OnPlaylistDataLoaded
// (slot 0x1A9, 0xFA7E80) -> AFortGameStateAthena::InitializeMapInfo (0xFE3870), and sets bPlaylistDataIsLoaded
// (+0xF38) only at that function's end, so every waiting spawner got ShouldSpawnVehicle's "not loaded yet" true and
// every vehicle spawned whatever the playlist and its Min/MaxSpawnPercent rows say (18 Stormwings on 8.51, whose
// Default.BiPlane rows are 0). 7.30 (0xD722C0 -> 0xD238B0 -> 0xD6C400) has the same order. The roll that should
// follow isn't in the client builds, so Core makes it with the game's ShouldSpawnVehicle once the flag is set.
// OnCurrentPlaylistLoaded comes between the spawns and the flag: the spawners are pending kill by then (each
// destroys itself after its spawn) but still bound, so their SpawnedVehicle is taken here and rolled the tick
// after. Spawners that begin play later find the flag set and roll themselves. Not in Creative.
static void RollGatedPlacedVehicles(AFortGameModeAthena* GameMode)
{
    FMatchEvents& Events = MatchEventsOf(GameMode);
    Events.GatedVehiclesTimer.Invalidate();
    TArray<FWeakObjectPtr> Vehicles = Events.GatedPlacedVehicles;
    Events.GatedPlacedVehicles.Empty();
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    if (!GameState || !GameState->bPlaylistDataIsLoaded)
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: the playlist data isn't loaded the tick after OnCurrentPlaylistLoaded, so the %d placed vehicles stay"), Vehicles.Num());
        return;
    }
    int32_t Placed = 0;
    int32_t Destroyed = 0;
    TArray<AFortAthenaVehicle*> SpawnedVehicles;
    // Per vehicle class: how many spawned, and how many of them stay.
    TMap<FName, TPair<int32_t, int32_t>> Classes;
    for (const FWeakObjectPtr& WeakVehicle : Vehicles)
    {
        AActor* Vehicle = static_cast<AActor*>(WeakVehicle.Get());
        if (!Vehicle)
        {
            continue;
        }
        ++Placed;
        UClass* VehicleClass = Vehicle->GetClass();
        TPair<int32_t, int32_t>& Counts = Classes.FindOrAdd(VehicleClass->GetFName());
        ++Counts.Key;
        if (!GameMode->ShouldSpawnVehicle(VehicleClass) && Vehicle->Destroy())
        {
            ++Destroyed;
            continue;
        }
        ++Counts.Value;
        SpawnedVehicles.Add(static_cast<AFortAthenaVehicle*>(Vehicle));
    }
#if WITH_SERVER_CODE
    for (AFortAthenaVehicle* const Vehicle : SpawnedVehicles)
    {
        Vehicle->InitServerCriticalHealth();
        Vehicle->BindVehicleHit();
    }
    UFortDagwoodVehicleManager::MakeShareInoperable(SpawnedVehicles);
#endif
    FString ClassesText;
    for (const TPair<FName, TPair<int32_t, int32_t>>& Pair : Classes)
    {
        ClassesText += FString::Printf(L"%s%s %d of %d", ClassesText.IsEmpty() ? L"" : L", ", *Pair.Key.ToString(), Pair.Value.Value, Pair.Value.Key);
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d of %d placed vehicles spawn (the playlist's ShouldSpawnVehicle once its data is loaded), %d destroyed%s%s"), Placed - Destroyed, Placed, Destroyed,
        ClassesText.IsEmpty() ? L"" : L": ", *ClassesText);
}

// 9.40+: the vehicles Core's AFortAthenaVehicleSpawner::BeginPlay had the map's spawners spawn from
// OnMapInfoInitialized. Their Blueprint keeps no SpawnedVehicle (it sets it to None) and destroys the spawner, so the
// placed vehicles are the world's vehicles (nothing else spawns one before the match), and they are rolled even when
// the playlist data was already loaded: the Blueprint's SpawnVehicle no longer asks.
static void TakeSpawnedPlacedVehicles(AFortGameModeAthena* GameMode, FMatchEvents& Events)
{
    UClass* VehicleClass = AFortAthenaVehicle::StaticClass();
    UWorld* World = GameMode->GetWorld();
    if (!VehicleClass || !World)
    {
        return;
    }
    Events.bGatedVehiclesTaken = true;
    for (TObjectIterator<AActor> It; It; ++It)
    {
        AActor* Vehicle = *It;
        if (Vehicle->GetWorld() == World && !Vehicle->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) && Vehicle->IsA(VehicleClass)
            && !Vehicle->IsPendingKill())
        {
            Events.GatedPlacedVehicles.Add(FWeakObjectPtr(Vehicle));
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the placed vehicle spawners spawned %d vehicles from OnMapInfoInitialized (9.40's Blueprint asks no ShouldSpawnVehicle); they are rolled the tick after"),
        Events.GatedPlacedVehicles.Num());
    if (Events.GatedPlacedVehicles.Num() > 0)
    {
        SetGameModeTimer(GameMode, Events.GatedVehiclesTimer, NextTickDelay, &RollGatedPlacedVehicles);
    }
}

static void TakeGatedPlacedVehicles(AFortGameModeAthena* GameMode)
{
    FMatchEvents& Events = MatchEventsOf(GameMode);
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    const bool bNativeSpawners = AFortAthenaVehicleSpawner::HasNativeSpawnVehicle();
    if (Events.bGatedVehiclesTaken || !GameState || (!AFortGameModeAthena::HasShouldSpawnVehicle() && !bNativeSpawners) || AFortGameModeAthena::HasShouldSpawnVehiclePostPlaylistLoad()
        || !AFortGameModeAthena::HasMapInfoInitialized() || !AFortGameStateAthena::HasPlaylistDataLoadState() || (GameState->bPlaylistDataIsLoaded && !bNativeSpawners)
        || AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        return;
    }
    if (bNativeSpawners)
    {
        TakeSpawnedPlacedVehicles(GameMode, Events);
        return;
    }
    UClass* SpawnerClass = FindObject<UClass>(nullptr, L"/Game/Athena/DrivableVehicles/Athena_VehicleSpawner.Athena_VehicleSpawner_C");
    const UProperty* SpawnedVehicleProperty = SpawnerClass ? SpawnerClass->FindPropertyByName(FName(L"SpawnedVehicle", FNAME_Find)) : nullptr;
    if (!SpawnedVehicleProperty || SpawnedVehicleProperty->GetSize() != sizeof(AActor*))
    {
        return;
    }
    Events.bGatedVehiclesTaken = true;
    int32_t Spawners = 0;
    for (UObject* Object : GameMode->OnMapInfoInitialized.GetAllObjectsEvenIfUnreachable())
    {
        if (!Object->IsA(SpawnerClass))
        {
            continue;
        }
        ++Spawners;
        AActor* Vehicle = *reinterpret_cast<AActor**>(reinterpret_cast<uint8_t*>(Object) + SpawnedVehicleProperty->GetOffset_ForInternal());
        if (Vehicle && !Vehicle->IsPendingKill())
        {
            Events.GatedPlacedVehicles.Add(FWeakObjectPtr(Vehicle));
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d placed vehicle spawners spawned %d vehicles before the playlist data was loaded (ShouldSpawnVehicle's gate open); they are rolled the tick after"),
        Spawners, Events.GatedPlacedVehicles.Num());
    if (Events.GatedPlacedVehicles.Num() > 0)
    {
        SetGameModeTimer(GameMode, Events.GatedVehiclesTimer, NextTickDelay, &RollGatedPlacedVehicles);
    }
}

// Core's: Epic calls AFortAthenaMapInfo::SpawnLlamas from the game mode's OnPlaylistDataLoaded, after the safe zone
// locations (21.40 0x148FD22D3 calls 0x148F141F0, an empty body; the empty calls on the map info at 5.41 0xBF4731, 6.00
// 0xC28971, 7.40 0xD4C321, 8.51 0xFA8153 and 10.40 0x11D1CE4 are there too). 3.3 keeps no call to it
// (no call to the shared empty function has the map info as this), so it can't be redirected. From 4.4 the llamas are
// placed the tick after OnCurrentPlaylistLoaded, which follows OnPlaylistDataLoaded (SpawnMapItemsFromPlaylist). Before
// it, and where that didn't happen, when the bus is under way (HandleGamePhaseChanged), the match's playlist final by
// then: their quantity rows are AthenaGameData's, which a playlist's own game data replaces (as for the spawn percents),
// and the match's playlist comes with its assignment.
//
// The Creative hub has none (#1140): its map info is DefaultMapInfo_C too and the Creative game data
// (AthenaCompositeGD_Creative) answers Default.Llamas.QuantityMin/Max with 100, but no Creative playlist ever had Supply
// Llamas, so Epic's stripped code skipped Creative-mode playlists (bEnableCreativeMode, from 6.01; a best guess, as no
// LlamaQuantity reader is left in 12.41). Battle Lab (bEnableCreativeMode,
// Athena.BattleLab) keeps its llamas as before: it is a Battle Royale sandbox on its own island, not the hub.
//
// Party Royale has none either (#1213): its own OverrideGameData answers 100 too (13.40's and 14.00's paks),
// next to rows that take its chests and ammunition away, and the mode has no weapons or materials to find. A best guess
// as well: its playlists are not Creative-mode ones, so they are told by their GameType.
static void SpawnMapLlamas(AFortGameModeAthena* GameMode)
{
    AFortGameStateAthena* GameState = AFortAthenaMapInfo::HasLlamas() ? AthenaGameStateOf(GameMode) : nullptr;
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (Playlist && UFortPlaylistAthena::HasEnableCreativeMode() && Playlist->bEnableCreativeMode && !GameState->IsBattleLabModePlaylist())
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: no Supply Llamas, %s is a Creative-mode playlist"), *GetNameSafe(Playlist));
        return;
    }
    if (Playlist && Playlist->IsSocialGameType())
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: no Supply Llamas, %s is a social playlist"), *GetNameSafe(Playlist));
        return;
    }
    if (AFortAthenaMapInfo* MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr)
    {
        MapInfo->SpawnLlamas();
    }
}

void AFortGameModeAthena::ApplyContainerSpawnPercents()
{
#if WITH_SERVER_CODE
    // AFortAthenaMapInfo's TreasureChestClass and AmmoBoxClass with their Min/MaxSpawnPercent (from 1.7.2). The code that
    // read them is server-only and no client build has it (Core-Docs Athena-Gameplay-1.7.2.md §2.4), so every placed chest
    // spawned: on Epic's servers 50 to 70% of them did (#205). Still none in 12.00, 12.61 or 21.40 (the percents' names
    // are only reflection strings). 21.40 has the function's name, AFortAthenaMapInfo::UpdateBuildingContainerSpawns
    // (0x148F362B0, an empty body): UpdateLootForBuildingContainers calls it right after UpdateVendingMachines, so from
    // 4.4 the containers roll where the machines do, once the match's playlist is in (SpawnMapItemsFromPlaylist). On
    // builds that roll at the world's creation, best guess at Epic's moment: each container's
    // ABuildingContainer::WorldReady (21.40 0x149553B60, 12.61 0xFFFF80099AC13270, 12.00 0xFFFF80089058C640, 10.40 0xFFFF800893D6D7C0, 7.40 0xFFFF8009E1262A30:
    // the older two only set flag bits on authority, no roll), whose 21.40 Athena-game-mode block casts the game
    // state, sets its flags and ends on OnBecomeRelevant (the bots' loot octree, not a roll: BuildingContainer.h); the
    // world manager calls it on every placed actor just before the game
    // mode's FinishWorldInitialization, so the roll here, one world-wide pass right after, is the same moment.
    if (FParse::Param(FCommandLine::Get(), L"SpawnAllLoot"))
    {
        return;
    }
    // The spawn percents are AthenaGameData's rows (Default.TreasureChest and Default.AmmoBox), and from 1.11 a playlist's
    // own game data replaces them: ApplyPlaylistDataTables copies its GameData over AthenaGameData ("Patched Game Data
    // with %s", 3.2 0x9AEF10, the curve table at the playlist class default +0x360), as Teams of 20's does (#238: chests
    // 60-80%, ammo boxes 75-90%). The world starts on the map URL's playlist and the match's comes with its assignment,
    // so on those builds the percents wait for the match's playlist (from 4.4, SpawnMapItemsFromPlaylist), else for the
    // bus, when the playlist is the match's and its game data in place (HandleGamePhaseChanged). Nobody is near the map's
    // containers then (the bus flies at AthenaGameData's Default.Aircraft.Height, 80000 on 3.2).
    if (Finder::ResolvePlaylistDataTablesLive())
    {
        MatchEventsOf(this).bSpawnPercentsWaitForAircraft = true;
        return;
    }
    ApplySpawnPercents(this, GetPlacedContainers(GetWorld()));
    ApplyVehicleSpawnPercents(this);
#endif
}

static bool ShouldSpawnVehicleFromItemDefinition(UClass* VehicleClass)
{
#if WITH_SERVER_CODE
    // 12.10 (CL-11883027) drops VehicleClassDetails: each spawner's FortVehicleItemDef holds the Min/MaxSpawnPercent
    // rows (VID_MeatballVehicle_L: Default.Boat.*, the row 12.00's DefaultMapInfo gave MeatballVehicle_L_C). The roll is
    // server-only: 12.10's only reader of FortVehicleItemDef is GetVehicleClass (0x1821320, the definition's
    // VehicleActorClass), and no client code reads the percents. 21.40's spawner caches its definition
    // (CachedFortVehicleItemDef, bIsVehicleItemDefCached), so Epic rolls the spawner's own one; the placed vehicles are
    // rolled after their spawners are gone, so Core takes the definition whose VehicleActorClass is the vehicle's class
    // (one definition per class in 12.10's paks). A definition without the rows keeps the constructor's 0 (0x1EC3F50):
    // GolfCart, Quad, ShoppingCart and Jackal stay off the map as their 12.00 rows had them (0 of 30 in 12.00 matches).
    // No 12.10 VID_* sets MaxNumberCanSpawn or Min/MaxPercentWithGas (12.00 used them only for the unreleased Dagwood).
    // Built at the world's first roll (its spawners loaded their definitions as they began play, GetVehicleClass's
    // LoadSynchronous) and again when a definition went away; weak, as it outlives the world.
    static TMap<UClass*, TWeakObjectPtr<UFortVehicleItemDefinition>> Definitions;
    static TWeakObjectPtr<UWorld> DefinitionsWorld;
    const auto FindDefinition = [VehicleClass](bool& bStale) -> const UFortVehicleItemDefinition*
    {
        for (UClass* Class = VehicleClass; Class; Class = Class->GetSuperClass())
        {
            if (const TWeakObjectPtr<UFortVehicleItemDefinition>* Definition = Definitions.Find(Class))
            {
                bStale = !Definition->IsValid();
                return Definition->Get();
            }
        }
        return nullptr;
    };
    UWorld* const World = GWorld;
    bool bStale = DefinitionsWorld.Get() != World;
    const UFortVehicleItemDefinition* Found = bStale ? nullptr : FindDefinition(bStale);
    if (bStale)
    {
        Definitions.Empty();
        DefinitionsWorld = TWeakObjectPtr<UWorld>(World);
        for (TObjectIterator<UFortVehicleItemDefinition> It; It; ++It)
        {
            if (UClass* ActorClass = It->VehicleActorClass.Get())
            {
                Definitions.Add(ActorClass, TWeakObjectPtr<UFortVehicleItemDefinition>(*It));
            }
        }
        Found = FindDefinition(bStale);
    }
    if (!Found)
    {
        return false;
    }
    const float MinPercent = FMath::Clamp(Found->VehicleMinSpawnPercent.GetValueAtLevel(0.0f) * 0.01f, 0.0f, 1.0f);
    const float MaxPercent = FMath::Clamp(Found->VehicleMaxSpawnPercent.GetValueAtLevel(0.0f) * 0.01f, 0.0f, 1.0f);
    const float SpawnPercent = FMath::FRand() * (MaxPercent - MinPercent) + MinPercent;
    return SpawnPercent >= FMath::FRand();
#else
    return true;
#endif
}

void AFortGameModeAthena::JumpToSafeZonePhase()
{
    Reflection::FParams Params(FindStaticFunction_JumpToSafeZonePhase(), true);
    Params.Call(this);
}

bool AFortGameModeAthena::ShouldSpawnVehicle(UClass* VehicleClass)
{
#if WITH_SERVER_CODE
    // 9.40 dropped it; 9.30's (0x1129130): true until the playlist data is loaded, then VehicleClass's entry in the map
    // info's VehicleClassDetails (none: false) rolls a percent between its Min and Max (each /100, clamped to 0-1).
    // 9.30 matches the class exactly; Core also takes an entry for a parent class, because 9.40's DefaultMapInfo lists
    // the Driftboard as the native FortAthenaJackalVehicle (Default.HoverBoard, 50%) while Athena_JackalSpawner_C
    // spawns JackalVehicle_Athena_C, so an exact match would destroy every Driftboard.
    if (!HasShouldSpawnVehicle() && AFortAthenaVehicleSpawner::HasNativeSpawnVehicle())
    {
        AFortGameStateAthena* GameState = AthenaGameStateOf(this);
        if (!GameState)
        {
            return false;
        }
        if (!GameState->bPlaylistDataIsLoaded)
        {
            return true;
        }
        if (!AFortAthenaMapInfo::HasVehicleClassDetails() && UFortVehicleItemDefinition::HasSpawnPercents())
        {
            return ShouldSpawnVehicleFromItemDefinition(VehicleClass);
        }
        AFortAthenaMapInfo* MapInfo = AFortAthenaMapInfo::HasVehicleClassDetails() ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
        if (!MapInfo || !VehicleClass)
        {
            return false;
        }
        const FVehicleClassDetails* Found = FindVehicleClassDetails(MapInfo->VehicleClassDetails, VehicleClass);
        if (!Found)
        {
            return false;
        }
        const float MinPercent = FMath::Clamp(Found->VehicleMinSpawnPercent.GetValueAtLevel(0.0f) * 0.01f, 0.0f, 1.0f);
        const float MaxPercent = FMath::Clamp(Found->VehicleMaxSpawnPercent.GetValueAtLevel(0.0f) * 0.01f, 0.0f, 1.0f);
        const float SpawnPercent = FMath::FRand() * (MaxPercent - MinPercent) + MinPercent;
        return SpawnPercent >= FMath::FRand();
    }
#endif
    Reflection::FParams Params(FindStaticFunction_ShouldSpawnVehicle(), true);
    if (!Params.Set(L"VehicleClass", VehicleClass) || !Params.Call(this))
    {
        return true;
    }
    return Params.Take<bool>(L"ReturnValue");
}

TSubclassOf<AActor> AFortGameModeAthena::GetVehicleClassOverride(TSubclassOf<AActor> DefaultVehicleClass) const
{
    Reflection::FParams Params(FindStaticFunction_GetVehicleClassOverride(), true);
    if (!Params.Set(L"DefaultVehicleClass", DefaultVehicleClass.Get()) || !Params.Call(const_cast<AFortGameModeAthena*>(this)))
    {
        return nullptr;
    }
    return Params.Take<UClass*>(L"ReturnValue");
}

bool AFortGameModeAthena::ShouldSpawnVehiclePostPlaylistLoad(UClass* VehicleClass)
{
    Reflection::FParams Params(FindStaticFunction_ShouldSpawnVehiclePostPlaylistLoad(), true);
    if (!Params.Set(L"VehicleClass", VehicleClass) || !Params.Call(this))
    {
        return true;
    }
    return Params.Take<bool>(L"ReturnValue");
}

static FName RedirectFactionTreasureGroup(const AFortGameModeAthena* GameMode, FName TierGroup);

FName AFortGameModeAthena::RedirectLootTierGroup(FName TierGroup)
{
    // The override (1.7.2 0x3FA190) is intact, but its caller went with the stripped container and building code, so
    // Battle Royale's chests and ammo boxes rolled Save the World's Loot_Treasure and Loot_Ammo.
    // FName* RedirectLootTierGroup(FName* OutResult, FName InGroup), the name passed by value in r8.
    if (!Finder::ResolveLootTierRedirectLive())
    {
        return TierGroup;
    }
    FName Redirected;
    CallVirtual<FName*>(this, Natives::AFortGameMode_RedirectLootTierGroupIndex, &Redirected, TierGroup);
    return RedirectFactionTreasureGroup(this, Redirected);
}

bool AFortGameModeAthena::AddPlaylistContextTag(FGameplayTagContainer& Tags)
{
    // The game mode's GameContextTags (1.8 +0x5A0) are the context of every quest event (AFortPlayerController's
    // GetSourceAndContextTags, 0x87DC20, through the game mode's 0x3F2D80), and Battle Royale's objectives ask for the
    // playlist there (interact_athena_treasurechest, daily_athena_loot_chest's: Athena.Playlist). Only Save the World's
    // world record fills them (OnInitWorldRecordComplete, 0x591340: theater, zone theme and tile tags; BP_ZT_Athena has
    // no ZoneTags), and no code names the Athena.Playlist tags (PvPTags rows 21-23, and 1.10's row 24
    // Athena.Playlist.FiftyFifty for 50v50), so a Battle Royale event had no context and matched none of them. The
    // playlist ids are MCP's, as the match's CurrentPlaylistId has them. The lobby's event queues EventN send playlists
    // 15, 13, 14, 17, 12, 16, 18, 19 for N = 1..8 (the matchmaking button's switch, 2.4.2 0x20FBC90), and their quests
    // (athenaeventN_playmatches) count Athena.Playlist.Event.N (Core-Backend #190, #195).
    // From 4.4 the game state works the context out itself (AFortGameStateAthena::GetAthenaPlaylistContextTags, 4.5
    // 0xA6ADF0, 12.30 0xFFFF80091FEBDAE0: the playlist's GameplayTagContainer plus Athena.Playlist.Solo, .Duo, .Squad (12.x
    // also .Trios) or .LargeTeam by MaxTeamSize) and passes it with OnCurrentPlaylistLoaded, which SetPlaylistContextTags
    // puts in GameContextTags. Once it has, this table is not Epic's and adds nothing: on 4.4+ it only ever repeated the
    // team size tag, or named a bare Athena.Playlist (a parent of that tag) or a Season 3 queue tag whose quests the
    // backend no longer grants there (50v50 is playlist 50 from 3.5, not 11).
    if (MatchEventsOf(this).bHasPlaylistContextTags)
    {
        return false;
    }
    const int32_t PlaylistId = CurrentPlaylistId;
    static const wchar_t* const EventNames[] = { L"Athena.Playlist.Event.5", L"Athena.Playlist.Event.2", L"Athena.Playlist.Event.3", L"Athena.Playlist.Event.1",
        L"Athena.Playlist.Event.6", L"Athena.Playlist.Event.4", L"Athena.Playlist.Event.7", L"Athena.Playlist.Event.8" };
    // 3.0's queues past AthenaEvent8 play their own playlist: the button's switch (3.0 0xD660F0) gives AthenaEvent<N>
    // playlist N from 21 to 54, so playlist N's matches are queue N's, Athena.Playlist.Event.<N>, as Playlist_5x20's
    // AthenaPlaylistTag has it (PlaylistId 22) and the quests count them (athenaevent27_playmatches:
    // complete_athena_event_27, Solid Gold's playlist 27).
    const FString QueueName = PlaylistId >= 21 && PlaylistId <= 54 ? FString::Printf(L"Athena.Playlist.Event.%d", PlaylistId) : FString();
    const wchar_t* const Name = PlaylistId == 2 ? L"Athena.Playlist.Solo" : PlaylistId == 10 ? L"Athena.Playlist.Duo" : PlaylistId == 9 ? L"Athena.Playlist.Squad"
        : PlaylistId == 11 ? L"Athena.Playlist.FiftyFifty" : PlaylistId >= 12 && PlaylistId <= 19 ? EventNames[PlaylistId - 12]
        : !QueueName.IsEmpty() && !FName(*QueueName, FNAME_Find).IsNone() ? *QueueName : L"Athena.Playlist";
    const FGameplayTag Tag{ FName(Name) };
    if (Tags.GameplayTags.Contains(Tag))
    {
        return false;
    }
    Tags.GameplayTags.Add(Tag);
    for (const wchar_t* const ParentName : { L"Athena.Playlist", L"Athena" })
    {
        const FGameplayTag Parent{ FName(ParentName) };
        if (!(Parent == Tag) && !Tags.ParentTags.Contains(Parent))
        {
            Tags.ParentTags.Add(Parent);
        }
    }
    return true;
}

APawn* AFortGameModeAthena::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
#if WITH_SERVER_CODE
    // The aircraft is the start spot of everyone in it (ChoosePlayerStart, 0x3CA260), and at the end of its path everyone
    // still inside leaves it in the same frame (OnAircraftExitedDropZone, 0x3F35B0: RestartPlayer for each). AFortGameMode's
    // spawn (0x592920) won't put a pawn within 6 units of another player's: it asks ChoosePlayerStart for another spot, the
    // aircraft again, five times, then fails. So only the first of them left the bus and the rest stayed inside (#80). The
    // aircraft spawns the pawn where it is, whatever is there, as the engine's default spawn does (the spot's location and
    // yaw); the warmup island's spots keep AFortGameMode's spawn.
    AFortAthenaAircraft* Aircraft = Cast<AFortAthenaAircraft>(StartSpot);
    // 11.00: where the player's map discovery stands (a new match's map stayed fogged over the profile's discoveries).
    AFortPlayerControllerAthena* SpawningController = UFortControllerComponent_MapDiscoverability::IsAvailable() && NewPlayer
        ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(NewPlayer)) : nullptr;
    if (UFortControllerComponent_MapDiscoverability* Discoverability = SpawningController ? SpawningController->DiscoverabilityComponent : nullptr)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Map discovery: %s gets a pawn with %s"), *NewPlayer->GetName(), *Discoverability->DescribeDiscoveredData());
    }
    // A player who gets a pawn here is back in play (RespawnPlayerAfterDeath's restart, or a warmup one): the spectating
    // their death started ends with it (#426).
    if (AFortPlayerControllerAthena* AthenaController = !Aircraft && NewPlayer ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(NewPlayer)) : nullptr)
    {
        AthenaController->StopSpectatingOnDeath();
        ABuildingGameplayActorSpawnMachine::NotifyPlayerRestarted(AthenaController);
        AFortAthenaMutator_Payback::NotifyDeadStateChanged(AthenaGameStateOf(this), Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(AthenaController->PlayerState))), false);
    }
    if (!Aircraft)
    {
        FCoreAthenaBotManager::NotifyNativeBotRestarted(NewPlayer);
    }
    // A respawn in the safe zones phase (4.2's Playground, #308): ChoosePlayerStart (4.2 0xA0AE70) gives the engine's
    // player start, on the warmup island, and RespawnPlayerAfterDeath (0xA57AD0) has the new pawn BeginSkydiving there.
    // The playlist's RespawnLocation is Air, which no code left in the build reads: the pawn starts in the air over
    // where the player died, at the playlist's RespawnHeight (GetRespawnHeight; before 5.41, as high as the bus flies),
    // and skydives from there.
    FVector RespawnLocation;
    float RespawnHeight = 0.0f;
    bool bRespawnInAir = false;
    // What the game's FinishRestartPlayer does with the pawn next, for the log.
    FString GameRespawnPlace;
    // 8.30's Reboot Van: a player being rebooted restarts at the start spot ChoosePlayerStart gave (the van's
    // ResurrectionLocation), and FinishRestartPlayer (0xF08870) leaves the pawn there unless the van reboots in the air.
    AFortPlayerStateAthena* SpawnState = NewPlayer ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(NewPlayer->PlayerState))) : nullptr;
    const bool bRebooting = SpawnState && AFortPlayerStateAthena::HasResurrection() && SpawnState->bResurrectingNow;
    if (bRebooting && Natives::AFortPlayerStateAthena_StartingTeamSize > 0)
    {
        // Back in the match: the team's win counts only for a player still without a count (-1, 15.21 0x2105EC9).
        *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(SpawnState) + Natives::AFortPlayerStateAthena_PlayersOutlived) = -1;
    }
    // Operation: Infiltration's players restart at their side's start (FortGameModeAthena_ChoosePlayerStartCustom, 14.10
    // 0x2176B70), and its FortGameModeAthena_OnFinishRestartPlayer (0x2177440) clears the respawn place.
    const bool bRoundStart = !Aircraft && AFortAthenaMutator_RoundHelper::IsUsedSpawnSlot(StartSpot);
    if (!Aircraft && !bRebooting && !bRoundStart && StartSpot && NewPlayer && FDeathInfo::HasDeathLocation() && AFortPlayerStateAthena::HasEliminator())
    {
        UWorld* SpotWorld = GetWorld();
        AFortGameStateAthena* GameState = SpotWorld ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(SpotWorld->GetGameState())) : nullptr;
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(NewPlayer->PlayerState)));
        // From 6.00 the death is stored as the game stores one (AFortPlayerControllerAthena::OnPawnDied), and the game's
        // own FinishRestartPlayer (6.02 0xBC7430, 6.01 0xBC5DB0, 6.00 0xFFFF80091AE2C080) then moves the pawn spawned here:
        // TeleportTo the respawn place the death handler worked out (6.02's RespawnData; 6.01 and 6.00 work it out there,
        // 6.00 0xFFFF80091AE25130 always in the air), a mutator's (Disco Domination's, by the team's side of the current
        // circle) or else the death's location, raised by the playlist's RespawnHeight (6.00: 50000 without a playlist)
        // where the playlist has bRespawnInAir, up to 55000. That place comes from the stored
        // DeathLocation, not from where this pawn is, so the height isn't added twice: Playground's ends where it is
        // spawned here, Disco Domination's at the mutator's place. The spawn in the air stays, as where the pawn is
        // left should that move fail (TeleportTo checks the place), and it is given whenever the game will make the
        // move, which is for a stored death (bInitialized) and not what IsRespawningAllowed says now: its storm rule
        // was asked as the player died, and says no once the storm has passed over where that was.
        const bool bStoredDeath = AthenaState && AFortPlayerStateAthena::HasSetDeathInfo() && FDeathInfo::HasInitialized() && AthenaState->DeathInfo.bInitialized && !AthenaState->DeathInfo.bDBNO;
        if (GameState && AthenaState && GameState->GamePhase == EAthenaGamePhase::GetSafeZones() && (bStoredDeath || IsRespawningAllowed(AthenaState)))
        {
            const FVector DeathLocation = AthenaState->DeathInfo.DeathLocation;
            bRespawnInAir = DeathLocation.X != 0.0f || DeathLocation.Y != 0.0f || DeathLocation.Z != 0.0f;
            RespawnHeight = GetRespawnHeight(DeathLocation);
            RespawnLocation = DeathLocation + FVector(0.0f, 0.0f, RespawnHeight);
            if (bStoredDeath && AFortPlayerStateAthena::HasRespawnData() && AthenaState->RespawnData.bRespawnDataAvailable)
            {
                FFortRespawnData& RespawnData = AthenaState->RespawnData;
                // Knockout's intact CalculateRespawnData (14.60 0x21BB2F0) knows the shield alone, not the walls inside it (#1247).
                const AFortAthenaMutator_Cobalt* const Knockout = AFortAthenaMutator_Cobalt::GetCurrent(this);
                const AAthenaCobaltStormShield* const Shield = Knockout ? Knockout->GetStormShieldForTeam(static_cast<uint8_t>(AthenaState->TeamIndex)) : nullptr;
                if (Shield)
                {
                    RespawnData.RespawnLocation = Knockout->KeepInsideWalls(reinterpret_cast<const AActor*>(Shield)->GetTransform().GetLocation(), RespawnData.RespawnLocation);
                }
                const FVector Place = RespawnData.RespawnLocation;
                // FinishRestartPlayer makes the move once both sides are ready (RespawnPlayerAfterDeath waits for that).
                const bool bClientIsReady = RespawnData.bClientIsReady;
                const bool bServerIsReady = RespawnData.bServerIsReady;
                // The pawn starts at the place the death handler worked out, as FinishRestartPlayer leaves it. That place
                // keeps the game's height limits (#889: a Creative death at Z 138317, killed InstantEnvironmental over
                // the island's ceiling, got Z 19000), where the death's location plus RespawnHeight put the new pawn back
                // over the ceiling: it died as it spawned, before possession, and the player stayed dead.
                if (Place.X != 0.0f || Place.Y != 0.0f || Place.Z != 0.0f)
                {
                    RespawnLocation = Place;
                    RespawnHeight = Place.Z - DeathLocation.Z;
                }
                GameRespawnPlace = FString::Printf(TEXT("; the death's respawn place is (%.0f, %.0f, %.0f), where the game %s (the client %s ready for it, the server %s)"), Place.X, Place.Y, Place.Z,
                    bClientIsReady && bServerIsReady ? L"moves it next" : L"doesn't move it", bClientIsReady ? L"is" : L"isn't", bServerIsReady ? L"is" : L"isn't");
            }
            else if (bStoredDeath)
            {
                GameRespawnPlace = L"; the game then moves it to the respawn place it works out for the stored death";
            }
        }
    }
    UClass* PawnClass = (Aircraft || bRespawnInAir) && NewPlayer ? GetDefaultPawnClassForController(NewPlayer) : nullptr;
    UWorld* World = PawnClass ? GetWorld() : nullptr;
    if (World)
    {
        const FTransform SpotTransform = Aircraft ? Aircraft->GetTransform() : StartSpot->GetTransform();
        const float HalfYaw = SpotTransform.Rotation.Rotator().Yaw * (3.1415926535897932f / 360.0f);
        FTransform SpawnTransform;
        SpawnTransform.Rotation.Z = FMath::Sin(HalfYaw);
        SpawnTransform.Rotation.W = FMath::Cos(HalfYaw);
        SpawnTransform.SetLocation(Aircraft ? SpotTransform.GetLocation() : RespawnLocation);

        FActorSpawnParameters SpawnInfo;
        SpawnInfo.ObjectFlags = SpawnInfo.ObjectFlags | RF_Transient;
        SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        APawn* Pawn = Cast<APawn>(World->SpawnActor(PawnClass, &SpawnTransform, SpawnInfo));
        if (Pawn && !Aircraft)
        {
            // The pawn's address goes with it: HandlePawnDestroyed logs each dead pawn's (#411).
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s respawns in the air as %s (0x%llX) at (%.0f, %.0f, %.0f), %.0f over where they died%s"), *NewPlayer->GetName(),
                *Pawn->GetName(), reinterpret_cast<uintptr_t>(Pawn), RespawnLocation.X, RespawnLocation.Y, RespawnLocation.Z, RespawnHeight, *GameRespawnPlace);
        }
        else if (Pawn)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s leaves the aircraft as %s (0x%llX)"), *NewPlayer->GetName(), *Pawn->GetName(), reinterpret_cast<uintptr_t>(Pawn));
            // 12.00: off the bus the player can no longer thank the driver (the client sends ServerThankBusDriver only while
            // IsInAircraft), so Deadpool's "don't thank the bus driver" is settled here. Nothing in 12.00 calls
            // ServerThankBusDriverCheck: its server-side caller is stripped. Both ways off the bus come here, the jump
            // (ServerAttemptAircraftJump -> ServerRestartPlayer) and OnAircraftExitedDropZone's forced drop (0x17B7460:
            // RestartPlayer for each player still aboard); ExitAircraft (0x1AE77B0, intact) doesn't call it. Best guess at
            // Epic's place. No client calls it either: 21.40's RPC (0x1484A57B0) has no native caller (ServerThankBusDriver
            // has one, OnEmotePicker), and 13.00's Athena_PlayerController, AthenaAircraft, AthenaHUD and AthenaHUDMenu
            // Blueprints don't name it, so the stat isn't sent twice.
            if (AFortPlayerControllerAthena* Leaving = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(NewPlayer)))
            {
                Leaving->ServerThankBusDriverCheck();
            }
        }
        else
        {
            UE_LOG(LogFortGameModeAthena, Error, TEXT("Battle Royale: couldn't spawn %s's %s %s"), *NewPlayer->GetName(), *PawnClass->GetName(), Aircraft ? L"at the aircraft" : L"in the air");
        }
        return Pawn;
    }
#endif
    return AFortGameModeZone::SpawnDefaultPawnFor_Implementation(NewPlayer, StartSpot);
}

// What GetStartingItems adds with each new pawn, in a match with an inventory override loadout (8.50+): Endgame's team
// loadouts, Slide's, Blades' and Close Encounters' items.
static void GiveMutatorStartingItems(AFortGameModeAthena* GameMode, AController* NewPlayer, bool bInitialSpawn)
{
#if WITH_SERVER_CODE
    // 8.50's Endgame: the team loadouts are AshtonInventoryMutator's answer to GetStartingItems (its
    // FortGameModeAthena_GetInventoryOverride, 0x108C490): the Chitauri's AGID_AshtonPack_Milo Always, the heroes'
    // AGID_Athena_Booty_Ashton, R and VR Ore guns, ammo and wood only while the game phase is Aircraft
    // (AircraftPhaseOnly). Nothing left in the build calls GetStartingItems. Core's: each time the player possesses a
    // new pawn (OnPlayerPossessedPawn), from the warmup island on (the kit's GA_AshtonPack_EquipWeapon_Milo reads
    // Default.Ashton.Milo.JetpackOnStarter for the starter island), at the aircraft's exit (StartAircraftPhase's stripped
    // per-player call, Core's RemoveAllInventoryItems, takes the warmup's items before the phase is set) and at each respawn
    // (a villain's death takes the Chitauri kit, VillainItemDefs, the death handler 0x106F380; CoreV2 #640). After the
    // possession, because a gadget's ability set is passive: GA_AshtonPack_EquipWeapon_Milo (the Milo rifle, the
    // launcher, the jetpack) and GA_AshtonPack_Milo_BlockAbilities activate as they are granted and need the new pawn as
    // the ability system's avatar; granted at the bus's SpawnDefaultPawnFor they found none, so a Chitauri had the pack
    // but no weapons and could pick up floor loot (CoreV2 #642). Items the player still holds aren't given twice
    // (GiveStartingItems). The same answer comes from every inventory override mutator with a loadout (CoreV2 #643):
    // Slide's grappler, Blades' sword, Close Encounters' jetpack (InventoryUpdateOverride Always). Only in a match with
    // one; the slot is found from 8.50 (AFortAthenaMutator_Ashton::HookNatives).
    // 9.01's Wick's Bounty answers it too (AFortAthenaMutator_Wax's, 0x11095A0): the answer adds the player to the
    // mutator's PlayerData with LivesToStartPlayerWith lives and gives them TokensToStartWith tokens (4 in squads); it
    // adds no item. Without it a player had no lives (one death took them out) and no tokens to carry or win with.
    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(NewPlayer));
    UWorld* World = GameMode->GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    // 10.40's Arsenal answers it by giving the weapons itself.
    if (AFortAthenaMutator_GG* GunGame = PlayerController ? AFortAthenaMutator_GG::GetCurrent(World) : nullptr)
    {
        GunGame->FortGameModeAthena_GetInventoryOverride(bInitialSpawn, NewPlayer);
    }
    // 15.50's Bodyguard: the items of the player's role.
    if (AFortAthenaMutator_Bodyguard* const Bodyguard = PlayerController ? AFortAthenaMutator_Bodyguard::GetCurrent(World) : nullptr)
    {
        Bodyguard->FortGameModeAthena_GetInventoryOverride(NewPlayer);
    }
    AFortAthenaMutator_Wax* const Wax = AFortAthenaMutator_Wax::GetCurrent(World);
    // 15.30's Mando's Bounty lost its answer.
    if (Wax && PlayerController && AFortAthenaMutator_Wax::IsPlayerSetupStripped())
    {
        Wax->FortGameModeAthena_GetInventoryOverride(bInitialSpawn, NewPlayer);
    }
    const bool bWax = Wax != nullptr;
    if (!PlayerController || !AFortGameModeZone::HasGetStartingItems() || !(bWax || AFortAthenaMutator_InventoryOverride::HasActiveLoadouts(GameState)))
    {
        return;
    }
    TStructArray<FItemAndCount> Items;
    // Core's: bInitialSpawn true at the aircraft's exit, the match's first spawn after the warmup. 14.10's Marvel Takeover and
    // Standoff give their powers with IntialSpawn alone and have no pickaxe (bRequirePickaxeInStartingInventory), so without
    // them a player on the warmup island held nothing but the building pieces: best guess, that spawn is an initial one too, as
    // Marvel Knockout's. Boarding takes them away (RemoveAllInventoryItems), and the aircraft's exit gives them again.
    const AFortAthenaMutator_InventoryOverride* const Loadouts = AFortAthenaMutator_InventoryOverride::GetActiveLoadoutMutator(GameState);
    const bool bWarmupPowers = !bInitialSpawn && GameState && GameState->GamePhase == EAthenaGamePhase::GetWarmup() && Loadouts && Loadouts->GivesPowers();
    GameMode->GetStartingItems(Items, bInitialSpawn || bWarmupPowers, NewPlayer);
    PlayerController->GiveStartingItems(Items);
    if (!bInitialSpawn)
    {
        AFortAthenaMutator_Cobalt::ClearClientPowerCancelTag(PlayerController);
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s takes the playlist's %s with its new pawn (%d starting items%s)"), *NewPlayer->GetName(), bWax ? L"tokens and lives" : L"loadout",
        Items.Num(), bInitialSpawn ? L", leaving the aircraft" : L"");
    Items.Empty();
#endif
}

void AFortGameModeAthena::ModifyDeathReport(APlayerController* Player, FFortPlayerDeathReport& DeathReport)
{
#if WITH_SERVER_CODE
    // 1.9.1 and 1.10 keep only the Cast<AFortGameModeAthena> of AFortPlayerControllerAthena::PrepareDeathReport's call
    // (1.10 0x449F80, 1.9.1 0x431090: a jump to AFortGameModeAthena::StaticClass after AFortPlayerControllerZone's
    // report). The report's killer is the death's instigating controller (1.10 0x8DB450), and a fall or the storm has
    // none: falling damage is the game state's environment damage (AFortPawn 0x81E980, FallingDamageTemplateGE through
    // 0x2A4840, "EnvironmentDamage"). The elimination screen takes the eliminator's banner from KillerPlayerState only
    // (EliminatedOverlay's SetBannerForKiller; its PlayerRankEmblem doesn't bind to the local player) and, with no
    // killer pawn, says "YOU ELIMINATED YOURSELF" with the player's own name (ProcessDeathReport), so it showed the
    // empty emblem (#173). A player nobody eliminated is their own eliminator, as the death handler has it for DeathInfo
    // (1.8 0x43BAFE: FinisherOrDowner is the player's own state); KillerPawn stays empty, so the death camera turns to
    // nobody and the screen still reads "YOU ELIMINATED YOURSELF".
    if (Player && !DeathReport.KillerPlayerState)
    {
        DeathReport.KillerPlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState)));
    }
#endif
}

namespace
{
    // A player of the match, kept after they leave it: a team's place comes when its last player is out, by which time
    // the others may have gone back to the lobby.
    struct FMatchPlayer
    {
        uint8_t Team = 0;
        int32_t Kills = 0;
        // Of those, the player bots they eliminated (CoreV2 #233): the backend leaves them out of the kill challenges
        // when the admin panel says bot eliminations don't count for quests.
        int32_t BotKills = 0;
        int32_t PlayersOutlived = -1;
        int32_t SecondsAlive = 0;
        int32_t Place = 0;
        // Who eliminated the player (their account id), on a build whose server doesn't count kills (1.8): empty while
        // the player is alive or was out by the storm or a fall.
        FString EliminatedBy;
        // The player's last death that kept them in the match, as their player state stored it: one on the warmup island
        // (6.30's island hurts, #452), or one the playlist brought them back from (Team Rumble, Playground). It isn't an
        // elimination out of the match, so its eliminator isn't taken while the stored death is still that one.
        bool bStayingDeath = false;
        AFortPlayerStateAthena* StayingDeathEliminator = nullptr;
        FVector StayingDeathLocation;
        // The other teams' players they eliminated who came back or had left (NoteRespawnDeath, NoteEliminatedAgain), one
        // at each elimination. EliminatedBy has only a player's last one, which took them out.
        int32_t RespawnKills = 0;
        // 8.50's Endgame: "hero" or "villain" (the Chitauri and Thanos), for the backend's win challenges of each side
        // (win_athena_ashton_side_a, Athena.LTM.Ashton.Hero; _side_b, Athena.LTM.Ashton.Villain). Empty in other modes.
        const wchar_t* Side = nullptr;
        // 11.00: the XP the match's XP events gave (the XP component's TotalXpEarned, Epic's EndBattleRoyaleGame
        // TotalXPAccum) and its accolades (PlayerAccolades, EndBattleRoyaleGame's Medals) as the report's JSON; -1 and
        // empty on builds without them.
        int32_t AccoladeXp = -1;
        // The Supercharged XP those events took (EndBattleRoyaleGame's RestedXPAccum); -1 where the XP component has none.
        int32_t RestedXPAccum = -1;
        FString Accolades;
        // The player's AthenaRank event went (AFortGameModeAthena::SendRankStatEvent), once their place was known.
        bool bRankSent = false;
        // What a placement challenge can ask of the player besides the place (PlacementSourceTags), as they were placed or,
        // if they were out before, as they died; the backend holds it against the source tags of the placement rows.
        FGameplayTagContainer SourceTags;
        // 11.00+: their match ended while they were in it (NotePlayerOut).
        bool bOut = false;
        // They left the match alive as the last of their team, so leaving gave them their place (K2_OnLogout).
        bool bLeftAsLast = false;
        bool bReported = false;
    };

    struct FMatchResults
    {
        FWeakObjectPtr GameMode;
        TMap<FString, FMatchPlayer> Players;
        // Whether the backend should count a place 1 as the win: the build doesn't report its winners itself.
        bool bCountWins = false;
        // The match's own id, new for each match, so the backend pays its V-Bucks rewards once (Core-Backend #100).
        FString MatchId;
    };
}

// The player state's account id, or empty for a bot: from 12.21 a Phoebe bot's UniqueId is its name row's account id
// (BotsUniqueIDUseValidAccountID, CoreV2 #1129), so bots are told apart by bIsABot.
static FString AccountIdOf(const APlayerState* PlayerState)
{
    if (!PlayerState || PlayerState->bIsABot)
    {
        return FString();
    }
    const FString Id = PlayerState->UniqueId.ToString();
    return BackendRequest::IsAccountId(Id) ? Id : FString();
}

// The end-of-match rewards of the players just reported who are still here, from the backend's answer to the report
// ({results: [{accountId, ...}]}, one object per player it gave something): each player's own object, or none.
static void SendMatchRewards(AFortGameModeAthena* GameMode, const TArray<FString>& Reported, const FString& Answer)
{
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    const FString AccountKey = TEXT("{\"accountId\":\"");
    for (APlayerState* PlayerState : GameState->PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        const FString AccountId = AthenaState ? AthenaState->UniqueId.ToString() : FString();
        AFortPlayerController* Controller = AthenaState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(AthenaState->GetOwner())) : nullptr;
        if (!Controller || !Reported.Contains(AccountId))
        {
            continue;
        }
        const int32_t Start = Answer.Find(*(AccountKey + AccountId + TEXT("\"")), ESearchCase::CaseSensitive);
        const int32_t Next = Start < 0 ? -1 : Answer.Find(*AccountKey, ESearchCase::CaseSensitive, ESearchDir::FromStart, Start + AccountKey.Len());
        Controller->SendEndBattleRoyaleMatchForPlayer(Start < 0 ? FString() : Next < 0 ? Answer.Mid(Start) : Answer.Mid(Start, Next - Start));
    }
}

// 6.10's in-game tournaments (CoreV2 #418): a tournament's game server reported each team's match once its placement
// was final (FortMcpUtils' ReportTournamentStatsUrl, an FMcpTournamentStats of the team's account ids, eliminations
// and final placement) and told its players so (AFortPlayerStateAthena::ClientNotifyTournamentStatsFinal), whose
// clients then tell their party to ask for the event window's history again. Both callers are compiled out of the
// client builds. Core's report is battleroyale/recordresults, which Core-Backend scores for the event a Showdown
// playlist's match plays in (tournaments/showdown.js; the matchmaking assignment names no tournament, so the server
// has none to put in Epic's report): once it has the reported players' match, each still here is told.
static void NotifyTournamentStatsFinal(AFortGameModeAthena* GameMode, const TArray<FString>& Reported)
{
    if (!AFortPlayerStateAthena::FindStaticFunction_ClientNotifyTournamentStatsFinal())
    {
        return;
    }
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || !Playlist->IsShowdownPlaylist())
    {
        return;
    }
    int32_t Told = 0;
    for (APlayerState* PlayerState : GameState->PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        const FString AccountId = AthenaState ? AthenaState->UniqueId.ToString() : FString();
        if (AthenaState && Cast<AFortPlayerController>(reinterpret_cast<UObject*>(AthenaState->GetOwner())) && Reported.Contains(AccountId))
        {
            AthenaState->ClientNotifyTournamentStatsFinal();
            ++Told;
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Tournament: %d reported players' stats are final in %s, %d told (ClientNotifyTournamentStatsFinal)"), Reported.Num(),
        *Playlist->PlaylistNameText(), Told);
}

// A match report the backend didn't take is kept and sent again: the server reports each player once, so with the backend
// down (it restarts, its PC is busy) the match's stats, XP and wins were gone. Epic's server sent each player's athena
// profile the command EndBattleRoyaleGame, which has no caller left; how it was sent again wasn't found in the 21.40 PDB.
// The report may already count when its answer was only late or lost: it is sent again then only to a backend that counts a
// player's match once (its warmup answer's resultsOnce).
// A player's catches and challenge progress are MCP commands of their own (SendPlayerProgress, KeepPlayerProgress) and go
// the same way, to a backend that counts those once (progressOnce).
static const TCHAR* const MatchResultsUrl = TEXT("/fortnite/api/game/v2/battleroyale/recordresults");

namespace
{
    struct FMatchReport
    {
        FString What;
        FString Url = MatchResultsUrl;
        FString Body;
        // The accounts it reports and their match, to tell the players still here.
        TArray<FString> Reported;
        FWeakObjectPtr GameMode;
        // The report's file, for the server's next start, from its sending until its answer (to a backend that counts it once,
        // else only once it is kept), and when it was made. The file stays open while this server has the report: no other
        // server can open it, and it is free again once this process ends, however it does.
        FString Path;
        HANDLE File = INVALID_HANDLE_VALUE;
        FDateTime Made;

        bool IsResults() const { return Url.Equals(MatchResultsUrl); }
    };
}

// The reports to send again, oldest first.
static TArray<TSharedPtr<FMatchReport, ESPMode::ThreadSafe>> KeptMatchReports;
static FTimerHandle KeptMatchReportsTimer;
static FWeakObjectPtr KeptMatchReportsWorld;
static int32_t KeptMatchReportsFailures = 0;
static bool bSendingKeptMatchReport = false;
static bool bBackendCountsResultsOnce = false;
static bool bBackendCountsProgressOnce = false;
static constexpr float KeptMatchReportDelays[] = { 5.0f, 10.0f, 20.0f, 40.0f, 60.0f };
// Core-Backend remembers a counted match for a day (stats/store.js rememberedMatchMs): well within it.
static constexpr double KeptMatchReportHours = 12.0;

static bool IsMatchReportTooOld(const FMatchReport& Report)
{
    return FDateTime::UtcNow().SecondsSince(Report.Made) >= KeptMatchReportHours * 3600.0;
}

static void SendMatchReport(const TSharedPtr<FMatchReport, ESPMode::ThreadSafe>& Report, bool bKept);
static UWorld* MatchReportsWorld();

// MatchReports in Core.dll's folder, kept between the server's launches.
static FString MatchReportsDirectory()
{
    const FString Directory = FPlatformProcess::GetModulesDirectory();
    return Directory.IsEmpty() ? FString() : Directory + L"MatchReports\\";
}

// The file is the backend's address, a line break and the report (UTF-8), with its URL's line between them when it isn't
// the match's results: <UTC ticks made>-<process id>-<number>.report.
static void SaveMatchReport(FMatchReport& Report)
{
    static int32_t NumSaved = 0;
    static bool bWarned = false;
    const FString Directory = MatchReportsDirectory();
    if (Directory.IsEmpty() || Report.File != INVALID_HANDLE_VALUE)
    {
        return;
    }
    CreateDirectoryW(*Directory, nullptr);
    Report.Path = Directory + FString::Printf(TEXT("%lld-%u-%d.report"), static_cast<long long>(Report.Made.GetTicks()), GetCurrentProcessId(), ++NumSaved);
    Report.File = CreateFileW(*Report.Path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    const FString Text = FString(Configuration::Get().Backend.c_str()) + L"\n" + (Report.IsResults() ? FString() : Report.Url + L"\n") + Report.Body;
    const FTCHARToUTF8 Utf8(*Text, Text.Len());
    const DWORD Size = static_cast<DWORD>(Utf8.Length());
    DWORD Written = 0;
    if (Report.File == INVALID_HANDLE_VALUE || !WriteFile(Report.File, Utf8.Get(), Size, &Written, nullptr) || Written != Size)
    {
        const DWORD Error = GetLastError();
        UE_CLOG(!bWarned, LogFortGameModeAthena, Warning, TEXT("%s: can't save %s (error %u), so reports are lost if the server closes before the backend has them"), *Report.What, *Report.Path, Error);
        bWarned = true;
    }
}

static void DeleteMatchReport(FMatchReport& Report)
{
    if (Report.File != INVALID_HANDLE_VALUE)
    {
        CloseHandle(Report.File);
        Report.File = INVALID_HANDLE_VALUE;
        DeleteFileW(*Report.Path);
    }
}

// The reports a server that has closed left behind, for this backend.
static void LoadKeptMatchReports()
{
    static bool bLoaded = false;
    const FString Directory = MatchReportsDirectory();
    if (bLoaded || Directory.IsEmpty())
    {
        return;
    }
    bLoaded = true;
    const FString Start = FString(Configuration::Get().Backend.c_str()) + L"\n";
    WIN32_FIND_DATAW Found;
    const HANDLE Search = FindFirstFileW(*(Directory + L"*.report"), &Found);
    for (bool bMore = Search != INVALID_HANDLE_VALUE; bMore; bMore = FindNextFileW(Search, &Found))
    {
        const TSharedPtr<FMatchReport, ESPMode::ThreadSafe> Report = MakeShared<FMatchReport, ESPMode::ThreadSafe>();
        Report->Path = Directory + Found.cFileName;
        Report->Made.Ticks = _wcstoi64(Found.cFileName, nullptr, 10);
        // Fails while another server on this PC has it.
        Report->File = CreateFileW(*Report->Path, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (Report->File == INVALID_HANDLE_VALUE)
        {
            continue;
        }
        if (IsMatchReportTooOld(*Report))
        {
            DeleteMatchReport(*Report);
            continue;
        }
        TArray<uint8_t> Bytes;
        const DWORD Size = GetFileSize(Report->File, nullptr);
        DWORD Got = 0;
        FString Text;
        if (Size > 0 && Size <= 4 * 1024 * 1024)
        {
            Bytes.AddZeroed(static_cast<int32_t>(Size) + 1);
            if (ReadFile(Report->File, Bytes.GetData(), Size, &Got, nullptr) && Got == Size)
            {
                Text = FString(FUTF8ToTCHAR(reinterpret_cast<const char*>(Bytes.GetData()), static_cast<int32_t>(Size)).Get());
            }
        }
        if (!Text.StartsWith(*Start))
        {
            // Another backend's: left for a server that uses it.
            CloseHandle(Report->File);
            continue;
        }
        Report->What = TEXT("Battle Royale results of a match before this server's start");
        Report->Body = Text.Mid(Start.Len());
        const int32_t UrlEnd = Report->Body.StartsWith(L"/") ? Report->Body.Find(L"\n", ESearchCase::CaseSensitive) : INDEX_NONE;
        if (UrlEnd != INDEX_NONE)
        {
            Report->What = TEXT("A player's progress in a match before this server's start");
            Report->Url = Report->Body.Left(UrlEnd);
            Report->Body = Report->Body.Mid(UrlEnd + 1);
        }
        int32_t At = 0;
        while (At < KeptMatchReports.Num() && KeptMatchReports[At]->Made.GetTicks() <= Report->Made.GetTicks())
        {
            ++At;
        }
        KeptMatchReports.Insert(Report, At);
    }
    if (Search != INVALID_HANDLE_VALUE)
    {
        FindClose(Search);
    }
    if (KeptMatchReports.Num() > 0)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale results: %d reports of matches before this server's start are sent again"), KeptMatchReports.Num());
    }
}

static void SendKeptMatchReports()
{
    if (!bSendingKeptMatchReport && KeptMatchReports.Num() > 0)
    {
        bSendingKeptMatchReport = true;
        SendMatchReport(KeptMatchReports[0], true);
    }
}

// The next try, on the timers of the world playing now (the game instance's from the builds that have it there). A world
// change starts it anew (StartMatchResults).
static void SetKeptMatchReportsTimer(UWorld* World)
{
    if (World && KeptMatchReports.Num() > 0)
    {
        if (KeptMatchReportsWorld.Get() != reinterpret_cast<UObject*>(World))
        {
            // Another world's timers may give the old handle to a timer of their own.
            KeptMatchReportsTimer = FTimerHandle();
            KeptMatchReportsWorld = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
        }
        const float Delay = KeptMatchReportDelays[FMath::Min<int32_t>(KeptMatchReportsFailures, static_cast<int32_t>(_countof(KeptMatchReportDelays)) - 1)];
        World->GetTimerManager().SetTimer(KeptMatchReportsTimer, FTimerDelegate::CreateLambda([]() { SendKeptMatchReports(); }), Delay, false);
    }
}

static void KeepMatchReport(const TSharedPtr<FMatchReport, ESPMode::ThreadSafe>& Report)
{
    SaveMatchReport(*Report);
    KeptMatchReports.Add(Report);
    // With others kept before it, their timer or answer brings the next try.
    if (KeptMatchReports.Num() == 1)
    {
        KeptMatchReportsFailures = 0;
        SetKeptMatchReportsTimer(MatchReportsWorld());
    }
}

// On the game thread.
static void MatchReportAnswered(const TSharedPtr<FMatchReport, ESPMode::ThreadSafe>& Report, bool bKept, uint32_t Status, bool bSent, const FString& Answer)
{
    AFortGameModeAthena* const GameMode = static_cast<AFortGameModeAthena*>(Report->GameMode.Get());
    const bool bRecorded = Status == 200;
    const bool bCountsOnce = Report->IsResults() ? bBackendCountsResultsOnce : bBackendCountsProgressOnce;
    const bool bAgain = !bRecorded && (!bSent || (bCountsOnce && (Status == 0 || Status >= 500)));
    if (!bKept && Report->IsResults())
    {
        // The players' end-of-match screens don't wait for a backend that is away.
        SendMatchRewards(GameMode, Report->Reported, bRecorded ? Answer : FString());
    }
    if (bRecorded && Report->IsResults())
    {
        NotifyTournamentStatsFinal(GameMode, Report->Reported);
    }
    if (bKept)
    {
        bSendingKeptMatchReport = false;
        KeptMatchReports.RemoveSingle(Report);
        if (!bAgain || IsMatchReportTooOld(*Report))
        {
            DeleteMatchReport(*Report);
            UE_LOG(LogFortGameModeAthena, Log, TEXT("%s: %s, %d still kept"), *Report->What, bRecorded ? L"sent, the backend is back" : L"given up", KeptMatchReports.Num());
            KeptMatchReportsFailures = 0;
            SendKeptMatchReports();
            return;
        }
        // One the backend can't take doesn't hold up the others.
        KeptMatchReports.Insert(Report, bSent ? KeptMatchReports.Num() : 0);
        ++KeptMatchReportsFailures;
    }
    else if (bAgain)
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("%s: the backend didn't take them (HTTP %u), so they are kept and sent again"), *Report->What, Status);
        KeepMatchReport(Report);
        return;
    }
    else
    {
        DeleteMatchReport(*Report);
        if (bRecorded)
        {
            // The backend is there: no need to wait for the timer.
            SendKeptMatchReports();
        }
        return;
    }
    SetKeptMatchReportsTimer(MatchReportsWorld());
}

static void SendMatchReport(const TSharedPtr<FMatchReport, ESPMode::ThreadSafe>& Report, bool bKept)
{
    if (!bKept)
    {
        Report->Made = FDateTime::UtcNow();
        // A server closed before the answer leaves the file to its next start, which sends the report again: only to a
        // backend that counts it once, as it may have it already.
        if (Report->IsResults() ? bBackendCountsResultsOnce : bBackendCountsProgressOnce)
        {
            SaveMatchReport(*Report);
        }
    }
    FString Body = Report->Body;
    if (Report->Url.Contains(L"/UpdateQuests?"))
    {
        // The game's own UpdateQuests had no id to know this one by: the backend looks for the same progress at the time it
        // was sent.
        const int32_t SentSecondsAgo = FMath::Max(static_cast<int32_t>(FDateTime::UtcNow().SecondsSince(Report->Made)), 0);
        Body = Body.Left(Body.Len() - 1) + FString::Printf(TEXT(",\"sentSecondsAgo\":%d}"), SentSecondsAgo);
    }
    BackendRequest::PostReport(Report->What, Report->Url, Body, FFortMcpConfig::DedicatedServerClientId,
        FFortMcpConfig::DedicatedServerClientSecret, [Report, bKept](uint32_t Status, bool bSent, const FString& Answer)
    {
        GameThread::Enqueue([Report, bKept, Status, bSent, Answer]() { MatchReportAnswered(Report, bKept, Status, bSent, Answer); });
    });
}

void AFortGameModeAthena::SendPlayerProgress(const FString& What, const FString& Url, const FString& Body)
{
    const TSharedPtr<FMatchReport, ESPMode::ThreadSafe> Report = MakeShared<FMatchReport, ESPMode::ThreadSafe>();
    Report->What = What;
    Report->Url = Url;
    Report->Body = Body;
    SendMatchReport(Report, false);
}

bool AFortGameModeAthena::KeepPlayerProgress(const FString& What, const FString& Url, const FString& Body, const FDateTime& Sent)
{
    if (!bBackendCountsProgressOnce)
    {
        return false;
    }
    const TSharedPtr<FMatchReport, ESPMode::ThreadSafe> Report = MakeShared<FMatchReport, ESPMode::ThreadSafe>();
    Report->What = What;
    Report->Url = Url;
    Report->Body = Body;
    Report->Made = Sent;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("%s: no answer from the backend was heard, so it is kept and sent again"), *What);
    KeepMatchReport(Report);
    return true;
}

// Whether the death the player state holds is still the one NoteWarmupDeath or NoteRespawnDeath saw (same eliminator,
// same place).
static bool IsStayingDeath(const FMatchPlayer& Player, AFortPlayerStateAthena* AthenaState)
{
    if (!Player.bStayingDeath || AthenaState->GetEliminator() != Player.StayingDeathEliminator)
    {
        return false;
    }
    if (!FDeathInfo::HasDeathLocation())
    {
        return true;
    }
    const FVector Location = static_cast<FVector>(AthenaState->DeathInfo.DeathLocation);
    return Location.X == Player.StayingDeathLocation.X && Location.Y == Player.StayingDeathLocation.Y && Location.Z == Player.StayingDeathLocation.Z;
}

// The player's stored death is one they stay in the match after.
static void NoteStayingDeath(FMatchPlayer& Player, AFortPlayerStateAthena* AthenaState)
{
    Player.bStayingDeath = true;
    Player.StayingDeathEliminator = AthenaState->GetEliminator();
    Player.StayingDeathLocation = FDeathInfo::HasDeathLocation() ? static_cast<FVector>(AthenaState->DeathInfo.DeathLocation) : FVector(0.0f, 0.0f, 0.0f);
}

// A player of the match as their player state has them now (none for a bot, which has no account): their team,
// time alive, place and, where the server doesn't count kills, who eliminated them.
static FMatchPlayer* UpdateMatchPlayer(FMatchResults& Results, AFortPlayerStateAthena* AthenaState)
{
    const FString AccountId = AccountIdOf(AthenaState);
    if (AccountId.IsEmpty())
    {
        return nullptr;
    }
    FMatchPlayer& Player = Results.Players.FindOrAdd(AccountId);
    if (Player.bReported)
    {
        return nullptr;
    }
    Player.Team = AthenaState->TeamIndex;
    if (const AFortAthenaMutator_Ashton* Ashton = AFortAthenaMutator_Ashton::GetCurrent(AthenaState->GetWorld()))
    {
        Player.Side = Ashton->IsVillain(AthenaState) ? L"villain" : L"hero";
    }
    Player.SecondsAlive = AthenaState->SecondsAlive;
    if (Natives::AFortPlayerStateAthena_PlayersOutlived > 0)
    {
        Player.PlayersOutlived = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(AthenaState) + Natives::AFortPlayerStateAthena_PlayersOutlived);
    }
    Player.Place = FMath::Max<int32_t>(AthenaState->Place, 0);
    if (!AFortPlayerStateAthena::CountsKills() && Player.EliminatedBy.IsEmpty() && !IsStayingDeath(Player, AthenaState))
    {
        AFortPlayerStateAthena* Eliminator = AthenaState->GetEliminator();
        const FString EliminatorId = Eliminator && Eliminator != AthenaState ? AccountIdOf(Eliminator) : FString();
        if (!EliminatorId.IsEmpty())
        {
            Player.EliminatedBy = EliminatorId;
        }
    }
    return &Player;
}

// An accolade earned Count times, as the report has it.
static FString AccoladeJson(UFortAccoladeItemDefinition* Definition, const FString& TemplateId, int32_t Count)
{
    // A once-a-day accolade (bOnlyAllowOncePerDay) carries its XP each time, so the backend, which holds the day's
    // punch card, can leave out one the account already has today.
    const bool bOncePerDay = Definition && UFortAccoladeItemDefinition::HasOnlyAllowOncePerDay() && Definition->bOnlyAllowOncePerDay;
    // 12.20+: the XP it gives other tracks, by type (Spy Games' faction XP: the MCP adds it to the PlayerTech item whose
    // definition's SecondaryXpSource is the type, as EndBattleRoyaleGame did with the match's accolades).
    FString SecondaryXp;
    if (Definition && UFortAccoladeItemDefinition::HasSecondaryXpValues())
    {
        TStructArray<FAccoladeSecondaryXpType>& Values = Definition->SecondaryXpValues;
        for (int32_t ValueIndex = 0; ValueIndex < Values.Num(); ++ValueIndex)
        {
            FAccoladeSecondaryXpType& Value = Values[ValueIndex];
            const FGameplayTag Type = Value.Type;
            const FScalableFloat& Amount = Value.XpAmount;
            const int32_t Xp = FMath::Max(static_cast<int32_t>(Amount.GetValueAtLevel(0.0f)), 0);
            if (Type.IsValid() && Xp > 0)
            {
                SecondaryXp += FString::Printf(TEXT("%s{\"type\":\"%s\",\"xp\":%d}"), SecondaryXp.IsEmpty() ? TEXT("") : TEXT(","), *Type.TagName.ToString(), Xp);
            }
        }
    }
    return FString::Printf(TEXT("{\"templateId\":\"%s\",\"count\":%d,\"medal\":%s%s%s}"), *TemplateId, Count,
        Definition && Definition->GetAccoladeType() == EFortAccoladeType::GetMedal() ? TEXT("true") : TEXT("false"),
        bOncePerDay ? *FString::Printf(TEXT(",\"oncePerDay\":true,\"xp\":%d"), FMath::Max(Definition->GetAccoladeXpValue(), 0)) : TEXT(""),
        SecondaryXp.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(",\"secondaryXp\":[%s]"), *SecondaryXp));
}

// 11.00: the player's XP events in the match from their XP component (FortPlayerControllerAthenaXPComponent.h), while
// their controller is here: each accolade's template id, count and whether it is a medal (EFortAccoladeType::Medal,
// which punches the daily punch card).
static void UpdateMatchAccolades(FMatchPlayer& Player, AFortPlayerStateAthena* AthenaState)
{
    AFortPlayerControllerAthena* Controller = UFortPlayerControllerAthenaXPComponent::IsAvailable()
        ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner())) : nullptr;
    UFortPlayerControllerAthenaXPComponent* XPComponent = Controller ? static_cast<UFortPlayerControllerAthenaXPComponent*>(Controller->XPComponent) : nullptr;
    if (!XPComponent)
    {
        return;
    }
    // Without the Supercharged XP the events took (EndBattleRoyaleGame's TotalXPAccum less RestedXPAccum), which goes
    // beside it: the backend takes it from the athena profile's rested_xp. It can't tell it from the total, since an
    // accolade tagged Accolade.Metadata.NoRestedXPContribution takes none.
    Player.AccoladeXp = FMath::Max<int32_t>(XPComponent->TotalXpEarned - XPComponent->GetRestedXPAccum(), 0);
    Player.RestedXPAccum = XPComponent->HasRestedXPMultiplier() ? XPComponent->GetRestedXPAccum() : -1;
    Player.Accolades = FString();
    TStructArray<FAthenaAccolades>& Accolades = XPComponent->PlayerAccolades;
    for (int32_t Index = 0; Index < Accolades.Num(); ++Index)
    {
        FAthenaAccolades& Accolade = Accolades[Index];
        FString TemplateId;
        const FString& AccoladeTemplateId = Accolade.TemplateId;
        for (int32_t CharIndex = 0; CharIndex < AccoladeTemplateId.Len(); ++CharIndex)
        {
            const wchar_t Character = AccoladeTemplateId[CharIndex];
            if (FChar::IsAlnum(Character) || Character == L'_' || Character == L':' || Character == L'.' || Character == L'-')
            {
                TemplateId.AppendChar(Character);
            }
        }
        UFortAccoladeItemDefinition* Definition = Accolade.AccoladeDef;
        if (TemplateId.IsEmpty() || Accolade.Count <= 0)
        {
            continue;
        }
        Player.Accolades += (Player.Accolades.IsEmpty() ? TEXT("") : TEXT(",")) + AccoladeJson(Definition, TemplateId, Accolade.Count);
    }
}

// The player's source tags the placement challenges ask for: the outfit's (Cosmetics.QuestsMetaData.*: 14.00's "win as
// Doctor Doom"), a quest ability's (Granted.Athena.Quest.*: 12.60's "after landing at Dirty Docks"), Quest.Metadata.* and
// the thanked bus driver (9.30's "thank the Bus Driver and finish top 20").
// The quest manager's hold the outfit's while the pawn lives: AddCosmeticGameplayTagsToAbilityComponent (14.00 0x2940B70)
// gives them with the loadout, and the death takes them off (0x296E5E0) after OnPawnDied (0x29977D0). With the outfit's
// other Cosmetics tags, by which the backend knows that the outfit was read. Only the thanks on a build without those quest tags.
static FGameplayTagContainer PlacementSourceTags(AFortPlayerControllerAthena* Controller, AFortPawn* Pawn)
{
    FGameplayTagContainer Tags;
#if WITH_SERVER_CODE
    if (!Controller)
    {
        return Tags;
    }
    // As SendRankStatEvent's: the player state keeps it for the whole match.
    const FGameplayTag ThankedBusDriver{ FName(L"Gameplay.Action.Player.ThankBusDriver", FNAME_Find) };
    AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
    if (!ThankedBusDriver.TagName.IsNone() && PlayerState && AFortPlayerStateAthena::HasThankedBusDriver() && PlayerState->bThankedBusDriver)
    {
        Tags.AddTag(ThankedBusDriver);
    }
    if (FName(L"Cosmetics.QuestsMetaData", FNAME_Find).IsNone())
    {
        return Tags;
    }
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    UFortRegisteredPlayerInfo* const PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(reinterpret_cast<AFortPlayerController*>(Controller)->MyPlayerInfo);
    if (UFortQuestManager* const QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr)
    {
        QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    }
    AFortPlayerPawnAthena* const PlayerPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Pawn));
    FFortAthenaLoadout* const Loadout = PlayerPawn && PlayerPawn->HasCustomizationLoadout() ? PlayerPawn->GetCosmeticLoadout() : nullptr;
    if (UAthenaCharacterItemDefinition* const Character = Loadout ? static_cast<UAthenaCharacterItemDefinition*>(Loadout->Character) : nullptr)
    {
        SourceTags.AppendTags(reinterpret_cast<UFortItemDefinition*>(Character)->GameplayTags);
    }
    for (const FGameplayTag& Tag : SourceTags.GameplayTags)
    {
        const FString Name = Tag.TagName.ToString();
        if (Name.StartsWith(TEXT("Cosmetics.")) || Name.StartsWith(TEXT("Granted.Athena.Quest.")) || Name.StartsWith(TEXT("Quest.Metadata.")))
        {
            Tags.AddTag(Tag);
        }
    }
#endif
    return Tags;
}

// The tags' names as the elements of a JSON array.
static FString TagsJson(const FGameplayTagContainer& Tags)
{
    FString Json;
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        const FString Name = Tag.TagName.ToString();
        bool bPlain = !Name.IsEmpty() && Name != TEXT("None");
        for (int32_t Index = 0; bPlain && Index < Name.Len(); ++Index)
        {
            bPlain = FChar::IsAlnum(Name[Index]) || Name[Index] == L'.' || Name[Index] == L'_' || Name[Index] == L'-';
        }
        if (bPlain)
        {
            Json += FString::Printf(TEXT("%s\"%s\""), Json.IsEmpty() ? TEXT("") : TEXT(","), *Name);
        }
    }
    return Json;
}

// The match's quest context as a JSON array of tag names: the game mode's GameContextTags, which every stat event of the
// match carries, with the playlist-id tag the events add (UFortQuestManager::SendStatEventWithTagsHK). Core-Backend counts
// the objectives Core leaves to the results (IsCountedFromResults: placement, eliminations) against them, as the server's
// own matcher would. The id alone can't tell it: 12.21's Operation: Dropzone (Playlist_Rumble_Op, Athena.Playlist.Spygames:
// win_match_operation, eliminate_players_operation) and Team Rumble's Playlist_Respawn_24 are both 280 (#1079). None for a
// playlist that ignores the default quests (its context has every team size's tag, and its events count nothing), whose
// report the backend keeps reading by its id.
static FString MatchContextTagsJson(AFortGameModeAthena* GameMode)
{
    if (!AFortGameMode::HasGameContextTags())
    {
        return FString();
    }
    FGameplayTagContainer Context = static_cast<FGameplayTagContainer&>(GameMode->GameContextTags);
    UWorld* World = GameMode->GetWorld();
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (Playlist && UFortPlaylistAthena::HasIgnoreDefaultQuests() && Playlist->bIgnoreDefaultQuests)
    {
        return FString();
    }
    GameMode->AddPlaylistContextTag(Context);
    return TagsJson(Context);
}

// Whether the player is still on the server: their controller owns their player state. A leaver's state goes with them, or
// stays with the AFortDisconnectedAIController that has their pawn (13.00 0x1DE0360) without being owned by a player.
static bool IsPlayerHere(AGameStateBase* GameState, const FString& AccountId)
{
    for (APlayerState* PlayerState : GameState->PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (AthenaState && AccountIdOf(AthenaState) == AccountId)
        {
            AFortPlayerControllerAthena* Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner()));
            if (Controller && !Controller->IsDisconnecting())
            {
                return true;
            }
        }
    }
    return false;
}

// The match's playlist for the warmup report (Core-Backend #352: the panel's player bots by game mode) and the match's results
// (14.10's Playlist_Hightower has Playlist_Respawn_24's id, 280, so only the name tells them apart): the game mode's
// CurrentPlaylistId, the MCP id its match was assigned, and its CurrentPlaylistName where the build reflects one
// (5.30's assignment names the playlist and leaves the id 0). Only a name's own characters go in the JSON.
static FString ReportedPlaylist(AFortGameModeAthena* GameMode)
{
    const int32_t PlaylistId = GameMode ? static_cast<int32_t>(GameMode->CurrentPlaylistId) : 0;
    FString Name;
    if (GameMode && AFortGameMode::HasCurrentPlaylistName())
    {
        const FName PlaylistName = GameMode->CurrentPlaylistName;
        if (!PlaylistName.IsNone())
        {
            const FString Text = PlaylistName.ToString();
            for (int32_t Index = 0; Index < Text.Len(); ++Index)
            {
                const wchar_t Char = Text[Index];
                if ((Char < 0x80 && FChar::IsAlnum(Char)) || Char == L'_' || Char == L'-' || Char == L'.')
                {
                    Name.AppendChar(Char);
                }
            }
        }
    }
    return FString::Printf(TEXT(",\"playlistId\":%d%s"), FMath::Max(PlaylistId, 0), Name.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(",\"playlistName\":\"%s\""), *Name));
}

// Brings the players up to date from their player states and reports those whose team has a place.
static void CheckMatchResults(AFortGameModeAthena* GameMode, FMatchResults& Results)
{
    UWorld* World = GameMode->GetWorld();
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }

    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        UpdateMatchPlayer(Results, Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState)));
    }

    // The kills, final by the time the player's team has a place. On 1.8 they are the other teams' players the
    // player eliminated, as 1.7.2's death handler counts them, kept in KillScore for the game's own use 🟡 (the HUD
    // and scoreboard weren't looked at).
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        const FString AccountId = AccountIdOf(AthenaState);
        FMatchPlayer* const Found = !AccountId.IsEmpty() ? Results.Players.Find(AccountId) : nullptr;
        if (!Found || Found->bReported)
        {
            continue;
        }
        FMatchPlayer& Player = *Found;
        if (!AFortPlayerStateAthena::CountsKills())
        {
            // With the eliminations of players who came back (a respawn playlist's), which EliminatedBy doesn't have.
            int32_t Kills = Player.RespawnKills;
            for (const auto& [OtherId, Other] : Results.Players)
            {
                Kills += Other.EliminatedBy == AccountId && Other.Team != Player.Team ? 1 : 0;
            }
            // With the kills the player's "cheat killscore" added (Core-Backend #145), and the player bots they
            // eliminated (CoreV2 #233; bots have no account, so they aren't among the match's players here).
            AthenaState->SetKillScore(FMath::Max(Kills + UFortCheatManager::KillScoreOffset(AthenaState) + FCoreAthenaBotManager::BotKillsOf(AthenaState), 0));
        }
        Player.Kills = AthenaState->GetKills();
        Player.BotKills = FMath::Min(FCoreAthenaBotManager::BotKillsOf(AthenaState), FMath::Max(Player.Kills, 0));
        // The player's match is over once their team has a place: its AthenaRank event, before the accolades are
        // read, so what it earns (11.00's First Match medal) is in the report.
        if (Player.Place > 0 && !Player.bRankSent)
        {
            Player.bRankSent = true;
            AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner()));
            GameMode->SendRankStatEvent(Controller);
            // Without a living pawn the tags of the last death stay (NoteDeathSourceTags): the death took the outfit's off, and in
            // a respawn mode (Team Rumble) the match can be decided while the player waits to come back.
            AFortPawn* const Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(reinterpret_cast<AController*>(Controller)->GetPawn())) : nullptr;
            if (Pawn && !Pawn->IsDead())
            {
                Player.SourceTags = PlacementSourceTags(Controller, Pawn);
            }
        }
        UpdateMatchAccolades(Player, AthenaState);
    }

    // The team's place, for its players who left before it was out. Impossible Escape has no team's place: who escapes wins, and the others
    // play on.
#if WITH_SERVER_CODE
    const bool bTeamPlaces = AFortAthenaMutator_Daybreak::GetCurrent() == nullptr;
#else
    const bool bTeamPlaces = true;
#endif
    for (auto& [AccountId, Player] : Results.Players)
    {
        for (const auto& [OtherId, Other] : Results.Players)
        {
            if (bTeamPlaces && Player.Place == 0 && Other.Place > 0 && Other.Team == Player.Team)
            {
                Player.Place = Other.Place;
            }
        }
    }

    // The end of the match places players only (13.00 0x1D63820): one who was out and left before it, with only the build's
    // bots of their team still in, has the place it gave the team.
    AFortGameStateAthena* const EndedGameState = AthenaGameStateOf(GameMode);
    const bool bEnded = EndedGameState && EndedGameState->GamePhase >= EAthenaGamePhase::GetEndGame() && AFortPlayerState::HasPlayerTeam() && FCoreAthenaBotManager::HasNativePlayerBots();
    for (auto& [AccountId, Player] : Results.Players)
    {
        for (int32_t Index = 0; bEnded && Player.Place == 0 && !Player.bReported && !IsPlayerHere(GameState, AccountId) && Index < PlayerArray.Num(); ++Index)
        {
            AFortPlayerStateAthena* const Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerArray[Index]));
            AFortTeamInfo* const Team = Other && static_cast<uint8_t>(Other->TeamIndex) == Player.Team ? static_cast<AFortTeamInfo*>(Other->PlayerTeam) : nullptr;
            const AFortTeamInfoAthena* const AthenaTeam = Team ? Cast<AFortTeamInfoAthena>(reinterpret_cast<UObject*>(Team)) : nullptr;
            Player.Place = AthenaTeam ? AthenaTeam->GetTeamPlacement() : 0;
        }
    }

    FString Body;
    int32_t Count = 0;
    TArray<FString> Reported;
    for (auto& [AccountId, Player] : Results.Players)
    {
        if (Player.bReported || Player.Place == 0)
        {
            continue;
        }
        Player.bReported = true;
        bool bLeftAlive = false;
        // 11.00+: a player who left the match alive loses its XP with its challenge progress (owner's rule; SendEndOfMatchQuests
        // has the test), whether the build killed their pawn, someone eliminated the one they left behind or their team got
        // its place later. A tournament's or the Arena's team scores the eliminations of all its players from the report, so
        // there they stay in it without XP, marked leftAlive (the backend gives them no Hype). Before 11.00 the same for a player whose own leaving gave the team its place.
        if ((UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress() || Player.bLeftAsLast) && !Player.bOut && !IsPlayerHere(GameState, AccountId))
        {
            AFortGameStateAthena* AthenaGameState = AFortGameStateAthena::HasCurrentPlaylist() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GameState)) : nullptr;
            UFortPlaylistAthena* Playlist = AthenaGameState ? AthenaGameState->GetCurrentPlaylist() : nullptr;
            const bool bTeamScores = Playlist && Playlist->IsShowdownPlaylist();
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s left the match alive (place %d): %s"), *AccountId, Player.Place, bTeamScores ? L"reported without XP, for the team's score" : L"not reported");
            if (!bTeamScores)
            {
                continue;
            }
            bLeftAlive = true;
            Player.AccoladeXp = 0;
            Player.RestedXPAccum = 0;
            Player.Accolades = FString();
        }
        Reported.Add(AccountId);
        const FString SourceTags = TagsJson(Player.SourceTags);
        Body += FString::Printf(TEXT("%s{\"accountId\":\"%s\",\"place\":%d,\"kills\":%d,\"botKills\":%d,\"secondsAlive\":%d%s%s%s%s%s}"), Count++ > 0 ? TEXT(",") : TEXT(""),
            *AccountId, Player.Place, FMath::Max(Player.Kills, 0), Player.BotKills, FMath::Max(Player.SecondsAlive, 0),
            Player.PlayersOutlived >= 0 ? *FString::Printf(TEXT(",\"playersOutlived\":%d"), Player.PlayersOutlived) : TEXT(""),
            Player.Side ? *FString::Printf(TEXT(",\"side\":\"%s\""), Player.Side) : TEXT(""),
            Player.AccoladeXp >= 0 ? *FString::Printf(TEXT(",\"accoladeXp\":%d%s,\"accolades\":[%s]"), Player.AccoladeXp,
                Player.RestedXPAccum >= 0 ? *FString::Printf(TEXT(",\"restedXp\":%d"), Player.RestedXPAccum) : TEXT(""), *Player.Accolades) : TEXT(""),
            SourceTags.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(",\"sourceTags\":[%s]"), *SourceTags),
            bLeftAlive ? TEXT(",\"leftAlive\":true") : TEXT(""));
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s placed %d with %d kills, %d s alive, source tags [%s]"), *AccountId, Player.Place, Player.Kills, Player.SecondsAlive, *SourceTags);
    }

    // The end-of-match screen of each player still here whose place is final, its kills counted above: their stats
    // if they haven't gone yet (a player out of the match had theirs as they went out, from 1.11) and their team's
    // place (AFortPlayerController::SendMatchStatsForPlayer sends each once).
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        const FString AccountId = AccountIdOf(AthenaState);
        const FMatchPlayer* const Found = !AccountId.IsEmpty() ? Results.Players.Find(AccountId) : nullptr;
        if (Found && Found->bReported)
        {
            if (AFortPlayerController* Controller = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(AthenaState->GetOwner())))
            {
                Controller->SendMatchStatsForPlayer();
                // 11.00+: the medals earned since their team went out (the First Match medal), or all of the winner's.
                AFortPlayerControllerAthena* const AthenaController = UFortPlayerControllerAthenaXPComponent::IsAvailable()
                    ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)) : nullptr;
                if (UFortPlayerControllerAthenaXPComponent* const XPComponent = AthenaController
                    ? static_cast<UFortPlayerControllerAthenaXPComponent*>(AthenaController->XPComponent) : nullptr)
                {
                    XPComponent->SendEndOfMatchMedals();
                    // And the quest progress it held, for one still in as the match ended: 13.00's StartEndGamePhaseTeam
                    // (0x1D63820) places the losing teams of a respawn mode too, whose players would lose it by leaving
                    // before the backend's answer (SendEndBattleRoyaleMatchForPlayer).
                    if (Reported.Contains(AccountId))
                    {
                        UFortRegisteredPlayerInfo* const PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(Controller->MyPlayerInfo);
                        XPComponent->SendEndOfMatchQuests(PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr);
                    }
                }
            }
        }
    }
    if (Count > 0)
    {
        const FString ContextTags = MatchContextTagsJson(GameMode);
        const TSharedPtr<FMatchReport, ESPMode::ThreadSafe> Report = MakeShared<FMatchReport, ESPMode::ThreadSafe>();
        Report->What = FString::Printf(TEXT("Battle Royale results of %d players"), Count);
        Report->Body = FString::Printf(TEXT("{\"results\":[%s],\"countWins\":%s,\"matchId\":\"%s\",\"build\":%u%s%s%s}"), *Body,
            Results.bCountWins ? TEXT("true") : TEXT("false"), *Results.MatchId, Packed::Changelist(), *ReportedPlaylist(GameMode), *AFortGameModeAthena::MatchSourceJson(),
            ContextTags.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(",\"contextTags\":[%s]"), *ContextTags));
        Report->Reported = MoveTemp(Reported);
        Report->GameMode = FWeakObjectPtr(GameMode);
        SendMatchReport(Report, false);
    }
}

// This world's match results (StartMatchResults).
static TSharedPtr<FMatchResults> MatchResults;

static UWorld* MatchReportsWorld()
{
    AFortGameModeAthena* const GameMode = MatchResults ? static_cast<AFortGameModeAthena*>(MatchResults->GameMode.Get()) : nullptr;
    return GameMode ? GameMode->GetWorld() : nullptr;
}

FString AFortGameModeAthena::MatchSourceJson()
{
    UWorld* const World = MatchReportsWorld();
    const FString SessionId = GetGameSessionId(World ? World : static_cast<UWorld*>(GWorld));
    if (SessionId.IsEmpty())
    {
        return FString();
    }
    return FString::Printf(TEXT(",\"sessionId\":\"%s\"%s"), *SessionId, World ? *FString::Printf(TEXT(",\"sessionMatchId\":\"%s\""), *MatchResults->MatchId) : TEXT(""));
}

static FMatchResults* MatchResultsOf(const AFortGameModeAthena* GameMode)
{
    return MatchResults && MatchResults->GameMode.Get() == GameMode ? MatchResults.Get() : nullptr;
}

namespace
{
    // The event window a player's match counts for, as Core-Backend answered, and the place its tiers are told up to.
    struct FTournamentPlayer
    {
        FWeakObjectPtr PlayerState;
        // Each tier's place (reached at it or better) and its points.
        TArray<TPair<int32_t, int32_t>> PlacementTiers;
        int32_t ReportedPlace = INT32_MAX;
    };
}

static TArray<FTournamentPlayer> TournamentPlayers;

// The answer's "placementTiers": [{"keyValue": 25, "pointsEarned": 60}, ...].
static TArray<TPair<int32_t, int32_t>> JsonPlacementTiers(const FString& Json)
{
    TArray<TPair<int32_t, int32_t>> Tiers;
    for (int32_t Key = Json.Find(L"\"keyValue\"", ESearchCase::CaseSensitive); Key >= 0; Key = Json.Find(L"\"keyValue\"", ESearchCase::CaseSensitive, ESearchDir::FromStart, Key + 1))
    {
        const int32_t TierEnd = Json.Find(L"}", ESearchCase::CaseSensitive, ESearchDir::FromStart, Key);
        const FString Tier = TierEnd < 0 ? Json.Mid(Key) : Json.Mid(Key, TierEnd - Key);
        Tiers.Add(TPair<int32_t, int32_t>(FCString::Atoi(*BackendRequest::JsonField(Tier, L"keyValue")), FCString::Atoi(*BackendRequest::JsonField(Tier, L"pointsEarned"))));
    }
    return Tiers;
}

// Epic's game server had the ids from its match assignment: "match.option.events.tournamentid" and ".windowid", or each
// player's division window in "match.option.player.divisions" (11.11's assignment handler 0x1974EB0, intact), and its
// sender of ClientNotifyMatchEntered is compiled out of the client builds. Core can't send those options: the handler
// declines an assignment whose window isn't in the server's own tournament manager ("MMS - cannot find event window"),
// whose list only a signed-in player's frontend downloads. So the window is asked for here. 🟡 As the player logs in is
// Core's place for it: the client's HUD looks at the ids once, as its match's playlist is in.
void AFortGameModeAthena::NotifyMatchEntered(AFortPlayerController* Player, const FString& AccountId)
{
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* PlayerState = Player ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState))) : nullptr;
    const FString Id = AccountId;
    if (!PlayerState || !BackendRequest::IsAccountId(Id) || !AFortPlayerStateAthena::TakesMatchEnteredWindow() || !PlayerState->IsTournamentMatch())
    {
        return;
    }
    const FWeakObjectPtr WeakPlayerState(PlayerState);
    const FWeakObjectPtr WeakGameMode(this);
    BackendRequest::PostJson(TEXT("Tournament window of a player"), TEXT("/fortnite/api/game/v2/battleroyale/matchentered"),
        FString::Printf(TEXT("{\"playlistId\":%d,\"accountId\":\"%s\",\"build\":%u%s}"), static_cast<int32_t>(CurrentPlaylistId), *Id, Packed::Changelist(), *MatchSourceJson()),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [WeakPlayerState, WeakGameMode, Id](uint32_t Status, const FString& Body)
    {
        GameThread::Enqueue([WeakPlayerState, WeakGameMode, Id, Answer = Status == 200 ? Body : FString()]()
        {
            AFortPlayerStateAthena* EnteredState = static_cast<AFortPlayerStateAthena*>(WeakPlayerState.Get());
            AFortGameModeAthena* Athena = static_cast<AFortGameModeAthena*>(WeakGameMode.Get());
            const FString EventId = BackendRequest::JsonField(Answer, L"eventId");
            const FString EventWindowId = BackendRequest::JsonField(Answer, L"eventWindowId");
            if (!EnteredState || !Athena)
            {
                return;
            }
            if (EventId.IsEmpty() || EventWindowId.IsEmpty() || EventId.Equals(TEXT("null")) || EventWindowId.Equals(TEXT("null")))
            {
                UE_LOG(LogFortGameModeAthena, Warning, TEXT("Tournament: the backend has no event window for %s in this match, so their client shows no scoring HUD"), *Id);
                return;
            }
            const FString EventGroupId = BackendRequest::JsonField(Answer, L"eventGroupId");
            EnteredState->ClientNotifyMatchEntered(EventId, EventWindowId, EventGroupId.Equals(TEXT("null")) ? FString() : EventGroupId);

            for (int32_t Index = TournamentPlayers.Num() - 1; Index >= 0; --Index)
            {
                if (!TournamentPlayers[Index].PlayerState.Get())
                {
                    TournamentPlayers.RemoveAt(Index);
                }
            }
            FTournamentPlayer Entered;
            Entered.PlayerState = WeakPlayerState;
            Entered.PlacementTiers = JsonPlacementTiers(Answer);
            // A player back in a running match has had the tiers reached so far.
            AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
            if (GameState && GameState->GamePhase >= EAthenaGamePhase::GetAircraft())
            {
                Entered.ReportedPlace = GameState->TeamsLeft;
            }
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Tournament: %s plays for %s of %s, their client is told (ClientNotifyMatchEntered); %d placement tiers"), *Id, *EventWindowId, *EventId, Entered.PlacementTiers.Num());
            TournamentPlayers.Add(Entered);
        });
    });
#endif
}

// 🟡 The sender of ClientReportTournamentPlacementPointsScored is compiled out too. The tiers are told when the client
// itself told them before 10.30: from the bus on, as the teams left come down to each (10.20's OnTeamPlacementChanged); a
// team that is out keeps its place.
void AFortGameModeAthena::ReportTournamentPlacement()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* GameState = TournamentPlayers.Num() > 0 ? AthenaGameStateOf(this) : nullptr;
    if (!GameState || GameState->GamePhase < EAthenaGamePhase::GetAircraft() || !AFortPlayerControllerAthena::FindStaticFunction_ClientReportTournamentPlacementPointsScored())
    {
        return;
    }
    for (FTournamentPlayer& Player : TournamentPlayers)
    {
        AFortPlayerStateAthena* PlayerState = static_cast<AFortPlayerStateAthena*>(Player.PlayerState.Get());
        AFortPlayerControllerAthena* Controller = PlayerState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr;
        const int32_t FinalPlace = PlayerState ? static_cast<int32_t>(PlayerState->Place) : 0;
        const int32_t Place = FinalPlace > 0 ? FinalPlace : static_cast<int32_t>(GameState->TeamsLeft);
        if (!Controller || Place <= 0 || Place >= Player.ReportedPlace)
        {
            continue;
        }
        for (const TPair<int32_t, int32_t>& Tier : Player.PlacementTiers)
        {
            if (Place <= Tier.Key && Tier.Key < Player.ReportedPlace)
            {
                Controller->ClientReportTournamentPlacementPointsScored(Tier.Key, Tier.Value);
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Tournament: %s reached the top %d, %d points (ClientReportTournamentPlacementPointsScored)"), *PlayerState->GetPlayerName(), Tier.Key, Tier.Value);
            }
        }
        Player.ReportedPlace = Place;
    }
#endif
}

// 12.00+: Creative's playtime medals (Medal_Creative_Playtime_0 to _4), the only rows of the XP table for its context. Epic's
// server sent a match's XP with EndBattleRoyaleGame, whose caller is stripped; Core's stand-in, the match's results, needs a
// place, and a Creative match only ends by leaving. So each goes as it is earned, under an id of its own: the backend counts it
// once however often it is sent.
void AFortGameModeAthena::ReportCreativeXP(AFortPlayerControllerAthena* Controller, UFortAccoladeItemDefinition* Definition, const FString& TemplateId, int32_t Xp, int32_t RestedXp)
{
#if WITH_SERVER_CODE
    const FString AccountId = Controller ? AccountIdOf(static_cast<APlayerState*>(Controller->PlayerState)) : FString();
    if (AccountId.IsEmpty() || Xp <= 0)
    {
        return;
    }
    const FGuid ReportGuid = FGuid::NewGuid();
    const TSharedPtr<FMatchReport, ESPMode::ThreadSafe> Report = MakeShared<FMatchReport, ESPMode::ThreadSafe>();
    Report->What = FString::Printf(TEXT("Creative XP of %s"), *AccountId);
    Report->Body = FString::Printf(TEXT("{\"playlistId\":%d,\"results\":[{\"accountId\":\"%s\",\"xpOnly\":true,\"accoladeXp\":%d%s,\"accolades\":[%s]}],\"matchId\":\"%08X%08X%08X%08X\"%s}"),
        static_cast<int32_t>(CurrentPlaylistId), *AccountId, Xp,
        RestedXp >= 0 ? *FString::Printf(TEXT(",\"restedXp\":%d"), RestedXp) : TEXT(""), *AccoladeJson(Definition, TemplateId, 1), ReportGuid.A, ReportGuid.B, ReportGuid.C, ReportGuid.D, *MatchSourceJson());
    Report->GameMode = FWeakObjectPtr(this);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Creative: %s earned %s, its %d XP goes to the backend"), *AccountId, *TemplateId, Xp);
    SendMatchReport(Report, false);
#endif
}

void AFortGameModeAthena::StartMatchResults()
{
#if WITH_SERVER_CODE
    // Epic's stats service kept Battle Royale's stats (Balance/DataTables/LeaderboardStats: br_placetop<n>, br_kills,
    // br_matchesplayed, br_minutesplayed per playlist) from what its servers reported, but the 1.7.2 server reports only
    // its winners (battleroyale/recordwin, 0x72E130): UFortMcpUtils::RecordUserStatsUrl (/api/stats/bulk?ownertype=1)
    // has no caller left, so wins were the only stat. The rest comes from the player states: Place is set for every
    // player of a team when the team is out (TeamsLeft then, 0x44A870, from the death handler 0x437C30) or has won (1,
    // 0x400490 and 0x4008F0), with SecondsAlive and the player's Kills final by then. So they are read when a pawn of the
    // match dies (HandlePawnDied, the tick after its death handler), when a player leaves (HandlePlayerStateDestroyed)
    // and at each game phase (HandleGamePhaseChanged: the win ends the match), and each player is reported once, with
    // the DedicatedServer client's token. Core-Backend counts the win from recordwin, which 1.8 doesn't have
    // (Core-Backend #81): from a build without it, the report says to count a place 1 as the win.
    const TSharedRef<FMatchResults> Results = MakeShared<FMatchResults>();
    Results->GameMode = FWeakObjectPtr(this);
    Results->bCountWins = Finder::StringRefs(L"/api/game/v2/battleroyale/recordwin").empty();
    const FGuid MatchGuid = FGuid::NewGuid();
    Results->MatchId = FString::Printf(TEXT("%08X%08X%08X%08X"), MatchGuid.A, MatchGuid.B, MatchGuid.C, MatchGuid.D);
    MatchResults = Results;
    LoadKeptMatchReports();
    KeptMatchReportsFailures = 0;
    SetKeptMatchReportsTimer(GetWorld());
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: reporting the match's results to %s (%s%s)"), Configuration::Get().Backend.c_str(),
        Results->bCountWins ? L"with its wins" : L"its wins through the build's recordwin",
        AFortPlayerStateAthena::CountsKills() ? L"" : AFortPlayerStateAthena::HasEliminator() ? L", kills counted by Core" : L", no kills: no DeathInfo");
#endif
}

// How long after the backend's answer the server asks again for the admin panel's settings before its warmup, and
// reports again during it. The admin panel and the backend's matchmaking queue change on their own, and Core-Backend
// has no way to tell the server (no connection of its own to it), so the server has to ask: the next report is set
// when the last one is answered, and a phase change reports at once.
static constexpr float WarmupAskInterval = 30.0f;
// A running match's own (Core-Backend takes it as gone after 15 s without one).
static constexpr float JoinInProgressReportInterval = 5.0f;
static constexpr float WarmupReportInterval = 1.0f;
// How often a late player's reservation is looked at between their login and their joining the game.
static constexpr float LatePlayerInterval = 0.1f;
namespace
{

    struct FWarmupWatch
    {
        FWeakObjectPtr GameMode;
        bool bAsking = false;
        // A phase changed while a report was out: it is reported again as soon as that one is answered.
        bool bReportAgain = false;
        // The match's playlist is in (HandleCurrentPlaylistLoaded), so a report from here on is of its mode. The game state's
        // bPlaylistDataIsLoaded is only set after that broadcast (11.01 CL-9728272 0x1335B33 after 0x1335AE6).
        bool bMatchPlaylist = false;
        // A report of the match's mode has come back, answered or not (MakeServerBotManager waits for it).
        bool bMatchPlaylistReported = false;
        // The backend has no such route (one from before Core-Backend #122): it isn't asked again.
        bool bUnsupported = false;
        // The bus has left and the backend has heard so.
        bool bReportedEnd = false;
        // This world's match is assigned (LetNextMatchPlayersIn).
        bool bMatchAssigned = false;
        // The next report, and the late players' next look.
        FTimerHandle ReportTimer;
        FTimerHandle LatePlayersTimer;

        // The backend's answer: the warmup's length (0: the game's own), whether it answered and has late joining on,
        // whether the matchmaking service sends parties here, the match's room, and the match's parties, the assigned and
        // the late ones (their account ids; a backend from before Core-Launcher #36 sends only the late ones).
        int32_t WarmupSeconds = 0;
        bool bAnswered = false;
        bool bLateJoin = false;
        bool bOpen = false;
        int32_t MaxPlayers = 0;
        TArray<TArray<FString>> Parties;
        // The squads the match was assigned, the session's squad 1 first (Core-Launcher #36; empty from an older backend).
        TArray<TArray<FString>> Squads;
        // The match's players whose party plays without fill (the answer's noFill: the party leader's
        // player.option.fillTeam=false), who don't share a squad with others.
        TSet<FString> NoFill;
        // Storm Destruction (CoreV2 #395): the answer's share of matches that get the mega storm (-1: none sent), and
        // whether this match has rolled for it (RollMegaStorm).
        int32_t MegaStormPercent = -1;
        bool bMegaStormRolled = false;

        // The game's own warmup lengths, from before Core first changed them (-1 until then), and the length the game
        // mode has now (0: the game's).
        float GameDuration = -1.0f;
        float GameEarly = -1.0f;
        int32_t AppliedSeconds = 0;
        // The game's warmup keeps its shorter countdown for a nearly full match: the match can't grow (no late joining)
        // or is of full size (MatchCapacity).
        bool bEarlyCountdown = false;
        // The playlist's trailer (AFortAthenaMutator_WarmupMovie) has the warmup: the game's lengths, no late joining.
        bool bMovieWarmup = false;
        bool bLoggedLength = false;
        // The running countdown was set to AppliedSeconds.
        bool bCountdownSet = false;
        // The world time the warmup's Setup step began: from 11.00 the game holds its warmup there while the player
        // bots spawn (AFortAthenaMutator_Bots pauses it until OnAllBotsSpawned or UnpauseWarmupFailSafe), and only then
        // starts the countdown. -1 until seen.
        float SetupStepStart = -1.0f;
        bool bWarnedNoWarmupLength = false;
        // The admin panel has the player bots off in the match's mode (Core-Backend #352), said once.
        bool bLoggedBotsModeOff = false;

        // Late joining: the match was opened (MaxPlayerCount raised), the players who connected during the warmup
        // without a reservation, and those known to have their team (a reservation, and a player controller: PickTeam
        // has run).
        bool bOpened = false;
        bool bWarnedNoReservations = false;
        bool bWarnedNoTeam = false;
        TSet<FString> LateIds;
        TSet<FString> Settled;
        // The last look at the late players was in the warmup.
        bool bWarmupLook = false;
        // 1.11: the squads Core gave late players (PlaceLatePlayerInSquad).
        TSet<uint8_t> LateSquads;
        // A large team game's late players who fill and the players' squad with room they were reserved a place by
        // (ReserveLatePlayers), which they join once the game has placed them on its team.
        TMap<FString, uint8_t> FillSquads;

        // The room the game gave the game session before its match was assigned (KeepSessionRoom), and whether the
        // session has been given it back.
        int32_t SessionRoom = 0;
        bool bLoggedSessionRoom = false;
        // The session's room at the world's start, and its looks until the game creates its online session
        // (CheckSessionRoom).
        int32_t StartRoom = -1;
        int32_t SessionRoomChecks = 0;
        FTimerHandle SessionRoomTimer;
        // -CoreBotMatch with Epic's own bots (testing only): the bus start just before the warmup's countdown ends.
        FTimerHandle BotMatchAircraftTimer;
    };
}

// The backend's party (its "parties") that has the player, or null. Account ids are the backend's lower-case hex
// everywhere (the logins' UniqueIds and its answers), so FString's case-insensitive == matches as std::wstring's did.
static const TArray<FString>* PartyOf(const FWarmupWatch& Watch, const FString& Id)
{
    for (const TArray<FString>& Members : Watch.Parties)
    {
        if (Members.Contains(Id))
        {
            return &Members;
        }
    }
    return nullptr;
}

// The squad the match assignment gave the player (1 up), or 0.
static uint8_t AssignedSquadOf(const FWarmupWatch& Watch, const FString& Id)
{
    for (int32_t Index = 0; Index < Watch.Squads.Num() && Index < 255; ++Index)
    {
        if (Watch.Squads[Index].Contains(Id))
        {
            return static_cast<uint8_t>(Index + 1);
        }
    }
    return 0;
}

// The players the player shares a squad with: their party, else the squad they were assigned.
static const TArray<FString>* SquadmatesOf(const FWarmupWatch& Watch, const FString& Id)
{
    const TArray<FString>* const Party = PartyOf(Watch, Id);
    const uint8_t Squad = Party && Party->Num() > 1 ? 0 : AssignedSquadOf(Watch, Id);
    return Squad != 0 ? &Watch.Squads[Squad - 1] : Party;
}

// Json's first Character at or after From, or -1.
static int32_t FindJsonChar(const FString& Json, const wchar_t* Character, int32_t From = 0)
{
    return Json.Find(Character, ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
}

// The first character at or after From that isn't JSON whitespace or a colon (a key's value), or -1.
static int32_t SkipToJsonValue(const FString& Json, int32_t From)
{
    for (int32_t Index = From; Index < Json.Len(); ++Index)
    {
        const wchar_t Character = Json[Index];
        if (Character != L' ' && Character != L'\t' && Character != L'\r' && Character != L'\n' && Character != L':')
        {
            return Index;
        }
    }
    return -1;
}

// The answer's "parties" or "squads" (Name, quoted): [["<accountId>", ...], ...].
static TArray<TArray<FString>> JsonParties(const FString& Json, const wchar_t* Name)
{
    TArray<TArray<FString>> Parties;
    const int32_t Key = FindJsonChar(Json, Name);
    int32_t Index = Key < 0 ? -1 : FindJsonChar(Json, L"[", Key);
    int32_t Depth = 0;
    for (; Index >= 0 && Index < Json.Len(); ++Index)
    {
        const wchar_t Character = Json[Index];
        if (Character == L'[')
        {
            if (++Depth == 2)
            {
                Parties.AddDefaulted();
            }
        }
        else if (Character == L']')
        {
            if (--Depth == 0)
            {
                break;
            }
        }
        else if (Character == L'"' && Depth == 2)
        {
            const int32_t End = FindJsonChar(Json, L"\"", Index + 1);
            if (End < 0)
            {
                break;
            }
            Parties[Parties.Num() - 1].Add(Json.Mid(Index + 1, End - Index - 1));
            Index = End;
        }
    }
    return Parties;
}

// The reservation beacon's state (AFortGameSession's ReservationBeaconHost), or null.
static UPartyBeaconState* BeaconStateOf(AFortGameModeAthena* GameMode)
{
    AFortGameSession* Session = AFortGameSession::HasReservationBeacon() ? Cast<AFortGameSession>(reinterpret_cast<UObject*>(static_cast<AGameSession*>(GameMode->GameSession))) : nullptr;
    APartyBeaconHost* Beacon = Session && APartyBeaconHost::IsReflected() ? static_cast<APartyBeaconHost*>(Session->ReservationBeaconHost) : nullptr;
    return Beacon ? static_cast<UPartyBeaconState*>(Beacon->State) : nullptr;
}

// Stripped to "return false" in every build (21.40 0x148FE07B0), so this body is a best guess. For Battle Royale the check
// restarts even with reservations (its NumReservations is only tested for the other game modes), so the game mode is what
// can hold it back: here while the matchmaking service's players have a place and are still on their way, whom a restart
// would send back to the menu. The match's end restarts the server anyway.
bool AFortGameModeAthena::ShouldWaitToRestart() const
{
#if WITH_SERVER_CODE
    const UPartyBeaconState* const State = UPartyBeaconState::IsReflected() ? BeaconStateOf(const_cast<AFortGameModeAthena*>(this)) : nullptr;
    for (int32_t TeamIdx = 0; State && TeamIdx < State->NumTeams; ++TeamIdx)
    {
        if (State->GetNumPlayersOnTeam(TeamIdx) > 0)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: no restart now, players with a reservation are on their way"));
            return true;
        }
    }
#endif
    return false;
}

// The most players a match on this server can have: the playlist's teams, the reservation beacon's NumTeams x
// NumPlayersPerTeam (GetMaxTeamInfoForPlaylist's, 1.10 0x7EA1F0: 100 x 1, 2 or 4, and 50v50's 2 x 50; the beacon has
// them from the server's start and again when the match is assigned, "Reconfiguring to team count (2), team size
// (50)"). Without a beacon, its game session's own MaxPlayers from its config (the class default: OnGivenMatchAssignment,
// 1.9 0x42D2B0, overwrites the session's with the match's reservations), which is Save the World's on Battle Royale's
// servers too ([/Script/Engine.GameSession] MaxPlayers=4 in 1.9.1's and 1.10's DefaultGame.ini). 0 when unknown.
static int32_t MatchCapacity(AFortGameModeAthena* GameMode)
{
    if (UPartyBeaconState* State = BeaconStateOf(GameMode))
    {
        const int32_t Teams = State->NumTeams * State->NumPlayersPerTeam;
        if (Teams > 0)
        {
            return Teams;
        }
    }
    AGameSession* Session = static_cast<AGameSession*>(GameMode->GameSession);
    const UObject* Default = Session && AGameSession::HasMaxPlayers() ? Session->GetClass()->GetDefaultObject(false) : nullptr;
    return Default ? static_cast<const AGameSession*>(Default)->MaxPlayers : 0;
}

// The account ids of the players connected: their connections' (UNetConnection::PlayerID, from their login on, so
// those still loading the map count), and the players' own player states in the game state's PlayerArray (a player
// controller's, not a bot's nor a leaver's). A 4.5 duo with fill (CoreV2) had its player on the
// island and in PlayerArray with a valid UniqueId while no connection gave an account id: the bots didn't count them
// (101 in the match) and the warmup report never named them, so no answer gave their fill choice and their team got
// no bot. Each player is counted once, by either.
static TArray<FString> ConnectedAccounts(AFortGameModeAthena* GameMode)
{
    TArray<FString> Ids;
    UWorld* World = GameMode->GetWorld();
    UNetDriver* Driver = World && UNetConnection::HasPlayerID() ? World->GetNetDriver() : nullptr;
    int32_t Connections = 0;
    FString ConnectionIds;
    if (Driver)
    {
        for (UNetConnection* Connection : static_cast<TArray<UNetConnection*>&>(Driver->ClientConnections))
        {
            const bool bValid = Connection && Connection->PlayerID.IsValid();
            const FString Id = bValid ? Connection->PlayerID.ToString() : FString();
            ++Connections;
            // Shortened: the log is shared in issues.
            const FString Shown = Id.Len() > 8 ? Id.Left(4) + L"..." + Id.RightChop(Id.Len() - 4) : Id;
            ConnectionIds += FString::Printf(TEXT("%s%s"), ConnectionIds.IsEmpty() ? TEXT("") : TEXT(", "), !Connection ? TEXT("none") : !bValid ? TEXT("invalid") : Id.IsEmpty() ? TEXT("empty") : *Shown);
            if (BackendRequest::IsAccountId(Id))
            {
                Ids.AddUnique(Id);
            }
        }
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    if (!GameState)
    {
        return Ids;
    }
    const int32_t FromConnections = Ids.Num();
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        AFortPlayerControllerAthena* const Controller = AthenaState ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(AthenaState->GetOwner())) : nullptr;
        // A leaver's state stays in PlayerArray (AFortPlayerStateAthena::OnDeactivated only makes its PlayerRole InactivePlayer,
        // 15.50 0x24124F0, 21.40 0x9196780) and its destroyed controller stays its owner until the garbage collection.
        if (!Controller || reinterpret_cast<UObject*>(Controller)->IsPendingKill())
        {
            continue;
        }
        const FString Id = AthenaState->UniqueId.IsValid() ? AthenaState->UniqueId.ToString() : FString();
        if (BackendRequest::IsAccountId(Id))
        {
            Ids.AddUnique(Id);
        }
    }
    // Once: why the connections missed a player (the next match's log says which part didn't give their id).
    static bool bLoggedMissed = false;
    if (Ids.Num() > FromConnections && !bLoggedMissed)
    {
        bLoggedMissed = true;
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: %d players are in the game state but not among the connections' ids (net driver %s, PlayerID %s, %d client connections: %s); ")
            TEXT("they count from their player states"), Ids.Num() - FromConnections, Driver ? L"found" : World && World->GetNetDriver() ? L"found" : L"none",
            UNetConnection::HasPlayerID() ? L"found" : L"not found", Connections, ConnectionIds.IsEmpty() ? L"-" : *ConnectionIds);
    }
    return Ids;
}

// A JSON object's array of strings Key: ["<accountId>", ...] (none when it isn't there).
static TArray<FString> JsonStringArray(const FString& Json, const wchar_t* Key)
{
    TArray<FString> Values;
    const FString Quoted = FString::Printf(TEXT("\"%s\""), Key);
    const int32_t Found = FindJsonChar(Json, *Quoted);
    const int32_t Open = Found < 0 ? -1 : SkipToJsonValue(Json, Found + Quoted.Len());
    if (Open < 0 || Json[Open] != L'[')
    {
        return Values;
    }
    for (int32_t Index = Open + 1; Index < Json.Len() && Json[Index] != L']'; ++Index)
    {
        if (Json[Index] != L'"')
        {
            continue;
        }
        const int32_t End = FindJsonChar(Json, L"\"", Index + 1);
        if (End < 0)
        {
            break;
        }
        Values.Add(Json.Mid(Index + 1, End - Index - 1));
        Index = End;
    }
    return Values;
}

// The answer's "bots": {count, level, health, shield, quests, fights, teams, noFill}, or null when the admin panel's
// "Force player AIs" and "Fill players' teams with bots" are both off (Core-Backend's bots block). False when it isn't
// there or is null.
static bool JsonBots(const FString& Json, FCoreAthenaBotSettings& OutSettings)
{
    const int32_t Key = FindJsonChar(Json, L"\"bots\"");
    const int32_t Open = Key < 0 ? -1 : SkipToJsonValue(Json, Key + 6);
    if (Open < 0 || Json[Open] != L'{')
    {
        return false;
    }
    const int32_t Close = FindJsonChar(Json, L"}", Open);
    const FString Bots = Close < 0 ? Json.Mid(Open) : Json.Mid(Open, Close - Open + 1);
    OutSettings.Count = FMath::Clamp(FCString::Atoi(*BackendRequest::JsonField(Bots, L"count")), 0, 100);
    OutSettings.Level = FMath::Clamp(FCString::Atoi(*BackendRequest::JsonField(Bots, L"level")), 1, 10);
    const FString Health = BackendRequest::JsonField(Bots, L"health");
    const FString Shield = BackendRequest::JsonField(Bots, L"shield");
    OutSettings.StartingHealth = Health.IsEmpty() ? 100.0f : FMath::Clamp(FCString::Atof(*Health), 1.0f, 100.0f);
    OutSettings.StartingShield = Shield.IsEmpty() ? 0.0f : FMath::Clamp(FCString::Atof(*Shield), 0.0f, 100.0f);
    OutSettings.bEliminationsCountForQuests = !BackendRequest::JsonField(Bots, L"quests").Equals(TEXT("false"));
    // A backend from before the setting sends none: the old 30%.
    const FString Fights = BackendRequest::JsonField(Bots, L"fights");
    OutSettings.BotFightChance = Fights.IsEmpty() ? 30 : FMath::Clamp(FCString::Atoi(*Fights), 0, 100);
    // "Fill players' teams with bots", and the players whose party plays without fill (a backend from before the
    // setting sends neither: off).
    OutSettings.bFillPlayerTeams = BackendRequest::JsonField(Bots, L"teams").Equals(TEXT("true"));
    OutSettings.NoFillAccounts = JsonStringArray(Bots, L"noFill");
    return OutSettings.Count > 0 || OutSettings.bFillPlayerTeams;
}

// The answer's "botsMode": {id, enabled}, the match's game mode as the admin panel names it and whether its player bots
// play there (Core-Backend #352). True, with the mode's id, when the panel has them off in it; a backend from before
// the setting sends none, and null when it doesn't know the match's mode: bots as the "bots" block says.
static bool JsonBotsModeOff(const FString& Json, FString& OutMode)
{
    const int32_t Key = FindJsonChar(Json, L"\"botsMode\"");
    const int32_t Open = Key < 0 ? -1 : SkipToJsonValue(Json, Key + 10);
    if (Open < 0 || Json[Open] != L'{')
    {
        return false;
    }
    const int32_t Close = FindJsonChar(Json, L"}", Open);
    const FString Mode = Close < 0 ? Json.Mid(Open) : Json.Mid(Open, Close - Open + 1);
    if (!BackendRequest::JsonField(Mode, L"enabled").Equals(TEXT("false")))
    {
        return false;
    }
    OutMode = BackendRequest::JsonField(Mode, L"id");
    return true;
}

static void WarmupAnswered(const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe>& Watch);
#if WITH_SERVER_CODE
static void MakeServerBotManager(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, bool bPlaylistMutatorOnly);
#endif

static void ReportWarmup(const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe>& Watch, const FString& Phase, const TArray<FString>& AccountIds, float SecondsLeft,
    const FString& Playlist, bool bMatchPlaylist)
{
    FString Ids;
    for (const FString& Id : AccountIds)
    {
        Ids += FString::Printf(TEXT("%s\"%s\""), Ids.IsEmpty() ? TEXT("") : TEXT(","), *Id);
    }
    // The names the bots may take, until the backend has said which are registered players' (CoreV2 #446). A backend
    // from before it ignores them.
    FString BotNames;
    FCoreAthenaBotManager* NamesManager = FCoreAthenaBotManager::Get();
    if (NamesManager && !NamesManager->HasTakenBotNames())
    {
        for (const FString& Name : NamesManager->CandidateBotNames())
        {
            BotNames += FString::Printf(TEXT("%s\"%s\""), BotNames.IsEmpty() ? TEXT("") : TEXT(","), *Name);
        }
        BotNames = FString::Printf(TEXT(",\"botNames\":[%s]"), *BotNames);
    }
    Watch->bAsking = true;
    BackendRequest::PostJson(TEXT("Battle Royale warmup report"), TEXT("/fortnite/api/game/v2/matchmakingservice/warmup"),
        FString::Printf(TEXT("{\"phase\":\"%s\",\"accountIds\":[%s],\"secondsLeft\":%.1f%s%s}"), *Phase, *Ids, FMath::Max(SecondsLeft, 0.0f), *Playlist, *BotNames),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [Watch, AccountIds, bMatchPlaylist](uint32_t Status, const FString& Body)
    {
        // {warmupSeconds: a number or null, lateJoin, sessionId, open, maxPlayers, parties}. Anything else (no
        // answer) keeps what the server has.
        const FString Seconds = Status == 200 ? BackendRequest::JsonField(Body, L"warmupSeconds") : FString();
        const bool bIsNull = Seconds.Equals(TEXT("null"));
        const bool bAnswered = bIsNull || (!Seconds.IsEmpty() && Seconds[0] >= L'0' && Seconds[0] <= L'9');
        const int32_t WarmupSeconds = bAnswered && !bIsNull ? FMath::Clamp(FCString::Atoi(*Seconds), 0, 3600) : 0;
        // Whether a match report sent again counts once (MatchReportAnswered); a backend from before it says nothing.
        const bool bResultsOnce = bAnswered && BackendRequest::JsonField(Body, L"resultsOnce").Equals(TEXT("true"));
        const bool bProgressOnce = bAnswered && BackendRequest::JsonField(Body, L"progressOnce").Equals(TEXT("true"));
        const bool bLateJoin = bAnswered && BackendRequest::JsonField(Body, L"lateJoin").Equals(TEXT("true"));
        const bool bOpen = bAnswered && BackendRequest::JsonField(Body, L"open").Equals(TEXT("true"));
        const int32_t MaxPlayers = bAnswered ? FMath::Clamp(FCString::Atoi(*BackendRequest::JsonField(Body, L"maxPlayers")), 0, 1000) : 0;
        TArray<TArray<FString>> Parties = bAnswered ? JsonParties(Body, L"\"parties\"") : TArray<TArray<FString>>();
        TArray<TArray<FString>> Squads = bAnswered ? JsonParties(Body, L"\"squads\"") : TArray<TArray<FString>>();
        FCoreAthenaBotSettings BotSettings;
        // A mode the admin panel has the bots off in gets none, whatever the bots block (Core-Backend #352; the backend
        // sends none then too).
        FString BotsModeOff;
        const bool bModeOff = bAnswered && JsonBotsModeOff(Body, BotsModeOff);
        const bool bBots = bAnswered && !bModeOff && JsonBots(Body, BotSettings);
        // The bot names registered players have (CoreV2 #446; a backend from before it sends no takenBotNames).
        const bool bTakenBotNames = bAnswered && FindJsonChar(Body, L"\"takenBotNames\"") >= 0;
        TArray<FString> TakenBotNames = bTakenBotNames ? JsonStringArray(Body, L"takenBotNames") : TArray<FString>();
        // The match's no-fill players (Core-Backend's top-level noFill, #242; a backend from before it sends them only
        // in the bots block).
        TArray<FString> NoFill = bAnswered ? JsonStringArray(Body, L"noFill") : TArray<FString>();
        // The share of matches with Storm Destruction (CoreV2 #395; a backend from before it sends none).
        const FString StormPercent = bAnswered ? BackendRequest::JsonField(Body, L"stormDestructionPercent") : FString();
        const int32_t MegaStormPercent = !StormPercent.IsEmpty() && StormPercent[0] >= L'0' && StormPercent[0] <= L'9'
            ? FMath::Clamp(FCString::Atoi(*StormPercent), 0, 100) : -1;
        GameThread::Enqueue([Watch, AccountIds, Status, bAnswered, bResultsOnce, bProgressOnce, WarmupSeconds, bLateJoin, bOpen, MaxPlayers, Parties = MoveTemp(Parties), Squads = MoveTemp(Squads), bBots, BotSettings, NoFill = MoveTemp(NoFill),
            MegaStormPercent, bMatchPlaylist, bModeOff, BotsModeOff = MoveTemp(BotsModeOff), bTakenBotNames, TakenBotNames = MoveTemp(TakenBotNames)]() mutable
        {
            Watch->bAsking = false;
            if (bModeOff && !Watch->bLoggedBotsModeOff)
            {
                Watch->bLoggedBotsModeOff = true;
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: the admin panel has player bots off in this match's mode (%s), so it gets none"), BotsModeOff.IsEmpty() ? L"?" : *BotsModeOff);
            }
            if (bAnswered)
            {
                if (FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get())
                {
                    BotManager->SetSettings(bBots, BotSettings, bMatchPlaylist);
                    // The players this report named: their fill choice is in this answer (CoreV2 #330).
                    BotManager->SetFillAnswered(AccountIds);
                    if (bTakenBotNames)
                    {
                        BotManager->SetTakenBotNames(TakenBotNames);
                    }
                }
            }
            if (Status == 404 && !Watch->bUnsupported)
            {
                Watch->bUnsupported = true;
                UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: the backend has no warmup settings (Core-Backend #122), so the match keeps the game's warmup and takes no late players"));
            }
            if (bAnswered)
            {
                bBackendCountsResultsOnce = bResultsOnce;
                bBackendCountsProgressOnce = bProgressOnce;
                Watch->WarmupSeconds = WarmupSeconds;
                Watch->bAnswered = true;
                Watch->bLateJoin = bLateJoin;
                Watch->bOpen = bOpen;
                Watch->MaxPlayers = MaxPlayers;
                Watch->Parties = MoveTemp(Parties);
                Watch->Squads = MoveTemp(Squads);
                Watch->NoFill.Empty();
                for (const FString& Id : NoFill)
                {
                    Watch->NoFill.Add(Id);
                }
                Watch->MegaStormPercent = MegaStormPercent;
            }
            Watch->bMatchPlaylistReported = Watch->bMatchPlaylistReported || bMatchPlaylist;
            WarmupAnswered(Watch);
        });
    });
}

// The game mode's warmup lengths: the backend's or the game's own, and a countdown already running moved to the
// backend's. Either way the countdown still shortens to the game's early countdown once the match's players are all
// in, as it did before the panel's setting (the backend's length only replaces the full one). The game shortens its warmup to
// WarmupEarlyCountdownDuration (15 s) once enough of MaxPlayerCount is in (UpdateWarmupPhase, 1.9 0x43D9A0:
// NumPlayers >= MaxPlayerCount times a percent at +0xABC, which isn't reflected), and OnGivenMatchAssignment
// (0x42D2B0) sets MaxPlayerCount to the players the match was assigned. So a match taking late players had its bus
// leave 15 s into the game's 90 s warmup, before the backend's answer opened it (Core-Backend #122). With the
// game's length the shorter countdown is the full one while the match may still grow: until the backend says late
// joining is off (or has no warmup settings), when the assigned players are all the match gets and the countdown
// shortens once they are in (#153), or until MaxPlayerCount is the most a match here can have (MatchCapacity), as
// when late joining opened it to them; the game's percent then counts a match of full size, as on Epic's servers.
static void ApplyWarmupLength(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, FWarmupWatch& Watch, float Now)
{
    if (!AFortGameModeAthena::HasWarmupLength())
    {
        if (Watch.WarmupSeconds > 0 && !Watch.bWarnedNoWarmupLength)
        {
            Watch.bWarnedNoWarmupLength = true;
            UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: this build reflects no WarmupCountdownDuration, so the warmup keeps the game's length"));
        }
        return;
    }

    if (Watch.GameDuration < 0.0f)
    {
        Watch.GameDuration = GameMode->WarmupCountdownDuration;
        Watch.GameEarly = GameMode->WarmupEarlyCountdownDuration;
    }
    // Chapter 2's intro (#931): its players wait in the trailer's waiting screen through the warmup, and its
    // FortGameModeAthena_ShouldAdjustWarmupTime ends the countdown once the assigned players are in (UpdateWarmupPhase
    // asks it only while the countdown is longer than WarmupEarlyCountdownDuration). The backend's length and the bots'
    // full warmup below kept them there up to two minutes before the trailer, so the game's lengths stay.
    // The guided tutorial (CoreV2 #941) is one player's: its ambush lesson holds the player in its camera until the enemy's
    // first hit, which only came once the warmup was over, and the backend's length with the bots' full warmup (its game
    // mode has a server bot manager for the lesson's enemy, though no bots come) made that a minute. The game's lengths stay.
    const bool bTutorial = AFortAthenaTutorialManager::IsInWorld(GameMode);
    const bool bMovie = bTutorial || AFortAthenaMutator_WarmupMovie::GetCurrent(GameMode) != nullptr;
    const int32_t WarmupSeconds = bMovie ? 0 : Watch.WarmupSeconds;
    const bool bMovieChanged = bMovie != Watch.bMovieWarmup;
    Watch.bMovieWarmup = bMovie;
    const bool bGame = WarmupSeconds <= 0;
    const float Duration = bGame ? Watch.GameDuration : static_cast<float>(WarmupSeconds);
    const int32_t Capacity = MatchCapacity(GameMode);
    const bool bClosed = bMovie || Watch.bUnsupported || (Watch.bAnswered && !Watch.bLateJoin);
    // With Core's player bots on, the warmup is in full whatever the players (CoreV2 #256): the match fills with bots,
    // which come in one at a time over it, and a countdown shortened to 15 s brought them all in a burst that hung the
    // server. Epic's own bots (11.00+) don't: Phoebe holds the warmup in its Setup step until they are all in
    // (ShouldPauseWarmupTime), and only then does UpdateWarmupPhase (CL-11556442 0x17E0C80) start the countdown and
    // shorten it to WarmupEarlyCountdownDuration once the ready players (NumReadyPlayers 0x179EFF0: player
    // controllers only, no bots) reach the game's percent (+0xF7C) of MaxPlayerCount, the players the match was
    // assigned. So a Phoebe match keeps the game's early countdown (owner, 2026-12-08: the warmup ran 120 s in full).
    const FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
    const bool bBots = !bMovie && BotManager && BotManager->ShouldKeepFullWarmup();
    const bool bEarly = !bBots && (bClosed || (AFortGameModeAthena::HasMaxPlayerCount() && Capacity > 0 && GameMode->MaxPlayerCount >= Capacity));
    GameMode->WarmupCountdownDuration = Duration;
    GameMode->WarmupEarlyCountdownDuration = bEarly ? FMath::Min(Watch.GameEarly, Duration) : Duration;

    if (!Watch.bLoggedLength || bMovieChanged || WarmupSeconds != Watch.AppliedSeconds || bEarly != Watch.bEarlyCountdown)
    {
        if (WarmupSeconds != Watch.AppliedSeconds)
        {
            Watch.bCountdownSet = bGame;
        }
        Watch.bLoggedLength = true;
        Watch.AppliedSeconds = WarmupSeconds;
        Watch.bEarlyCountdown = bEarly;
        if (bTutorial)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup is the game's for the tutorial: %.0f s, %.0f s once its player is in"), Watch.GameDuration, FMath::Min(Watch.GameEarly, Watch.GameDuration));
        }
        else if (bMovie)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup is the game's %.0f s for the playlist's trailer, which ends it once the match's players are in (FortGameModeAthena_ShouldAdjustWarmupTime); no late players"),
                Watch.GameDuration);
        }
        else if (!bGame)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup lasts %d s (the backend's), %s"), WarmupSeconds,
                bEarly ? *FString::Printf(TEXT("%.0f s once the match's players are all in"), FMath::Min(Watch.GameEarly, Duration))
                    : bBots ? TEXT("in full, counted from its start while the player bots come in") : TEXT("in full while late players can still join"));
        }
        else if (bBots)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup is the game's %.0f s in full while the player bots come in"), Watch.GameDuration);
        }
        else if (bEarly)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup is the game's: %.0f s, %.0f s once enough of the match's %d players are in%s"), Watch.GameDuration, Watch.GameEarly,
                AFortGameModeAthena::HasMaxPlayerCount() ? GameMode->MaxPlayerCount : 0, bClosed ? L" (no late joining)" : L"");
        }
        else
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup is the game's %.0f s in full (its %.0f s countdown once enough players are in is for a match of %d players)"), Watch.GameDuration, Watch.GameEarly, Capacity);
        }
    }

    // UpdateWarmupPhase (1.9 0x43D9A0) sets the countdown once, when the warmup starts: one that started before the
    // backend answered takes the backend's length from its start. With player bots (11.00+) the countdown only
    // starts once they have all spawned, after the Setup step the warmup was held in, so the backend's length is
    // counted from the Setup step's start; the bots keep at least the game's early countdown for their warmup.
    if (!Watch.bCountdownSet && Watch.AppliedSeconds > 0 && GameState->GamePhase == EAthenaGamePhase::GetWarmup() && AFortGameStateAthena::HasWarmupCountdown() && GameState->WarmupCountdownEndTime >= 0.0f)
    {
        Watch.bCountdownSet = true;
        const bool bFromSetup = bBots && Watch.SetupStepStart >= 0.0f && Watch.SetupStepStart < GameState->WarmupCountdownStartTime;
        const float Start = bFromSetup ? Watch.SetupStepStart : GameState->WarmupCountdownStartTime;
        const float Least = bFromSetup ? FMath::Max(Watch.GameEarly, 1.0f) : 1.0f;
        const float End = FMath::Max(Start + static_cast<float>(Watch.AppliedSeconds), Now + Least);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the warmup's countdown ends in %.0f s (was %.0f s)%s"), End - Now, GameState->WarmupCountdownEndTime - Now,
            bFromSetup ? *FString::Printf(TEXT(", %d s from the warmup's start %.0f s ago, %.0f s of it spent while the player bots spawned"), Watch.AppliedSeconds, Now - Start,
                GameState->WarmupCountdownStartTime - Start) : TEXT(""));
        GameState->WarmupCountdownEndTime = End;
    }
}

// The players a running match takes in progress, or 0: its playlist has bAllowJoinInProgress and bSkipWarmup (Party
// Royale's, 12.50+: its MaxPlayers 48 on one team), so it has no warmup to be opened in (on 15.50 its game phase stays None).
// Creative's own match is OpenCreativeMatch's. Epic's service added such players over the server's backfill connection
// (BackfillMatch, AFortGameSessionDedicatedAthena::OnMatchmakingSessionBackfillMatchRequestV2, 15.50 0x2C2674B, which places
// them on the beacon); Core's backend sends them by the warmup reports instead, as it does a warmup's late players, so the
// match goes on with those.
static int32_t JoinInProgressRoom(AFortGameModeAthena* GameMode)
{
    if (!UFortPlaylistAthena::HasAllowJoinInProgress() || !UFortPlaylistAthena::HasSkipWarmup() || !UFortPlaylistAthena::HasMaxPlayers()
        || !AFortGameStateAthena::HasCurrentPlaylist() || AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        return 0;
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    UFortPlaylistAthena* Playlist = GameState && GameState->GamePhase < EAthenaGamePhase::GetEndGame() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || !Playlist->bAllowJoinInProgress || !Playlist->bSkipWarmup)
    {
        return 0;
    }
    const int32_t Capacity = MatchCapacity(GameMode);
    const int32_t PlaylistRoom = Playlist->MaxPlayers;
    return Capacity > 0 ? FMath::Min(PlaylistRoom, Capacity) : PlaylistRoom;
}

// Late joining: the match lets in as many players as the backend gives it room for. The game mode lets in only the
// assigned players (OnGivenMatchAssignment, 1.9 0x42D2B0, sets MaxPlayerCount and the game session's MaxPlayers
// from the beacon's reservations), PreLogin turning anyone else away ("Match is full", 0x4319F0) until the bus
// leaves ("Match has started": StartAircraftPhase sets the flag, 0x4388CB). Raised during the warmup only: the
// match has started then (HandleMatchHasStarted, 0x427D90, clears the failed assignment timer, which kicks everyone
// when it fires, 0x42D100). The playlist's teams cap it.
static void OpenMatch(AFortGameModeAthena* GameMode, FWarmupWatch& Watch)
{
    UPartyBeaconState* State = BeaconStateOf(GameMode);
    AGameSession* Session = static_cast<AGameSession*>(GameMode->GameSession);
    if (!State || !Session || !AFortGameModeAthena::HasMaxPlayerCount() || !AGameSession::HasMaxPlayers() || !UNetConnection::HasPlayerID())
    {
        if (!Watch.bWarnedNoReservations)
        {
            Watch.bWarnedNoReservations = true;
            UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: no reservation beacon, MaxPlayerCount or connection player id on this build, so the match takes no late players"));
        }
        return;
    }
    const int32_t Room = FMath::Min(Watch.MaxPlayers, State->NumTeams * State->NumPlayersPerTeam);
    if (Room <= 0)
    {
        return;
    }
    if (Room > GameMode->MaxPlayerCount || Room > Session->MaxPlayers)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match takes late players %s, up to %d (MaxPlayerCount was %d, the session's MaxPlayers %d)"),
            JoinInProgressRoom(GameMode) > 0 ? L"while it runs" : L"during its warmup", Room, GameMode->MaxPlayerCount, Session->MaxPlayers);
        GameMode->MaxPlayerCount = FMath::Max(GameMode->MaxPlayerCount, Room);
        Session->MaxPlayers = FMath::Max(Session->MaxPlayers, Room);
    }
    Watch.bOpened = true;
}

// The game session's room (AGameSession::MaxPlayers) once the match has started (#234). AGameSession::ApproveLogin
// (3.0 0x2030960) turns a joining player away with "Server full." when AtCapacity (0x2030BD0) finds GetNumPlayers()
// at MaxPlayers, at PreLogin and again at Login, after the player has loaded the map. The game gives the session the
// playlist's room when it creates it (GetMaxTeamInfoForPlaylist, 3.0 0xD67E60, MaxPlayers 100 for Battle Royale's
// playlists), which is the maxPlayers its MMS ticket asks for, and then the MMS match assignment lowers it to the
// players it reserved ("MMS - configuring beacon for match assignment", 3.0 0xCEBE20 and 2.5 0xCD1080:
// ReservationBeaconHost->GetNumConsumedReservations()), so only a match the backend filled at once had room for all
// its players. Who may join is the game mode's to say (AFortGameModeAthena::PreLogin, 3.0 0x9B95B0: "Match is full"
// past MaxPlayerCount, "Match has started" once the bus has left), so from the warmup on the session keeps the room
// the game gave it, up to the playlist's teams: a player the game mode lets in is never "Server full." below the
// playlist's limit, however the match got them.
static void KeepSessionRoom(AFortGameModeAthena* GameMode, FWarmupWatch& Watch, uint8_t Phase)
{
    AGameSession* Session = static_cast<AGameSession*>(GameMode->GameSession);
    if (!Session || !AGameSession::HasMaxPlayers())
    {
        return;
    }
    if (Phase < EAthenaGamePhase::GetWarmup())
    {
        Watch.SessionRoom = FMath::Max(Watch.SessionRoom, static_cast<int32_t>(Session->MaxPlayers));
        return;
    }
    const int32_t Capacity = MatchCapacity(GameMode);
    const int32_t Room = Capacity > 0 ? FMath::Min(Watch.SessionRoom, Capacity) : Watch.SessionRoom;
    if (Room > Session->MaxPlayers)
    {
        if (!Watch.bLoggedSessionRoom)
        {
            Watch.bLoggedSessionRoom = true;
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the game session has room for %d players again (the match assignment left it %d)"), Room, Session->MaxPlayers);
        }
        Session->MaxPlayers = Room;
    }
}

// Creative: the game mode takes its playlist's MaxPlayers (Playlist_PlaygroundV2's 16, with bAllowJoinInProgress) once
// the match has left the warmup (#1227). The assignment sets MaxPlayerCount to the players it reserved, one for a player
// alone, and PreLogin (14.20 0x2009100) turns everyone past it away ("Match is full"), so a friend who had their place
// from the reservation beacon (AFortGameSession::AllowFriendsToJoin) never got in. Not before: UpdateWarmupPhase
// (14.20 0x202B690) shortens the countdown by a percent of MaxPlayerCount. Core's place: Epic's
// OnGivenMatchAssignment, which sets it, is stripped, and nothing else in 14.20 but InitGame writes it.
static void OpenCreativeMatch(AFortGameModeAthena* GameMode)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    if (!GameState || !AFortGameModeAthena::HasMaxPlayerCount() || !UFortPlaylistAthena::HasMaxPlayers() || !AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        return;
    }
    const int32_t Capacity = MatchCapacity(GameMode);
    const int32_t PlaylistRoom = GameState->GetCurrentPlaylist()->MaxPlayers;
    const int32_t Room = Capacity > 0 ? FMath::Min(PlaylistRoom, Capacity) : PlaylistRoom;
    if (Room > GameMode->MaxPlayerCount)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Creative: the match takes up to %d players from now on (MaxPlayerCount was %d)"), Room, static_cast<int32_t>(GameMode->MaxPlayerCount));
        GameMode->MaxPlayerCount = Room;
    }
}

// 1.11: a late player's squad (AFortPlayerStateAthena::SquadId). AFortGameModeAthena::PlacePlayerOnTeam (2.1
// 0x444780) gives a joining player their team (AFortGameMode's) and then, on a dedicated session, their squad from
// the session's squads by account id (0x7300A0), which only the match assignment fills: each player of its teams[i]
// is in squad i + 1 (MMS's beacon setup, 0x738440). A player Core reserved a place for isn't in them, so their
// squad stayed 0, none: the squad bar and its voice list left them out (OnRep_SquadId, 0x45D790, skips squad 0),
// while the server's SquadMembers fill (0x433FD0) and SpectateOnDeath (0x44C6F0), which compare squads only, took
// every other squadless player for a squadmate, whatever their team.
// So once the game has placed them they join their party's squad when a member of it is on their team, as the
// assignment puts a party in one squad, else a squad of their own. The assignment's squads count up from 1 and its
// players may still be loading, so Core's count down from 255, clear of them. Returns whether the player is placed.
// An assigned player can be without a squad too (Core-Launcher #36): leaving takes a player's entry out of the session's
// squads (15.10 0x29E2F50), so one whose connection to the last match closed after the new one was assigned came
// back with none. They, and whoever joins an assigned party late, get the assignment's squad.
static bool PlaceLatePlayerInSquad(AFortGameModeAthena* GameMode, FWarmupWatch& Watch, const FString& Id, APlayerController* Controller)
{
    if (!AFortPlayerStateAthena::HasSquadId())
    {
        return true;
    }
    AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    // Not placed yet: the player state starts on Spectator (2.1 0x48BFD0).
    if (!State || !GameState || State->TeamIndex == EFortTeam::GetSpectator())
    {
        return false;
    }
    if (State->SquadId != 0)
    {
        return true;
    }

    const TArray<FString>* const Party = SquadmatesOf(Watch, Id);
    TSet<uint8_t> Used;
    TSet<uint8_t> Taken;
    TSet<uint8_t> OtherTeams;
    for (const uint8_t LateSquad : Watch.LateSquads)
    {
        Used.Add(LateSquad);
    }
    uint8_t Squad = 0;
    // A large team game's player who fills: the players' squad ReserveLatePlayers found them, when it's on their team.
    const uint8_t* const FoundFill = Watch.FillSquads.Find(Id);
    const bool bHasFill = FoundFill != nullptr;
    const uint8_t FillSquad = FoundFill ? *FoundFill : 0;
    bool bFillSquadThere = false;
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        AFortPlayerStateAthena* Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        const uint8_t OtherSquad = Other && Other != State ? static_cast<uint8_t>(Other->SquadId) : 0;
        if (OtherSquad == 0)
        {
            continue;
        }
        Used.Add(OtherSquad);
        // A leaver's state stays in PlayerArray, without its controller (ConnectedAccounts).
        const UObject* const OtherOwner = reinterpret_cast<const UObject*>(Other->GetOwner());
        if (OtherOwner && !OtherOwner->IsPendingKill())
        {
            Taken.Add(OtherSquad);
        }
        if (Other->TeamIndex != State->TeamIndex)
        {
            OtherTeams.Add(OtherSquad);
        }
        if (Squad == 0 && Party && Other->TeamIndex == State->TeamIndex && Party->Contains(Other->UniqueId.ToString()))
        {
            Squad = OtherSquad;
        }
        bFillSquadThere = bFillSquadThere || (bHasFill && OtherSquad == FillSquad && Other->TeamIndex == State->TeamIndex);
    }
    if (Squad == 0 && bFillSquadThere)
    {
        Squad = FillSquad;
    }
    if (bHasFill)
    {
        Watch.FillSquads.Remove(Id);
    }
    // Their squadmates still loading get the assignment's squad when they join.
    bool bAssigned = false;
    for (int32_t Index = -1; Squad == 0 && Index < (Party ? Party->Num() : 0); ++Index)
    {
        const uint8_t Assigned = AssignedSquadOf(Watch, Index < 0 ? Id : (*Party)[Index]);
        Squad = Assigned != 0 && !OtherTeams.Contains(Assigned) ? Assigned : 0;
        bAssigned = Squad != 0;
    }
    for (uint32_t Candidate = 255; Squad == 0 && Candidate > 0; --Candidate)
    {
        Squad = Used.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
    }
    // A match joined in progress goes on for more late squads than there are numbers: those whose players have all left are free.
    for (uint32_t Candidate = 255; Squad == 0 && Candidate > 0; --Candidate)
    {
        Squad = Taken.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
    }
    if (Squad == 0)
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: no squad is free for %s, so they have none"), *Id);
        return true;
    }
    if (!bAssigned)
    {
        Watch.LateSquads.Add(Squad);
    }
    State->SquadId = Squad;
    State->ForceNetUpdate();
    GameState->AddPlayerStateToGameMemberInfo(State);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s is in squad %u on %s"), *Id, Squad, *static_cast<EFortTeam>(State->TeamIndex).ToString());
    return true;
}

// A large team game's (Teams of 20: five teams of several squads of 4) place for a late player whose party fills
// (#242: they played on another team than the players already in, and alone in their squad): as the matchmaking
// service fills squads before it shares them out between the teams (Core-Backend formTeams), the players' squad with
// the most players that still has room for their party and no player who doesn't fill, on a team with room; on a
// tie, the team with the fewest players. Its squad is kept for PlaceLatePlayerInSquad; the beacon's team (0 for HumanPvP_Team1) is
// returned, or INDEX_NONE (another kind of playlist, 50v50's two even sides among them, a player who doesn't fill, or
// no such squad): the team the beacon state picks.
static int32_t FindFillSquad(AFortGameModeAthena* GameMode, FWarmupWatch& Watch, UPartyBeaconState* BeaconState, const FString& Id, int32_t PartySize)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    const int32_t SquadSize = FCoreAthenaBotManager::MaxSquadSize;
    if (!GameState || !AFortPlayerStateAthena::HasSquadId() || BeaconState->NumPlayersPerTeam <= SquadSize || BeaconState->NumTeams <= 2
        || Watch.NoFill.Contains(Id))
    {
        return INDEX_NONE;
    }
    struct FSquad
    {
        int32_t Players = 0;
        bool bNoFill = false;
    };
    const FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
    const uint8_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    // Keyed team << 8 | squad, sorted below so ties go to the lowest team and squad.
    TMap<uint16_t, FSquad> Squads;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* Other = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!Other || Other->TeamIndex == EFortTeam::GetSpectator() || static_cast<uint8_t>(Other->SquadId) == 0
            || (BotManager && BotManager->FindBot(reinterpret_cast<const UObject*>(Other)))
            || UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Other->GetOwner())))
        {
            continue;
        }
        FSquad& Squad = Squads.FindOrAdd(static_cast<uint16_t>(static_cast<uint8_t>(Other->TeamIndex) << 8 | static_cast<uint8_t>(Other->SquadId)));
        ++Squad.Players;
        Squad.bNoFill = Squad.bNoFill || Watch.NoFill.Contains(Other->UniqueId.ToString());
    }
    Squads.KeySort([](uint16_t A, uint16_t B) { return A < B; });
    // The late players already sent to a squad and still loading count in it.
    for (const auto& [Pending, PendingSquad] : Watch.FillSquads)
    {
        for (auto& [Key, Squad] : Squads)
        {
            Squad.Players += Pending != Id && static_cast<uint8_t>(Key & 0xFF) == PendingSquad ? 1 : 0;
        }
    }
    uint16_t Best = 0;
    int32_t BestPlayers = 0;
    int32_t BestTeamPlayers = 0;
    for (const auto& [Key, Squad] : Squads)
    {
        const int32_t Team = static_cast<int32_t>(Key >> 8) - FirstTeam;
        const int32_t TeamPlayers = Team >= 0 ? BeaconState->GetNumPlayersOnTeam(Team) : BeaconState->NumPlayersPerTeam;
        if (Squad.bNoFill || Squad.Players + PartySize > SquadSize || TeamPlayers + PartySize > BeaconState->NumPlayersPerTeam)
        {
            continue;
        }
        if (Squad.Players > BestPlayers || (Squad.Players == BestPlayers && TeamPlayers < BestTeamPlayers))
        {
            Best = Key;
            BestPlayers = Squad.Players;
            BestTeamPlayers = TeamPlayers;
        }
    }
    if (BestPlayers == 0)
    {
        return INDEX_NONE;
    }
    const uint8_t BestTeam = static_cast<uint8_t>(Best >> 8);
    const uint8_t BestSquad = static_cast<uint8_t>(Best & 0xFF);
    Watch.FillSquads.FindOrAdd(Id) = BestSquad;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s fills squad %u on %s (%d players in it)"), *Id, BestSquad, *EFortTeam{ BestTeam }.ToString(), BestPlayers);
    return static_cast<int32_t>(BestTeam) - FirstTeam;
}

// Gives each player who joined during the warmup a team. Battle Royale's clients never talk to the beacon, so only
// the assigned players have a reservation, and PickTeam (1.9 0x430A50) gives the beacon's team to anyone on a
// dedicated session's match: for a player without one that is Spectator (0x6FF3D0 answers 103), which has no
// place in the match. So each such player gets a reservation of their own between their login and their joining
// the game (map load, then Login and PickTeam): on their party's reservation when the backend sent their party, a
// member already holds one and its team has room, else on a reservation of their own on the team the beacon state's
// GetTeamAssignment (Smallest) picks: the team with the fewest players that has room. A team holds one party on solo,
// duo and squad's 100 teams (an empty one is the smallest), and several on 50v50's two teams of 50. The beacon's
// reservations are its state's reflected array (UPartyBeaconState::Reservations), the ids copied from the
// connection with the game's own struct copy, and a player is looked at again until they have a player controller,
// in case the beacon dropped one that took too long to load (APartyBeaconHost's session timeout), and from 1.11
// until they have a squad (PlaceLatePlayerInSquad).
// Up to the warmup's end the assigned players (the answer's squads) are looked at the same way, late joining on or off:
// their reservation goes when an older connection of theirs closes (AFortGameSession::NotifyLogout) or they load for
// longer than the beacon waits, and they then played as a Spectator or without a squad (Core-Launcher #36).
static void ReserveLatePlayers(AFortGameModeAthena* GameMode, FWarmupWatch& Watch, bool bWarmup)
{
    UPartyBeaconState* State = BeaconStateOf(GameMode);
    UWorld* World = GameMode->GetWorld();
    UNetDriver* Driver = World ? World->GetNetDriver() : nullptr;
    static UScriptStruct* const IdStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.UniqueNetIdRepl");
    if (!State || !Driver || !IdStruct)
    {
        return;
    }

    const AFortGameStateAthena* const GameState = AthenaGameStateOf(GameMode);
    const bool bAssignedLook = GameState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
    TArray<TPair<FString, UNetConnection*>> Unsettled;
    for (UNetConnection* Connection : static_cast<TArray<UNetConnection*>&>(Driver->ClientConnections))
    {
        const FString Id = Connection && Connection->PlayerID.IsValid() ? Connection->PlayerID.ToString() : FString();
        // Not joined yet, so a settled player here has left and come back: leaving took their reservation
        // (AFortGameSession::NotifyLogout hands them to the beacon host's HandlePlayerLogout, 13.00 0x267EBE0).
        if (Connection && !static_cast<APlayerController*>(Connection->PlayerController))
        {
            Watch.Settled.Remove(Id);
        }
        // After the bus has left a new player is turned away ("Match has started"): only those who came before.
        if (BackendRequest::IsAccountId(Id) && !Watch.Settled.Contains(Id)
            && ((bWarmup && Watch.bOpened) || Watch.LateIds.Contains(Id) || (bAssignedLook && AssignedSquadOf(Watch, Id) != 0)))
        {
            Unsettled.Add({ Id, Connection });
        }
    }
    if (Unsettled.Num() == 0)
    {
        return;
    }

    TStructArray<FPartyReservation>& Reservations = State->GetMember_Reservations();
    TMap<FString, int32_t> ReservationOf;
    for (int32_t Index = 0; Index < Reservations.Num(); ++Index)
    {
        FPartyReservation& Reservation = Reservations[Index];
        TStructArray<FPlayerReservation>& Members = Reservation.GetMember_PartyMembers();
        for (int32_t Member = 0; Member < Members.Num(); ++Member)
        {
            ReservationOf.FindOrAdd(Members[Member].UniqueId.ToString()) = Index;
        }
    }

    for (const auto& [Id, Connection] : Unsettled)
    {
        APlayerController* const Controller = static_cast<APlayerController*>(Connection->PlayerController);
        const bool bJoined = Controller != nullptr;
        if (ReservationOf.Contains(Id))
        {
            if (!bJoined)
            {
                continue;
            }
            if ((!Watch.LateIds.Contains(Id) && AssignedSquadOf(Watch, Id) == 0) || PlaceLatePlayerInSquad(GameMode, Watch, Id, Controller))
            {
                Watch.Settled.Add(Id);
            }
            else
            {
                Watch.LateIds.Add(Id);
            }
            continue;
        }
        if (bJoined)
        {
            // In the game before Core saw them: PickTeam has run.
            Watch.Settled.Add(Id);
            UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: %s joined without a reservation, so PickTeam made them a Spectator"), *Id);
            continue;
        }
        Watch.LateIds.Add(Id);

        // Shooting Test #1 (playlist 15, Core-Backend #189) keeps squads' 100 teams of 4 in the server's team table, and
        // from 2.4.2 matchmaking splits parties into a team each: a party-mate's reservation of one is a solo team,
        // which a late player doesn't join.
        const bool bSoloReservations = GameMode->CurrentPlaylistId == 15;
        int32_t Index = -1;
        const TArray<FString>* const Party = SquadmatesOf(Watch, Id);
        for (const FString& Member : Party ? *Party : TArray<FString>())
        {
            const int32_t* const Found = ReservationOf.Find(Member);
            if (Found && State->GetNumPlayersOnTeam(Reservations[*Found].TeamNum) < State->NumPlayersPerTeam
                && !(bSoloReservations && Reservations[*Found].GetMember_PartyMembers().Num() < 2))
            {
                Index = *Found;
                break;
            }
        }
        if (Index < 0)
        {
            // A large team game's player who fills (Teams of 20, #242): a players' squad with room, on its team.
            const int32_t FillTeam = FindFillSquad(GameMode, Watch, State, Id, Party ? Party->Num() : 1);
            // The new reservation is on no team until it has one, so the teams' counts leave it out.
            Index = Reservations.Num();
            FPartyReservation& Reservation = Reservations.AddDefaulted();
            Reservation.TeamNum = INDEX_NONE;
            IdStruct->CopyScriptStruct(&Reservation.GetMember_PartyLeader(), &Connection->GetMember_PlayerID());
            FPlayerReservation& Leader = Reservation.GetMember_PartyMembers().AddDefaulted();
            IdStruct->CopyScriptStruct(&Leader.GetMember_UniqueId(), &Connection->GetMember_PlayerID());
            const int32_t Team = FillTeam != INDEX_NONE ? FillTeam : State->GetTeamAssignment(Reservation);
            if (Team == INDEX_NONE)
            {
                Reservations.RemoveAt(Index);
                if (!Watch.bWarnedNoTeam)
                {
                    Watch.bWarnedNoTeam = true;
                    UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: none of the %d teams has room, so %s has no team"), State->NumTeams, *Id);
                }
                continue;
            }
            Reservation.TeamNum = Team;
        }
        else
        {
            FPlayerReservation& Member = Reservations[Index].GetMember_PartyMembers().AddDefaulted();
            IdStruct->CopyScriptStruct(&Member.GetMember_UniqueId(), &Connection->GetMember_PlayerID());
        }
        FPartyReservation& Reservation = Reservations[Index];
        ReservationOf.FindOrAdd(Id) = Index;
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s joins late on HumanPvP_Team%d (beacon team %d, %d of its party there)"), *Id, Reservation.TeamNum + 1, Reservation.TeamNum,
            Reservation.GetMember_PartyMembers().Num());
    }
}

// This world's warmup reports (StartWarmupReports).
static TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Warmup;

static TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> WarmupOf(const AFortGameModeAthena* GameMode)
{
    return Warmup && Warmup->GameMode.Get() == GameMode ? Warmup : nullptr;
}

// KeepSessionRoom keeps the room the game gave the game session. The game gives it when it creates its online
// session, a few seconds after the world's start (3.3: MaxPlayers 4, the config's, at FinishWorldInitialization and
// 100 some 8 s later), and the match assignment lowers it to the players it reserved, which can come right after
// (a player already in the queue). Both happen inside the game session (AFortGameSession's session creation and its
// MMS assignment), with nothing broadcast that Core can bind, so the room is looked at every SessionRoomInterval
// from the world's start until it changes (the session is created), the warmup starts or SessionRoomLooks are over.
static constexpr float SessionRoomInterval = 0.5f;
static constexpr int32_t SessionRoomLooks = 120;

static void CheckSessionRoom(AFortGameModeAthena* GameMode)
{
    TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode);
    AGameSession* Session = Watch && AGameSession::HasMaxPlayers() ? static_cast<AGameSession*>(GameMode->GameSession) : nullptr;
    AFortGameStateAthena* GameState = Session ? AthenaGameStateOf(GameMode) : nullptr;
    if (!GameState)
    {
        return;
    }
    Watch->SessionRoomTimer.Invalidate();
    const int32_t Room = Session->MaxPlayers;
    Watch->StartRoom = Watch->StartRoom < 0 ? Room : Watch->StartRoom;
    if (GameState->GamePhase >= EAthenaGamePhase::GetWarmup())
    {
        return;
    }
    Watch->SessionRoom = FMath::Max(Watch->SessionRoom, Room);
    if (Room == Watch->StartRoom && ++Watch->SessionRoomChecks < SessionRoomLooks)
    {
        SetGameModeTimer(GameMode, Watch->SessionRoomTimer, SessionRoomInterval, &CheckSessionRoom);
    }
    else if (Room != Watch->StartRoom)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the game session has room for %d players (it had %d at the world's start)"), Room, Watch->StartRoom);
    }
}

// Whether a player who came during the warmup without a reservation still has to join the game (or, from 1.11, to
// get their squad).
static bool HasUnsettledLatePlayers(const FWarmupWatch& Watch)
{
    for (const FString& Id : Watch.LateIds)
    {
        if (!Watch.Settled.Contains(Id))
        {
            return true;
        }
    }
    return false;
}

static void UpdateLatePlayers(AFortGameModeAthena* GameMode);

// Whether a late player who still has to be settled has joined the game (their connection has a player controller):
// they wait on their team or squad, which PostLogin gives them.
static bool HasJoinedUnsettledLatePlayers(AFortGameModeAthena* GameMode, const FWarmupWatch& Watch)
{
    UWorld* const World = GameMode->GetWorld();
    UNetDriver* const Driver = World && UNetConnection::HasPlayerID() ? World->GetNetDriver() : nullptr;
    if (!Driver)
    {
        return false;
    }
    for (UNetConnection* Connection : static_cast<TArray<UNetConnection*>&>(Driver->ClientConnections))
    {
        const FString Id = Connection && Connection->PlayerID.IsValid() ? Connection->PlayerID.ToString() : FString();
        if (!Id.IsEmpty() && Watch.LateIds.Contains(Id) && !Watch.Settled.Contains(Id) && static_cast<APlayerController*>(Connection->PlayerController))
        {
            return true;
        }
    }
    return false;
}

// What the server keeps up from the backend's answer and the game phase: the game session's room, the warmup's
// length, the match opened to late players and their reservations. Each answer, phase change and late player's look
// runs it.
static void UpdateWarmup(AFortGameModeAthena* GameMode, FWarmupWatch& Watch)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    UWorld* World = GameMode->GetWorld();
    if (!GameState || !World)
    {
        return;
    }
    const uint8_t Phase = GameState->GamePhase;
    const bool bWarmup = Phase == EAthenaGamePhase::GetWarmup();
    const bool bInProgress = JoinInProgressRoom(GameMode) > 0;

    KeepSessionRoom(GameMode, Watch, Phase);
    if (Phase <= EAthenaGamePhase::GetWarmup())
    {
        ApplyWarmupLength(GameMode, GameState, Watch, World->GetTimeSeconds());
    }
    else
    {
        OpenCreativeMatch(GameMode);
    }
    if (Watch.bOpen && (bInProgress || (bWarmup && !Watch.bMovieWarmup)))
    {
        OpenMatch(GameMode, Watch);
    }
    // The assigned players are looked at before the match opens too, and with late joining off.
    if (!Watch.bOpened && (Watch.Squads.Num() == 0 || Phase > EAthenaGamePhase::GetWarmup() || !UNetConnection::HasPlayerID()))
    {
        return;
    }
    // The look at the warmup's end takes the players who came since the last report too: PreLogin let them in, and the
    // game puts one who is ready while the bus flies on it (OnReadyToStartMatch, 13.00 0x1DDBB40).
    ReserveLatePlayers(GameMode, Watch, bInProgress || bWarmup || Watch.bWarmupLook);
    Watch.bWarmupLook = bWarmup;
    // A late player is reserved a place as soon as a report sees their connection, and has to keep it until PickTeam
    // has given them its team: their Login, after they have loaded the map. Where the game mode's Login runs Core's
    // (AFortGameModeZone::LoginReachesCore), that Login looks at them (UpdateLatePlayersOnLogin), and only a player
    // who has joined but whose team or squad isn't there yet is looked at again here. Elsewhere (no build
    // read so far; AGameModeBase's PreLogin and PostLogin events, FGameModeEvents, are static native
    // delegates Core can't bind) the reservations are looked at every LatePlayerInterval from the report that saw
    // them, up to the storm: everyone who came during the warmup is in the game by then.
    if (HasUnsettledLatePlayers(Watch) && (bInProgress || Phase <= EAthenaGamePhase::GetAircraft()) && !Watch.LatePlayersTimer.IsValid()
        && (!AFortGameModeZone::LoginReachesCore(GameMode) || HasJoinedUnsettledLatePlayers(GameMode, Watch)))
    {
        SetGameModeTimer(GameMode, Watch.LatePlayersTimer, LatePlayerInterval, &UpdateLatePlayers);
    }
}

static void UpdateLatePlayers(AFortGameModeAthena* GameMode)
{
    if (TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode))
    {
        Watch->LatePlayersTimer.Invalidate();
        UpdateWarmup(GameMode, *Watch);
    }
}

void AFortGameModeAthena::UpdateLatePlayersOnLogin()
{
#if WITH_SERVER_CODE
    // A player joins in one UWorld::SpawnPlayActor call: the game mode's Login (PickTeam reads the beacon's
    // reservations), the controller's SetPlayer (the connection's PlayerController), then PostLogin, where
    // AFortGameMode::PostLogin places the player on their team (21.40 0x149E31A00, PlacePlayerOnTeam at 0x149E31B2A).
    // SpawnPlayActor: 12.61 0xFFFF80099D307DE0, 12.00 0xFFFF800892A7C9D0 (slots 0xE8, 0x182, 0xE9), 10.40
    // 0xFFFF800895B1BFA0 (0xE3, 0x17D, 0xE4). So a reservation the beacon dropped while the player loaded is made again
    // here, before PickTeam, and the player is settled on the tick after, with their controller and team.
    TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(this);
    AFortGameStateAthena* const GameState = Watch && (Watch->bOpened || (Watch->Squads.Num() > 0 && UNetConnection::HasPlayerID())) ? AthenaGameStateOf(this) : nullptr;
    const uint8_t Phase = GameState ? static_cast<uint8_t>(GameState->GamePhase) : 0xFF;
    const bool bInProgress = GameState && JoinInProgressRoom(this) > 0;
    if (!GameState || (!bInProgress && Phase > EAthenaGamePhase::GetAircraft()))
    {
        return;
    }
    ReserveLatePlayers(this, *Watch, bInProgress || Phase == EAthenaGamePhase::GetWarmup());
    SetGameModeTimer(this, Watch->LatePlayersTimer, NextTickDelay, &UpdateLatePlayers);
#endif
}

// Every 30 seconds before the warmup (the settings), every second during it (the match's players and time left),
// once after. A match the backend sends players to in progress reports its players every JoinInProgressReportInterval, to
// its end.
static void ReportWarmupNow(AFortGameModeAthena* GameMode)
{
    TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode);
    AFortGameStateAthena* GameState = Watch ? AthenaGameStateOf(GameMode) : nullptr;
    UWorld* World = GameMode->GetWorld();
    if (!GameState || !World || Watch->bAsking || Watch->bUnsupported || Watch->bReportedEnd)
    {
        return;
    }
    ClearGameModeTimer(GameMode, Watch->ReportTimer);
    const uint8_t Phase = GameState->GamePhase;
    const bool bWarmup = Phase == EAthenaGamePhase::GetWarmup();
    const int32_t InProgressRoom = JoinInProgressRoom(GameMode);
    const bool bAfter = Phase > EAthenaGamePhase::GetWarmup() && InProgressRoom <= 0;
    Watch->bReportedEnd = bAfter;
    float SecondsLeft = 0.0f;
    if (bWarmup && AFortGameStateAthena::HasWarmupCountdown())
    {
        SecondsLeft = GameState->WarmupCountdownEndTime >= 0.0f ? GameState->WarmupCountdownEndTime - World->GetTimeSeconds()
            : AFortGameModeAthena::HasWarmupLength() ? GameMode->WarmupCountdownDuration : 0.0f;
    }
    if (bAfter)
    {
        Watch->bOpen = false;
    }
    TArray<FString> Accounts = ConnectedAccounts(GameMode);
    // Epic's own bots are asked for as the match's playlist loads (RequestNativeBotSettings), before its players
    // connect: the backend finds the match, and its mode's, custom key's and tournament's bots, by the players assigned
    // to it.
    if (Accounts.Num() == 0 && Watch->bMatchPlaylist && FCoreAthenaBotManager::HasNativePlayerBots())
    {
        for (const TPair<uint8_t, FString>& Reservation : GameMode->GetTeamReservations())
        {
            if (BackendRequest::IsAccountId(Reservation.Value))
            {
                Accounts.Add(Reservation.Value);
            }
        }
    }
    // Whether players may come back once the bus has left, for the backend's offer to rejoin.
    FString Backfill;
    UFortPlaylistAthena* Playlist = UFortPlaylistAthena::HasAllowBackfill() && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (Playlist)
    {
        Backfill = Playlist->bAllowBackfill ? TEXT(",\"allowBackfill\":true") : TEXT(",\"allowBackfill\":false");
    }
    // The players the match takes while it runs: the backend then sends it parties at any time, with late joining off too.
    const FString InProgress = InProgressRoom > 0 ? FString::Printf(TEXT(",\"joinInProgress\":true,\"playlistMaxPlayers\":%d"), InProgressRoom) : FString();
    ReportWarmup(Watch, FString(GameState->GamePhase.ToString()), Accounts, SecondsLeft, ReportedPlaylist(GameMode) + Backfill + InProgress + AFortGameModeAthena::MatchSourceJson(), Watch->bMatchPlaylist);
}

bool AFortGameModeAthena::HasInGameMatchmaking()
{
    return StaticClass() && (Member_EndGameKickPlayersDelay_IGMM.IsAvailable() || (Member_EndGameKickPlayersDelay.IsAvailable() && AFortPlayerControllerAthena::HasInGameMatchmaking()));
}

float AFortGameModeAthena::GetInGameMatchmakingKickDelay() const
{
    return !HasInGameMatchmaking() ? 0.0f : Member_EndGameKickPlayersDelay_IGMM.IsAvailable() ? static_cast<float>(EndGameKickPlayersDelay_IGMM) : static_cast<float>(EndGameKickPlayersDelay);
}

void AFortGameModeAthena::HoldNextMatchPlayers()
{
#if WITH_SERVER_CODE
    const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(this);
    const float Delay = UWorld::bCanHoldConnections ? GetInGameMatchmakingKickDelay() : 0.0f;
    const FString Source = MatchSourceJson();
    const TArray<FString> Accounts = Delay > 0.0f && Watch && !Watch->bUnsupported && !Source.IsEmpty() ? ConnectedAccounts(this) : TArray<FString>();
    if (Accounts.Num() == 0)
    {
        return;
    }
    FString Ids;
    for (const FString& Id : Accounts)
    {
        Ids += FString::Printf(TEXT("%s\"%s\""), Ids.IsEmpty() ? TEXT("") : TEXT(","), *Id);
    }
    BackendRequest::PostJson(TEXT("Battle Royale match end report"), TEXT("/fortnite/api/game/v2/matchmakingservice/warmup"),
        FString::Printf(TEXT("{\"phase\":\"EndGame\",\"accountIds\":[%s],\"matchEndsIn\":%.1f%s}"), *Ids, Delay, *Source),
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [Watch, Delay](uint32_t Status, const FString& Body)
    {
        // A backend from before it answers as to a warmup report.
        if (Status != 200 || !BackendRequest::JsonField(Body, L"handsOver").Equals(TEXT("true")))
        {
            return;
        }
        GameThread::Enqueue([Watch, Delay]()
        {
            if (Warmup == Watch)
            {
                UWorld::bHoldConnections = true;
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match is over and its players go to the lobby in %.0f s; those who ready up before may come back to this server's next match, which new connections wait for"), Delay);
            }
        });
    });
#endif
}

void AFortGameModeAthena::LetNextMatchPlayersIn(bool bPlaylistLoaded)
{
    const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = UWorld::bHoldConnections ? WarmupOf(this) : nullptr;
    if (Watch && Watch->bMatchAssigned && bPlaylistLoaded)
    {
        UWorld::bHoldConnections = false;
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match is assigned and its playlist is in, so its players may connect"));
    }
}

// The match's playlist is in: its mode's settings are asked for at once (a report that is out was made without it, so
// another follows), for ForceNativeBots to place Epic's bots before the match starts.
static void RequestNativeBotSettings(AFortGameModeAthena* GameMode)
{
    TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = FCoreAthenaBotManager::HasNativePlayerBots() ? WarmupOf(GameMode) : nullptr;
    if (!Watch)
    {
        return;
    }
    Watch->bMatchPlaylist = true;
    if (Watch->bAsking)
    {
        Watch->bReportAgain = true;
        return;
    }
    ReportWarmupNow(GameMode);
}

// The report's timer: its handle is spent once it runs.
static void ReportWarmupOnTimer(AFortGameModeAthena* GameMode)
{
    if (TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode))
    {
        Watch->ReportTimer.Invalidate();
        ReportWarmupNow(GameMode);
    }
}

// Storm Destruction (CoreV2 #395, Core-Backend's events/stormdestruction.js): 5.40's mega storm, whose circles on the
// storm's edge flash and destroy the structures there in the last four circles. The game runs all of it:
// AFortGameModeAthena::HandleMatchHasStarted (5.40 0xBEEAD0) spawns its MegaStormManagerClass, StartNewSafeZonePhase
// (0xC030B0) starts the circles for a circle whose MegaStormGridCellThickness is 1 or more (AthenaGameData's
// Default.SafeZone.06 to 09) while FortAthenaGameModeCVars::bMegaStormEnabled, the console variable
// Athena.bMegaStormEnabled, is set, and AMegaStormManager::Tick (0xC364C0) destroys what they gather. That variable is
// Epic's switch: 5.40's and 5.41's DefaultEngine.ini set it, 6.00's clears it, and Core-Backend's hotfix sets it by
// Epic's dates or the admin panel. Epic rolled no chance per match (its "about 10% of matches" was the share that got
// that far), so the admin panel's share of matches is Core's own: each match rolls once against the warmup answer's
// stormDestructionPercent while the switch is on, and one that doesn't get it has the switch off until the next match
// rolls. It rolls when the storm starts (the safe zones phase), as the game only reads the switch at each new circle
// and the server's hotfix can land after the first answers (a 5.40 bots-only match: its [ConsoleVariables] 5 s after
// HandleMatchHasStarted). A build without the mega storm (no MegaStormManager class) and a switch the hotfix or the
// paks left off are left as they are.
static void RollMegaStorm(AFortGameModeAthena* GameMode, FWarmupWatch& Watch)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    if (Watch.bMegaStormRolled || Watch.MegaStormPercent < 0 || !GameState || static_cast<uint8_t>(GameState->GamePhase) < EAthenaGamePhase::GetSafeZones())
    {
        return;
    }
    Watch.bMegaStormRolled = true;
    static UClass* MegaStormManagerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.MegaStormManager");
    IConsoleVariable* MegaStormEnabled = MegaStormManagerClass ? IConsoleManager::Get().FindConsoleVariable(L"Athena.bMegaStormEnabled") : nullptr;
    if (!MegaStormEnabled)
    {
        return;
    }
    // The switch as the hotfix (or the paks) set it: the value it has now, unless it is still the one Core last set.
    static int32_t SwitchValue = -1;
    static int32_t CoreValue = -1;
    const int32_t Value = MegaStormEnabled->GetInt() != 0 ? 1 : 0;
    if (CoreValue < 0 || Value != CoreValue)
    {
        SwitchValue = Value;
    }
    if (!SwitchValue)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: no Storm Destruction (Athena.bMegaStormEnabled is off)"));
        return;
    }
    const int32_t Percent = Watch.MegaStormPercent;
    const bool bThisMatch = Percent >= 100 || (Percent > 0 && FMath::FRand() * 100.0f < static_cast<float>(Percent));
    MegaStormEnabled->SetWithCurrentPriority(bThisMatch ? 1 : 0);
    CoreValue = MegaStormEnabled->GetInt() != 0 ? 1 : 0;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: Storm Destruction %s this match (%d%% of matches; Athena.bMegaStormEnabled %d)"), bThisMatch ? L"comes" : L"doesn't come",
        Percent, CoreValue);
}

// The backend answered (or the request failed): the server takes the answer, then reports again, at once when a
// phase changed meanwhile, else after the interval of the phase it is in.
static void WarmupAnswered(const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe>& Watch)
{
    AFortGameModeAthena* GameMode = static_cast<AFortGameModeAthena*>(Watch->GameMode.Get());
    AFortGameStateAthena* GameState = GameMode && WarmupOf(GameMode) == Watch ? AthenaGameStateOf(GameMode) : nullptr;
    if (!GameState)
    {
        return;
    }
#if WITH_SERVER_CODE
    // ReadyToStartMatch isn't asked again once the match has started, so the manager that waited for this answer isn't left to it.
    if (Watch->bMatchPlaylistReported && GameState->GamePhase <= EAthenaGamePhase::GetAircraft())
    {
        MakeServerBotManager(GameMode, GameState, false);
    }
#endif
    UpdateWarmup(GameMode, *Watch);
    if (Watch->bUnsupported || Watch->bReportedEnd)
    {
        return;
    }
    if (Watch->bReportAgain)
    {
        Watch->bReportAgain = false;
        ReportWarmupNow(GameMode);
        return;
    }
    const bool bWarmup = GameState->GamePhase == EAthenaGamePhase::GetWarmup();
    const bool bInProgress = Watch->bOpen && JoinInProgressRoom(GameMode) > 0;
    SetGameModeTimer(GameMode, Watch->ReportTimer, bWarmup ? WarmupReportInterval : bInProgress ? JoinInProgressReportInterval : WarmupAskInterval, &ReportWarmupOnTimer);
}

// Testing only (-CoreBotMatch, a headless bots-only match) with Epic's own bots: at the countdown's end
// UpdateWarmupPhase (11.00 CL-9603448 0x13100A0) restarts the session when GetNumPlayers is 0, so the bus starts a
// second before it, through the StartAircraftPhase the warmup's end calls (0x130AEC0). Armed at the GetReady step,
// when the countdown's end is final.
static void StartBotMatchAircraftBeforeWarmupEnd(AFortGameModeAthena* GameMode, FWarmupWatch& Watch, AFortGameStateAthena* GameState, float Now)
{
    if (!Configuration::Get().bBotMatch || !FCoreAthenaBotManager::HasNativePlayerBots() || !Natives::AFortGameModeAthena_StartAircraftPhase
        || !AFortGameStateAthena::HasWarmupCountdown() || GameState->WarmupCountdownEndTime <= 0.0f)
    {
        return;
    }
    SetGameModeTimer(GameMode, Watch.BotMatchAircraftTimer, FMath::Max(GameState->WarmupCountdownEndTime - Now - 1.0f, 0.1f), [](AFortGameModeAthena* Athena)
    {
        AFortGameStateAthena* State = AthenaGameStateOf(Athena);
        if (!State || State->GamePhase != EAthenaGamePhase::GetWarmup() || Athena->GetNumConnectedPlayers() > 0)
        {
            return;
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: -CoreBotMatch: the bus leaves with no players, before the warmup's end restarts an empty session"));
        Natives::AFortGameModeAthena_StartAircraftPhase(Athena, false);
    });
}

// A new game phase step: the Setup step's start is kept (the warmup's start while it is held for the player bots),
// and the Warmup step's countdown takes the backend's length at once.
static void WarmupStepChanged(AFortGameModeAthena* GameMode, uint8_t Step)
{
    TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode);
    AFortGameStateAthena* GameState = Watch ? AthenaGameStateOf(GameMode) : nullptr;
    UWorld* World = GameMode->GetWorld();
    if (!GameState || !World || GameState->GamePhase != EAthenaGamePhase::GetWarmup())
    {
        return;
    }
    if (Step == EAthenaGamePhaseStep::GetSetup() && Watch->SetupStepStart < 0.0f)
    {
        Watch->SetupStepStart = World->GetTimeSeconds();
    }
    else if (Step == EAthenaGamePhaseStep::GetWarmup())
    {
        UpdateWarmup(GameMode, *Watch);
    }
    else if (Step == EAthenaGamePhaseStep::GetGetReady())
    {
        StartBotMatchAircraftBeforeWarmupEnd(GameMode, *Watch, GameState, World->GetTimeSeconds());
    }
}

// A new game phase: the server keeps its room and length up, and the backend hears of it at once (after the report
// that is out, if one is). The storm starting rolls the match's Storm Destruction.
static void WarmupPhaseChanged(AFortGameModeAthena* GameMode)
{
    TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode);
    if (!Watch)
    {
        return;
    }
    RollMegaStorm(GameMode, *Watch);
    UpdateWarmup(GameMode, *Watch);
    if (Watch->bAsking)
    {
        Watch->bReportAgain = true;
        return;
    }
    ReportWarmupNow(GameMode);
}

void AFortGameModeAthena::StartWarmupReports()
{
#if WITH_SERVER_CODE
    // Core-Backend #122: the admin panel's warmup length and late joining. The warmup lasts the game mode's
    // WarmupCountdownDuration, a config value no match option sets (1.9's OnGivenMatchAssignment, 0x42D2B0, reads only
    // match.option.warmupRequiredPlayerCount; 1.9.1's, 0x42CF40, adds customKey, isMatchStatsDisabled and
    // isProgressionDisabled). And the matchmaking service can't add players to a match: the server's MMS client knows
    // only Registered, AssignMatch and UnassignMatch (0x3BF2730), takes an AssignMatch only while Registered, and
    // leaves the service once its match is assigned (0x709370). So the server asks the backend (POST
    // matchmakingservice/warmup) from its world's start and sets the warmup's length; with late joining on it opens
    // its match during the warmup, reports its players and time left every second so the backend sends it the parties
    // that queue, and gives each of them a team.
    Warmup = MakeShared<FWarmupWatch, ESPMode::ThreadSafe>();
    Warmup->GameMode = FWeakObjectPtr(this);
    UpdateWarmup(this, *Warmup);
    CheckSessionRoom(this);
    ReportWarmupNow(this);
#endif
}

// How long after each answer a match asks for the calendar's revision again. Epic's calendar changed only on its
// own schedule, which a running match fetched again at the calendar's cacheExpire; Core-Backend's admin panel
// changes it whenever an admin does, and the backend has no way to tell the server, so the server asks.
static constexpr float EventCalendarAskInterval = 5.0f;
namespace
{

    struct FEventCalendarWatch
    {
        FWeakObjectPtr GameMode;
        bool bAsking = false;
        // The backend has no such route (one from before it): it isn't asked again.
        bool bUnsupported = false;
        // The revision of the calendar the server last fetched (empty until the first answer).
        FString Revision;
        FTimerHandle AskTimer;
    };
}

// This world's (AskEventCalendarRevision).
static TSharedPtr<FEventCalendarWatch, ESPMode::ThreadSafe> EventCalendar;

void AFortGameModeAthena::AskEventCalendarRevision()
{
#if WITH_SERVER_CODE
    if (!AFortGameState::FindStaticFunction_Client_RefreshEventCalendar())
    {
        return;
    }
    if (!EventCalendar || EventCalendar->GameMode.Get() != this)
    {
        EventCalendar = MakeShared<FEventCalendarWatch, ESPMode::ThreadSafe>();
        EventCalendar->GameMode = FWeakObjectPtr(this);
    }
    const TSharedPtr<FEventCalendarWatch, ESPMode::ThreadSafe> Watch = EventCalendar;
    if (Watch->bAsking || Watch->bUnsupported)
    {
        return;
    }
    Watch->bAsking = true;
    Watch->AskTimer.Invalidate();
    BackendRequest::GetJson(L"event calendar revision", L"/fortnite/api/game/v2/calendar/revision",
        FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret, [Watch](uint32_t Status, const FString& Body)
    {
        FString Revision = Status == 200 ? BackendRequest::JsonField(Body, L"revision") : FString();
        GameThread::Enqueue([Watch, Status, Body, Revision = MoveTemp(Revision)]()
        {
            Watch->bAsking = false;
            AFortGameModeAthena* Athena = static_cast<AFortGameModeAthena*>(Watch->GameMode.Get());
            if (!Athena || EventCalendar != Watch)
            {
                return;
            }
            if (Status == 404)
            {
                Watch->bUnsupported = true;
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Event calendar: the backend has no calendar revision, so a running match fetches the calendar only at its cacheExpire"));
                return;
            }
            // The first answer is the calendar the server fetched as it started.
            const bool bChanged = !Revision.IsEmpty() && !Watch->Revision.IsEmpty() && !Revision.Equals(Watch->Revision);
            Watch->Revision = Revision.IsEmpty() ? Watch->Revision : Revision;
            AFortGameState* GameState = static_cast<AFortGameState*>(AthenaGameStateOf(Athena));
            if (bChanged && GameState && GameState->Client_RefreshEventCalendar())
            {
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Event calendar: the admin panel changed it, so the server and its players fetch it again"));
            }
            if (Status == 200)
            {
                FCorePapayaMeshRoot::HandleShows(Athena, Body);
            }
            SetGameModeTimer(Athena, Watch->AskTimer, EventCalendarAskInterval, [](AFortGameModeAthena* GameMode) { GameMode->AskEventCalendarRevision(); });
        });
    });
#endif
}

int32_t AFortGameModeAthena::GetMatchCapacity()
{
    return MatchCapacity(this);
}

int32_t AFortGameModeAthena::GetNumConnectedPlayers()
{
    return ConnectedAccounts(this).Num();
}

int32_t AFortGameModeAthena::GetPlayersPerTeam()
{
    UPartyBeaconState* State = BeaconStateOf(this);
    return State && State->NumPlayersPerTeam > 0 ? static_cast<int32_t>(State->NumPlayersPerTeam) : 0;
}

int32_t AFortGameModeAthena::GetNumTeams()
{
    UPartyBeaconState* State = BeaconStateOf(this);
    return State && State->NumTeams > 0 ? static_cast<int32_t>(State->NumTeams) : 0;
}

// The game state of a match whose HUD shows each team's players left (Epic's own bots, 11.00+); null for any other.
static AFortGameStateAthena* LargeTeamGameStateOf(const AFortGameModeAthena* GameMode)
{
    UWorld* const World = FCoreAthenaBotManager::HasNativePlayerBots() && GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState && AFortGameStateAthena::HasTeamXPlayersLeft() && AFortGameStateAthena::HasLargeTeamGame() && GameState->bIsLargeTeamGame ? GameState : nullptr;
}

bool AFortGameModeAthena::PlaceBotOnTeam(AFortPlayerStateAthena* PlayerState, AFortTeamInfo* Team, uint8_t SquadId)
{
#if WITH_SERVER_CODE
    if (!PlayerState || !Team || !Finder::ResolvePlaceBotOnTeamLive())
    {
        return false;
    }
    Natives::AFortGameModeAthena_PlaceBotOnTeam(this, PlayerState, Team, SquadId);
    return true;
#else
    return false;
#endif
}

int32_t* AFortGameModeAthena::GetTeamAlivePlayersData() const
{
    return Member_TeamAlivePlayersArray.IsAvailable() ? Reflection::AccessMember<TArray<int32_t>>(this, Member_TeamAlivePlayersArray).GetData()
        : &Reflection::AccessMember<int32_t>(this, Member_TeamAlivePlayers);
}

int32_t AFortGameModeAthena::GetNumTeamAlivePlayers() const
{
    constexpr int32_t MaxTeams = 100;
    return Member_TeamAlivePlayersArray.IsAvailable() ? Reflection::AccessMember<TArray<int32_t>>(this, Member_TeamAlivePlayersArray).Num() : MaxTeams;
}

int32_t AFortGameModeAthena::GetTeamAlivePlayers(int32_t TeamIndex) const
{
    return TeamIndex >= 0 && TeamIndex < GetNumTeamAlivePlayers() ? GetTeamAlivePlayersData()[TeamIndex] : 0;
}

bool AFortGameModeAthena::AddTeamAlivePlayers(int32_t TeamIndex, int32_t Count)
{
    if (TeamIndex < 0 || TeamIndex >= GetNumTeamAlivePlayers())
    {
        return false;
    }
    GetTeamAlivePlayersData()[TeamIndex] += Count;
    return true;
}

void AFortGameModeAthena::UpdateTeamXPlayersLeft()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = HasTeamAlivePlayers() ? LargeTeamGameStateOf(this) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || !UFortPlaylistAthena::HasTeamSizes())
    {
        return;
    }
    TArray<int32_t>& TeamXPlayersLeft = GameState->GetMember_TeamXPlayersLeft();
    const int32_t Teams = FMath::Clamp(static_cast<int32_t>(Playlist->MaxTeamCount), 0, 100);
    if (TeamXPlayersLeft.Num() < Teams)
    {
        TeamXPlayersLeft.AddZeroed(Teams - TeamXPlayersLeft.Num());
    }
    bool bChanged = false;
    for (int32_t Index = 0; Index < TeamXPlayersLeft.Num(); ++Index)
    {
        const int32_t PlayersLeft = GetTeamAlivePlayers(Index);
        bChanged = bChanged || TeamXPlayersLeft[Index] != PlayersLeft;
        TeamXPlayersLeft[Index] = PlayersLeft;
    }
    if (bChanged)
    {
        GameState->ForceNetUpdate();
    }
#endif
}

FString AFortGameModeAthena::DescribeTeamXPlayersLeft() const
{
    FString Text;
    if (AFortGameStateAthena* const GameState = LargeTeamGameStateOf(this))
    {
        for (const int32_t PlayersLeft : GameState->GetMember_TeamXPlayersLeft())
        {
            Text += FString::Printf(TEXT("%s%d"), Text.IsEmpty() ? TEXT(", ") : TEXT(" : "), PlayersLeft);
        }
        Text += Text.IsEmpty() ? TEXT("") : TEXT(" on the teams");
    }
    return Text;
}

TArray<TPair<uint8_t, FString>> AFortGameModeAthena::GetTeamReservations()
{
    TArray<TPair<uint8_t, FString>> Players;
    UPartyBeaconState* State = UPartyBeaconState::IsReflected() ? BeaconStateOf(this) : nullptr;
    if (!State)
    {
        return Players;
    }
    const int32_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    const TStructArray<FPartyReservation>& Reservations = State->GetMember_Reservations();
    for (int32_t Index = 0; Index < Reservations.Num(); ++Index)
    {
        const FPartyReservation& Reservation = Reservations[Index];
        if (Reservation.TeamNum < 0 || FirstTeam + Reservation.TeamNum > 0xFF)
        {
            continue;
        }
        const TStructArray<FPlayerReservation>& Members = Reservation.GetMember_PartyMembers();
        for (int32_t Member = 0; Member < Members.Num(); ++Member)
        {
            if (Members[Member].UniqueId.IsValid())
            {
                Players.Add({ static_cast<uint8_t>(FirstTeam + Reservation.TeamNum), Members[Member].UniqueId.ToString() });
            }
        }
    }
    return Players;
}

// The game mode whose playlist's tables ApplyPlaylistDataTables last copied over the default ones, and that playlist.
static FWeakObjectPtr TablesGameMode;
static int32_t TablesPlaylistId = -1;
// The loot tables that playlist copied over the default ones.
static TPair<UDataTable*, UDataTable*> TablesLoot;
// The game mode whose vending machines wait for the match's playlist (UpdateLootForBuildingContainers).
static FWeakObjectPtr VendingGameMode;

static void SpawnMapVendingMachines(AFortGameModeAthena* GameMode)
{
    AFortAthenaMapInfo* MapInfo = AFortAthenaMapInfo::StaticClass() && AFortAthenaMapInfo::HasVendingMachines() ? FindMapInfo(GameMode->GetWorld()) : nullptr;
    if (MapInfo)
    {
        MapInfo->UpdateVendingMachines();
        MapInfo->UpdateWeaponUpgradeMachines();
    }
}

// The vending machines that waited for the match's playlist roll now, from the world's tables as they are.
static void SpawnWaitingVendingMachines(AFortGameModeAthena* GameMode, const FString& Why)
{
    if (VendingGameMode.Get() != GameMode)
    {
        return;
    }
    VendingGameMode = FWeakObjectPtr();
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the vending machines roll %s"), *Why);
    SpawnMapVendingMachines(GameMode);
}
namespace
{

    // The default Athena loot tables' rows, copied before any playlist's tables replaced them. From 3.5 ApplyPlaylistDataTables
    // (3.5.1 0x9DC890) empties AthenaLootTierData_Client and AthenaLootPackages_Client and copies the playlist's rows in
    // (UDataTable::CreateTableFromOtherTable, 0x20FA4F0, which starts with EmptyTable, 0x20FE5E0); from 5.21 it leaves
    // them alone and the rolls read the playlist's own tables (AFortGameMode::GetLootTierDataTables). A playlist's tables
    // are older copies of the defaults: none has 4.0's Hop Rocks (Loot_ForagedItem_GravityRocks) or meteor drops, and
    // Blitz has no vending or llama loot. Their rows come back from the defaults for the tier groups (and loot packages)
    // the playlist's tables have none of, so nothing rolls into nothing (#291, #292); the playlist's own groups stay its.
    struct FDefaultLootRows
    {
        const wchar_t* Path;
        UScriptStruct* Struct = nullptr;
        TArray<TPair<FName, uint8_t*>> Rows;
    };
}

static FDefaultLootRows DefaultTierRows{ L"/Game/Items/Datatables/AthenaLootTierData_Client.AthenaLootTierData_Client" };
static FDefaultLootRows DefaultPackageRows{ L"/Game/Items/Datatables/AthenaLootPackages_Client.AthenaLootPackages_Client" };
static FDefaultLootRows DefaultRangedWeaponRows{ L"/Game/Athena/Items/Weapons/AthenaRangedWeapons.AthenaRangedWeapons" };

// The tier groups MergeDefaultLootRows gave a table. The tables are rooted (RolledLootTable) and keep the rows for the
// process, so these stay too.
static TArray<TPair<UDataTable*, FName>> AddedDefaultTierGroups;

// The playlists' tables are in the game state's CurrentPlaylistData from 3.5; before it (PlaylistDataTables) they
// keep the game's own rows.
static bool MergesDefaultLootRows()
{
    return !AFortGameModeAthena::HasPlaylistDataTables() && AFortGameStateAthena::HasCurrentPlaylist();
}

// Roots the objects a copied row points at (a weapon's WeaponDurabilityRarity table and charge curve): the garbage collector
// doesn't see the copies.
static void RootRowObjects(UScriptStruct* Struct, const void* Row)
{
    for (TFieldIterator<UObjectProperty> It(Struct); It; ++It)
    {
        UObject* const Object = It->GetObjectPropertyValue(It->ContainerPtrToValuePtr<void>(Row));
        if (Object && !Object->IsRooted())
        {
            Object->AddToRoot();
        }
    }
    for (TFieldIterator<UStructProperty> It(Struct); It; ++It)
    {
        RootRowObjects(It->Struct, It->ContainerPtrToValuePtr<void>(Row));
    }
}

// Copies the default tables' rows, once per process, before the first playlist's tables replace them.
static void TakeDefaultLootRows()
{
    static bool bTaken = false;
    if (bTaken || !MergesDefaultLootRows())
    {
        return;
    }
    bTaken = true;
    for (FDefaultLootRows* Defaults : { &DefaultTierRows, &DefaultPackageRows, &DefaultRangedWeaponRows })
    {
        UDataTable* Table = LoadObject<UDataTable>(nullptr, Defaults->Path);
        UScriptStruct* Struct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
        if (!Struct)
        {
            continue;
        }
        Defaults->Struct = Struct;
        for (auto& Pair : Table->GetRowMap())
        {
            uint8_t* Copy = static_cast<uint8_t*>(FMemory::Malloc(Struct->GetStructureSize()));
            Struct->InitializeStruct(Copy);
            Struct->CopyScriptStruct(Copy, Pair.Value);
            Defaults->Rows.Add({ Pair.Key, Copy });
            if (Defaults == &DefaultRangedWeaponRows)
            {
                RootRowObjects(Struct, Copy);
            }
        }
    }
}

// ApplyPlaylistDataTables (14.10 0x1F87CC0) empties AthenaRangedWeapons for the rows of the playlist's RangedWeapons too, and
// 14.10's AthenaCompositeARW_Infiltration (Playlist_Infiltration, Payload's, Playlist_Cobalt_Squads_P_Respawn, Playlist_Respawn_Op_16)
// has neither rows nor ParentTables: every gun of the match had a magazine of 0. Its other tables (game data, resource rates)
// have their rows. The default rows are a fallback: if Epic's server had rows of the mode's own, they aren't in the build.
static void RestoreRangedWeaponRows(int32_t PlaylistId)
{
    UDataTable* const Table = DefaultRangedWeaponRows.Rows.Num() > 0 ? LoadObject<UDataTable>(nullptr, DefaultRangedWeaponRows.Path) : nullptr;
    if (!Table || Table->GetRowMap().Num() > 0 || static_cast<UScriptStruct*>(Table->RowStruct) != DefaultRangedWeaponRows.Struct)
    {
        return;
    }
    for (const auto& [RowName, Row] : DefaultRangedWeaponRows.Rows)
    {
        if (uint8_t* const NewRow = Table->AddRow(RowName))
        {
            DefaultRangedWeaponRows.Struct->CopyScriptStruct(NewRow, Row);
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: playlist %d's ranged weapon table is empty, the default's %d rows are back"), PlaylistId, Table->GetRowMap().Num());
}

// The table the match's loot rolls read: from 5.21 the playlist's own (PlaylistTable, which the game mode's
// GetLootTierDataTables gives them), before that the default one its rows were copied into.
static UDataTable* RolledLootTable(const FDefaultLootRows& Defaults, UDataTable* PlaylistTable)
{
    if (!Defaults.Struct)
    {
        return nullptr;
    }
    UDataTable* Table = AFortGameMode::HasLootDataTables() && PlaylistTable ? PlaylistTable : LoadObject<UDataTable>(nullptr, Defaults.Path);
    // The rows added to it stay only while it does (#218).
    if (Table && !Table->IsRooted())
    {
        Table->AddToRoot();
    }
    return Table;
}

// Adds back the default rows whose key (a tier row's TierGroup, a package row's LootPackageID) Table has no row of, but LeftOut's.
template <class RowType, class KeyOf>
static int32_t MergeDefaultRows(const FDefaultLootRows& Defaults, UDataTable* Table, KeyOf Key, FName LeftOut = FName())
{
    if (!Table || static_cast<UScriptStruct*>(Table->RowStruct) != Defaults.Struct)
    {
        return 0;
    }
    TSet<FName> Present;
    if (!LeftOut.IsNone())
    {
        Present.Add(LeftOut);
    }
    for (auto& Pair : Table->GetRowMap())
    {
        Present.Add(Key(*reinterpret_cast<RowType*>(Pair.Value)));
    }
    int32_t Added = 0;
    for (const auto& [RowName, Row] : Defaults.Rows)
    {
        if (Present.Contains(Key(*reinterpret_cast<RowType*>(Row))) || Table->FindRowUnchecked(RowName))
        {
            continue;
        }
        if (uint8_t* NewRow = Table->AddRow(RowName))
        {
            Defaults.Struct->CopyScriptStruct(NewRow, Row);
            ++Added;
        }
    }
    return Added;
}

// The Helicarrier's 136 spawners (Tiered_Athena_FloorLoot_Warmup) roll Loot_AthenaFloorLoot_Warmup. Marvel Knockout's, Takeover's and
// Standoff's own tables (14.60 OverrideLootTierData_Cobalt, HighTower_Hydro's and HighTower's OverrideLootTierData) have no row
// of it, and their Loot_AthenaFloorLoot weighs 0: no floor loot anywhere. Of 14.60's playlists only theirs have the meteors'
// Loot_HighTowerMeteorDrop_ groups. A Knockout table without them is known by its mutator, there before the tables are merged.
static FName WarmupGroupLeftOut(const AFortGameModeAthena* GameMode, UDataTable* TierTable)
{
#if WITH_SERVER_CODE
    if (!TierTable || static_cast<UScriptStruct*>(TierTable->RowStruct) != DefaultTierRows.Struct)
    {
        return FName();
    }
    static const FName FloorLoot(L"Loot_AthenaFloorLoot");
    bool bHasFloorLoot = false;
    bool bMarvel = AFortAthenaMutator_CobaltHighTower::GetCurrent(GameMode) != nullptr;
    for (auto& Pair : TierTable->GetRowMap())
    {
        const FFortLootTierData* const Row = reinterpret_cast<const FFortLootTierData*>(Pair.Value);
        const FName TierGroup = Row->TierGroup;
        bMarvel = bMarvel || TierGroup.ToString().StartsWith(L"Loot_HighTowerMeteorDrop_");
        if (TierGroup == FloorLoot)
        {
            if (static_cast<float>(Row->Weight) > 0.0f)
            {
                return FName();
            }
            bHasFloorLoot = true;
        }
    }
    return bMarvel && bHasFloorLoot ? FName(L"Loot_AthenaFloorLoot_Warmup") : FName();
#else
    return FName();
#endif
}

// PlaylistTables: the playlist's own loot tables (PlaylistLootTables).
static void MergeDefaultLootRows(const AFortGameModeAthena* GameMode, int32_t PlaylistId, const TPair<UDataTable*, UDataTable*>& PlaylistTables)
{
    if (!MergesDefaultLootRows())
    {
        return;
    }
    UDataTable* const TierTable = RolledLootTable(DefaultTierRows, PlaylistTables.Key);
    TSet<FName> OwnTierGroups;
    if (TierTable && static_cast<UScriptStruct*>(TierTable->RowStruct) == DefaultTierRows.Struct)
    {
        for (auto& Pair : TierTable->GetRowMap())
        {
            OwnTierGroups.Add(static_cast<FName>(reinterpret_cast<const FFortLootTierData*>(Pair.Value)->TierGroup));
        }
    }
    const int32_t Tiers = MergeDefaultRows<FFortLootTierData>(DefaultTierRows, TierTable,
        [](FFortLootTierData& Row) { return static_cast<FName>(Row.TierGroup); }, WarmupGroupLeftOut(GameMode, TierTable));
    if (Tiers > 0)
    {
        for (auto& Pair : TierTable->GetRowMap())
        {
            const FName TierGroup = reinterpret_cast<const FFortLootTierData*>(Pair.Value)->TierGroup;
            if (!OwnTierGroups.Contains(TierGroup))
            {
                OwnTierGroups.Add(TierGroup);
                AddedDefaultTierGroups.Add({ TierTable, TierGroup });
            }
        }
    }
    const int32_t Packages = MergeDefaultRows<FFortLootPackageData>(DefaultPackageRows, RolledLootTable(DefaultPackageRows, PlaylistTables.Value),
        [](FFortLootPackageData& Row) { return static_cast<FName>(Row.LootPackageID); });
    if (Tiers > 0 || Packages > 0)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: playlist %d's loot tables get %d loot tier and %d loot package rows of the defaults, for the tier groups and packages they have none of"), PlaylistId, Tiers, Packages);
    }
}

// Whether a playlist table of Composite's parents, past the default one, has a row of TierGroup.
static bool OverrideTablesHaveTierGroup(UCompositeDataTable* Composite, FName TierGroup)
{
    TArray<UDataTable*>& Parents = Composite->ParentTables;
    for (int32_t Index = 0; Index < Parents.Num(); ++Index)
    {
        UDataTable* Parent = Parents[Index];
        if (!Parent || Parent->GetPathName() == DefaultTierRows.Path || !static_cast<UScriptStruct*>(Parent->RowStruct)
            || !static_cast<UScriptStruct*>(Parent->RowStruct)->IsChildOf(FFortLootTierData::StaticStruct()))
        {
            continue;
        }
        for (auto& Pair : Parent->GetRowMap())
        {
            const FFortLootTierData* Row = reinterpret_cast<const FFortLootTierData*>(Pair.Value);
            if (Row && static_cast<FName>(Row->TierGroup) == TierGroup)
            {
                return true;
            }
        }
    }
    return false;
}

// Whether a playlist's plain loot tier table has rows of TierGroup of its own, not the defaults' MergeDefaultLootRows added.
static bool PlainTableHasTierGroup(UDataTable* Table, FName TierGroup)
{
    for (const TPair<UDataTable*, FName>& Added : AddedDefaultTierGroups)
    {
        if (Added.Key == Table && Added.Value == TierGroup)
        {
            return false;
        }
    }
    for (auto& Pair : Table->GetRowMap())
    {
        if (static_cast<FName>(reinterpret_cast<const FFortLootTierData*>(Pair.Value)->TierGroup) == TierGroup)
        {
            return true;
        }
    }
    return false;
}

// Season 12's faction chests (Tiered_Chest_Athena_FactionChest(_NoLocks): EgoLootTier, AlterLootTier, NeutralLootTier)
// search Loot_AthenaTreasure_Blue / _Red / _White once their faction is set. Epic's One Shot data (12.00 to 12.21,
// Playlist_Low_*: AthenaCompositeLTD_Low = AthenaLootTierData_Client + Low/OverrideLootTierData) overrides
// Loot_AthenaTreasure with snipers but never covered the faction groups, so those chests kept the default rows'
// pistols and ARs. The owner ruled it a bug (#1083) and asked for the playlist's sniper treasure there: a faction group
// the playlist's own override tables have no row of rolls their Loot_AthenaTreasure when they override that. Default
// playlists, whose tables override nothing, and builds without composite tables keep the group. Unvaulted's table is a
// plain one (13.30 Playlist_Unvaulted_*: 9 tier groups, no faction ones), so MergeDefaultLootRows gave those chests the
// season's own weapons: a group it added rolls the table's Loot_AthenaTreasure the same way.
static FName RedirectFactionTreasureGroup(const AFortGameModeAthena* GameMode, FName TierGroup)
{
    static const wchar_t* const FactionPrefix = L"Loot_AthenaTreasure_";
    if (TierGroup.IsNone() || TablesGameMode.Get() != GameMode || !TablesLoot.Key || !UCompositeDataTable::HasParentTables())
    {
        return TierGroup;
    }
    const FString GroupName = TierGroup.ToString();
    if (!GroupName.StartsWith(FactionPrefix, ESearchCase::CaseSensitive))
    {
        return TierGroup;
    }
    UCompositeDataTable* const Composite = TablesLoot.Key->IsA(UCompositeDataTable::StaticClass()) ? static_cast<UCompositeDataTable*>(TablesLoot.Key) : nullptr;
    if (!Composite && static_cast<UScriptStruct*>(TablesLoot.Key->RowStruct) != DefaultTierRows.Struct)
    {
        return TierGroup;
    }
    const auto HasTierGroup = [Composite](FName Group)
    {
        return Composite ? OverrideTablesHaveTierGroup(Composite, Group) : PlainTableHasTierGroup(TablesLoot.Key, Group);
    };
    const FString BaseName = GroupName.Left(static_cast<int32_t>(wcslen(FactionPrefix)) - 1);
    const FName BaseGroup(*BaseName, FNAME_Find);
    if (BaseGroup.IsNone() || HasTierGroup(TierGroup) || !HasTierGroup(BaseGroup))
    {
        return TierGroup;
    }
    static TSet<FName> Logged;
    if (!Logged.Contains(TierGroup))
    {
        Logged.Add(TierGroup);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: playlist %d's own loot tables have %s but not %s, so its chests roll %s"), TablesPlaylistId,
            *BaseName, *GroupName, *BaseName);
    }
    return BaseGroup;
}

// The loot tables PlaylistId's PlaylistDataTables entry copies over the default ones (none: the defaults).
static TPair<UDataTable*, UDataTable*> PlaylistLootTables(AFortGameModeAthena* GameMode, int32_t PlaylistId)
{
    if (!AFortGameModeAthena::HasPlaylistDataTables())
    {
        // 3.5: ApplyPlaylistDataTables (3.5.1 0x9DC890) loads the game state's CurrentPlaylistData's tables.
        AFortGameStateAthena* GameState = AFortGameStateAthena::HasCurrentPlaylist() ? AthenaGameStateOf(GameMode) : nullptr;
        UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
        if (Playlist && Playlist->PlaylistId == PlaylistId)
        {
            return { Playlist->LootTierData.LoadSynchronous(), Playlist->LootPackages.LoadSynchronous() };
        }
        return { nullptr, nullptr };
    }
    TStructArray<FAthenaPlaylistDataTableSet>& Sets = GameMode->PlaylistDataTables;
    for (int32_t Index = 0; Index < Sets.Num(); ++Index)
    {
        FAthenaPlaylistDataTableSet& Set = Sets[Index];
        if (FAthenaPlaylistDataTableSet::HasPlaylistId())
        {
            if (Set.PlaylistId == PlaylistId)
            {
                return { Set.LootTierData, Set.LootPackages };
            }
            continue;
        }
        // 3.0: ApplyPlaylistDataTables (3.0 0x99AB50) reads the playlist class's default object.
        UClass* PlaylistClass = FAthenaPlaylistDataTableSet::HasFortAthenaPlaylistClass() ? Set.FortAthenaPlaylistClass : nullptr;
        AFortAthenaPlaylistBase* Playlist = PlaylistClass && PlaylistClass->IsChildOf(AFortAthenaPlaylistBase::StaticClass())
            ? static_cast<AFortAthenaPlaylistBase*>(PlaylistClass->GetDefaultObject()) : nullptr;
        if (Playlist && Playlist->PlaylistId == PlaylistId)
        {
            return { Playlist->LootTierData, Playlist->LootPackages };
        }
    }
    return { nullptr, nullptr };
}

// The playlist whose tables ApplyPlaylistDataTables copies now: the game mode's CurrentPlaylistId, and from 3.5 the
// game state's CurrentPlaylistData (-1 while it has none, when it copies nothing). The game state has it only from
// the match's assignment on: OnGivenMatchAssignment (3.5.1 0x9EF530) calls SetCurrentPlaylistId (0x9FA020) with the
// game mode's CurrentPlaylistId, which looks it up in the game mode's PlaylistManager, and its assets load before
// OnPlaylistDataLoadCompleted (0x9EFE50) has the game mode apply its tables. So on 3.5 CurrentPlaylistId changed
// before the tables could, the watcher took the default tables for 50v50 v2's (#260), and its world kept the
// default loot.
static int32_t AppliedPlaylistId(AFortGameModeAthena* GameMode)
{
    if (AFortGameModeAthena::HasPlaylistDataTables() || !AFortGameStateAthena::HasCurrentPlaylist())
    {
        return GameMode->CurrentPlaylistId;
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist ? static_cast<int32_t>(Playlist->PlaylistId) : -1;
}

// The aircraft paths are the match's playlist's. The world's playlist built them: OnPlaylistDataLoaded (4.1 0xA2F500)
// builds the map info's FlightInfos (0xA2B8F0) once, while bFlightPathInitialized is false, and sets it, and the world
// starts on the map URL's playlist, the match's coming with its assignment. The paths are one per team with
// OpposingAirCraftForEachTeam (AirCraftBehavior 1, which SetCurrentPlaylistId, 0xA6DD20, gives playlists 50 and 11,
// with TeamCount the playlist's MaxTeamCount), else one, and StartAircraftPhase (0xA3B530) spawns TeamCount aircraft
// with no check that a path is there: each takes FlightInfos[its index] (0xA3A830). So 50v50 v2 had one path for two
// buses (#295): the second took memory past the array, never reached its drop zone, and OnAircraftEnteredDropZone
// (0xA2E350) unlocks the aircraft (bAircraftIsLocked, which the jump checks, 0xA2C750) only once every aircraft has,
// so nobody could jump until the first bus dropped everyone; nor did the match reach SafeZones, which
// OnAircraftExitedDropZone (0xA2E400) starts once every aircraft has left its drop zone, so the HUD's timer (0xA740D0)
// stayed at the aircraft phase's 0:00. With the flag cleared the game builds them again, for the match's playlist and
// its game data, at the next OnPlaylistDataLoaded or at StartAircraftPhase (both empty FlightInfos first), as it does
// when the world starts on the match's playlist. From 3.5 (OpposingAirCraftForEachTeam): 3.5.1 to 4.1 have the same
// checks. 4.2's StartAircraftPhase (0xA28610) no longer builds them, and the next OnPlaylistDataLoaded may never come,
// so there the game's own build runs now (AFortGameModeAthena::InitializeFlightPath): the game state already has the
// match's playlist (AppliedPlaylistId reads it), its AirCraftBehavior and TeamCount with it.
static void RebuildFlightPathsFor(AFortGameModeAthena* GameMode, int32_t PlaylistId, int32_t WorldPlaylistId)
{
    if (WorldPlaylistId < 0 || !AFortGameModeAthena::HasFlightPathInitialized() || !AFortGameStateAthena::HasAircrafts() || !GameMode->bFlightPathInitialized)
    {
        return;
    }
    GameMode->bFlightPathInitialized = false;
    if (GameMode->InitializeFlightPath())
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the aircraft paths were built for playlist %d, so they are built again for the match's playlist %d"), WorldPlaylistId, PlaylistId);
        return;
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the aircraft paths were built for playlist %d, so the game builds them again for the match's playlist %d"), WorldPlaylistId, PlaylistId);
}

static void AddGameFeatureLootTable(FScriptArray& OutTables, const TAssetPtr<UDataTable>& SoftTable)
{
    UDataTable* const Table = SoftTable.LoadSynchronous();
    if (!Table)
    {
        return;
    }
    // The getters take only loaded tables, and a soft pointer doesn't keep one loaded.
    if (!Table->IsRooted())
    {
        Table->AddToRoot();
    }
    const int32_t Index = OutTables.AddZeroed(1, sizeof(FSoftObjectPtr));
    FSoftObjectPtr* const Element = new (static_cast<FSoftObjectPtr*>(OutTables.GetData()) + Index) FSoftObjectPtr(SoftTable);
    Element->WeakPtr = reinterpret_cast<const UObject*>(Table);
}

// The game applies a playlist's tables once and Core again for the match's playlist (ApplyMatchPlaylist). The first time changes AthenaGameData,
// so every composite on it fills itself again, and tells the composites on it as it is emptied, before it has its rows: a GameData whose
// parent is a composite too is left with its own rows alone. The second time then took AthenaGameData's 2920 rows and gave it 109: Snowdown
// Shuffle's Shockwave (15.10, AthenaCompositeGD_PhosphorusWipeout on AthenaCompositeGD_Phosphorus) had no storm circles, and its warmup ended
// in no phase. So such a table is filled from its parents, which have their rows by now.
static void UpdateNestedGameData(AFortGameModeAthena* GameMode)
{
    const AFortGameStateAthena* const GameState = UCompositeCurveTable::HasParentTables() && UFortPlaylistAthena::HasGameData() && AFortGameStateAthena::HasCurrentPlaylist()
        ? AthenaGameStateOf(GameMode) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    UCurveTable* const GameData = Playlist ? Playlist->GameData.LoadSynchronous() : nullptr;
    UCompositeCurveTable* const Composite = GameData && GameData->IsA(UCompositeCurveTable::StaticClass()) ? static_cast<UCompositeCurveTable*>(GameData) : nullptr;
    if (Composite && Composite->HasCompositeParent())
    {
        Composite->UpdateCachedRowMap(false);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s is filled from its parents again before it is applied"), *Composite->GetName());
    }
}

// The client build's ApplyPlaylistDataTables ends with the active plugins' data (14.00 0x26105C0) and an empty loop over
// it. Best guess of the loop: the plugins' tables for the playlist, which their data names by playlist tag (14.00's
// HighTower: the Stark drones' Loot_HighTowerDrone, Battle Royale's own Bramble Shield and Doom values). The world's
// containers have no group of theirs, so nothing is rolled again for them.
void AFortGameModeAthena::ApplyPlaylistDataTables()
{
#if WITH_SERVER_CODE
    const UFortGameFeaturePluginManager* const PluginManager = HasGameFeatureLootData() && UFortGameFeatureData::HasPlaylistTables() ? UFortGameFeaturePluginManager::Get() : nullptr;
    const AFortGameStateAthena* const GameState = PluginManager && AFortGameStateAthena::HasCurrentPlaylist() ? AthenaGameStateOf(this) : nullptr;
    const UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    const FGameplayTagContainer PlaylistTags = Playlist ? static_cast<FGameplayTagContainer>(Playlist->GameplayTagContainer) : FGameplayTagContainer();
    const TArray<UFortGameFeatureData*> GameFeatures = Playlist ? PluginManager->GetGameFeatureData() : TArray<UFortGameFeatureData*>();
    // Before the game's own, which ends with UCurveTable::InvalidateAllCachedCurves (14.00 0x4A32B00).
    for (const UFortGameFeatureData* const FeatureData : GameFeatures)
    {
        FeatureData->ApplyPlaylistGameData(PlaylistTags);
        FeatureData->ApplyPlaylistBaseTables(PlaylistTags);
    }
    UpdateNestedGameData(this);
    if (!Natives::bApplyPlaylistDataTablesOnGameState)
    {
        Natives::AFortGameModeAthena_ApplyPlaylistDataTables(this);
    }
    else if (AFortGameStateAthena* const AthenaGameState = AthenaGameStateOf(this))
    {
        reinterpret_cast<void (*)(AFortGameStateAthena*)>(Natives::AFortGameModeAthena_ApplyPlaylistDataTables)(AthenaGameState);
    }
    if (!PluginManager)
    {
        return;
    }
    // Every element is AddGameFeatureLootTable's, without a sub path to free, and the getters keep none of them.
    GameFeatureLootTierData.Empty();
    GameFeatureLootPackageData.Empty();
    for (const UFortGameFeatureData* const FeatureData : GameFeatures)
    {
        const FFortGameFeatureLootTableData& LootTables = FeatureData->GetLootTableData(PlaylistTags);
        AddGameFeatureLootTable(GameFeatureLootTierData, LootTables.LootTierData);
        AddGameFeatureLootTable(GameFeatureLootPackageData, LootTables.LootPackageData);
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the GameFeatures plugins add %d loot tier and %d loot package tables for %s"), GameFeatureLootTierData.Num(), GameFeatureLootPackageData.Num(),
        Playlist ? *Playlist->PlaylistNameText() : L"no playlist");
#endif
}

// The match's playlist, once its assignment gives the world another one than its tables are: the tables are
// applied (the game's ApplyPlaylistDataTables; the game mode's own call to it is the same rows), and the loot is
// rolled again with them before the players come. Only while the match is in its warmup or before.
static void ApplyMatchPlaylist(AFortGameModeAthena* Athena)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (TablesGameMode.Get() != Athena || !GameState || GameState->GamePhase >= EAthenaGamePhase::GetAircraft())
    {
        return;
    }
    const int32_t PlaylistId = AppliedPlaylistId(Athena);
    if (PlaylistId < 0)
    {
        return;
    }
    if (PlaylistId == TablesPlaylistId)
    {
        RestoreRangedWeaponRows(PlaylistId);
        ABuildingContainer::InitializeWaitingFloorLoot(Athena->GetWorld(), L"as the match's playlist loaded");
        return;
    }
    const int32_t Previous = TablesPlaylistId;
    TablesPlaylistId = PlaylistId;
    void SM1Begin(UWorld* World); // TEST ONLY
    SM1Begin(Athena->GetWorld());
    RebuildFlightPathsFor(Athena, PlaylistId, Previous);
    Athena->ApplyPlaylistDataTables();
    RestoreRangedWeaponRows(PlaylistId);
    const TPair<UDataTable*, UDataTable*> Tables = PlaylistLootTables(Athena, PlaylistId);
    MergeDefaultLootRows(Athena, PlaylistId, Tables);
    if (AFortGameMode::HasLootDataTables() && (Tables.Key || Tables.Value))
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the loot rolls read playlist %d's own tables (%s, %s), the game mode's GetLootTierDataTables and GetLootPackageDataTables give them"), PlaylistId,
            Tables.Key ? *Tables.Key->GetPathName() : L"default loot tiers", Tables.Value ? *Tables.Value->GetPathName() : L"default loot packages");
    }
    // 5.0+: the searches and floor loot pick this many times (Building/BuildingContainer.cpp, #357).
    if (UFortPlaylistAthena* Playlist = UFortPlaylistAthena::HasLootDropRounds() && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
        Playlist && Playlist->LootDropRounds > 1)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: playlist %d's loot drops %d rounds a search and floor loot spot"), PlaylistId, static_cast<int32_t>(Playlist->LootDropRounds));
    }
    // Epic's UpdateLootForBuildingContainers runs after each ApplyPlaylistDataTables; Core's second run is split: the
    // spawners roll again only for other loot tables, and the machines only if they waited for this playlist.
    const bool bOtherTables = Tables != TablesLoot;
    TablesLoot = Tables;
    if (bOtherTables)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match's playlist %d has other loot tables than playlist %d, so the world's loot is rolled again"), PlaylistId, Previous);
        ABuildingContainer::RollAthenaLootAgain(Athena->GetWorld());
        ABGAConsumableSpawner::SpawnWorldConsumables(Athena->GetWorld());
    }
    SpawnWaitingVendingMachines(Athena, FString::Printf(TEXT("from the match's playlist %d's tables"), PlaylistId));
    ABuildingContainer::InitializeWaitingFloorLoot(Athena->GetWorld(), L"as the match's playlist loaded");
}

// How often the match's playlist is looked for where the game state broadcasts nothing when it has it (before 4.4).
static constexpr float MatchPlaylistCheckInterval = 0.5f;
static constexpr float CreativeHubLogDelay = 30.0f;
// 11.10's props ask the calendar up to 3 s after the playlist is ready (Apollo_StandardCar_01's delays).
static constexpr float IslandEventLogDelay = 15.0f;
// The encounter's first obelisks and enemies are out by then.
static constexpr float IslandEncounterLogDelay = 45.0f;

// For the log only: what a Fortnitemares (HW2019 in 11.10's calendar) put on the island, all of it by the map's own
// Blueprints, the sky they chose and the encounter mutators' encounters. Nothing on a map with none of them. Before the
// match starts an encounter stays in state 2 (InitializingRiftManager) without rifts: it looks for their places once the
// navigation's InitialLock is gone, which UAthenaNavSystem releases as the match leaves WaitingToStart (11.10 0x114C910).
// The sky changes then too (BP_Dadbro_Scripting waits for the match to be ready).
static void ReportIslandEvent(AFortGameModeAthena* Athena, const wchar_t* When)
{
    struct FEventActor
    {
        const wchar_t* ClassName;
        const wchar_t* Text;
        int32_t Count = 0;
    };
    FEventActor EventActors[] = {
        { L"BP_HauntedObject_Rework_C", L"haunted furniture" },
        { L"BP_Deimos_PropSpawner_C", L"props with a zombie" },
        { L"BP_CalendarProps_C", L"groups of decorations" },
        // 9.30: the 14 Days of Summer's duck, which the day's BP_CalendarProps (EventFlag.Unvaulting.Day1 to Day14) spawns.
        { L"Prop_FDS_BigDucky_C", L"huge rubber duckies" },
        { L"Apollo_Ghost_Spawner_C", L"ghost spawners" },
    };
    FName Names[UE_ARRAY_COUNT(EventActors)];
    for (size_t Index = 0; Index < UE_ARRAY_COUNT(EventActors); ++Index)
    {
        Names[Index] = FName(EventActors[Index].ClassName, FNAME_Find);
    }
    UWorld* World = Athena->GetWorld();
    UClass* const EncounterClass = AFortAthenaMutator_Encounter::StaticClass();
    FString Encounters;
    int32_t Total = 0;
    int32_t Rifts = 0;
    int32_t Enemies = 0;
    // The classes that count for nothing here go first: asking each of the map's actors for its world costs more than the
    // walk itself (0.06 to 0.13 s on 13.00, three times a match).
    const UClass* OtherClass = nullptr;
    for (TObjectIterator<AActor> It; It; ++It)
    {
        AActor* Actor = *It;
        if (Actor->GetClass() == OtherClass)
        {
            continue;
        }
        const FName ClassName = Actor->GetClass()->GetFName();
        bool bCounts = (EncounterClass && Actor->IsA(EncounterClass)) || (ABuildingRift::StaticClass() && Actor->IsA(ABuildingRift::StaticClass()))
            || (AFortAIPawn::StaticClass() && Actor->IsA(AFortAIPawn::StaticClass()));
        for (const FName& Name : Names)
        {
            bCounts |= !Name.IsNone() && ClassName == Name;
        }
        if (!bCounts)
        {
            OtherClass = Actor->GetClass();
            continue;
        }
        if (Actor->GetWorld() != World || Actor->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || Actor->IsPendingKill())
        {
            continue;
        }
        for (size_t Index = 0; Index < UE_ARRAY_COUNT(EventActors); ++Index)
        {
            if (!Names[Index].IsNone() && ClassName == Names[Index])
            {
                ++EventActors[Index].Count;
                ++Total;
            }
        }
        if (EncounterClass && Actor->IsA(EncounterClass))
        {
            ++Total;
            UFortAIEncounterInfo* Encounter = static_cast<AFortAthenaMutator_Encounter*>(Actor)->CurrentEncounter;
            Encounters += Encounter ? FString::Printf(TEXT(", %s's encounter is in state %d with %d of %d rifts used"), *Actor->GetName(), static_cast<int32_t>(Encounter->EncounterState),
                static_cast<int32_t>(Encounter->NumRiftsUsed), static_cast<int32_t>(Encounter->NumRiftsToUse)) : FString::Printf(TEXT(", %s's encounter isn't started"), *Actor->GetName());
        }
        Rifts += ABuildingRift::StaticClass() && Actor->IsA(ABuildingRift::StaticClass()) ? 1 : 0;
        Enemies += AFortAIPawn::StaticClass() && Actor->IsA(AFortAIPawn::StaticClass()) ? 1 : 0;
    }
    if (Total == 0)
    {
        return;
    }
    FString Text;
    for (const FEventActor& EventActor : EventActors)
    {
        Text += FString::Printf(TEXT("%s%d %s"), Text.IsEmpty() ? TEXT("") : TEXT(", "), EventActor.Count, EventActor.Text);
    }
    AFortGameState* GameState = reinterpret_cast<AFortGameState*>(AthenaGameStateOf(Athena));
    UObject* TimeOfDayManager = GameState ? reinterpret_cast<UObject*>(static_cast<AFortTimeOfDayManager*>(GameState->FortTimeOfDayManager)) : nullptr;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the island's event, %s: %s%s; %d rifts and %d AI pawns in the world; sky %s"), When, *Text, *Encounters, Rifts, Enemies, TimeOfDayManager ? *TimeOfDayManager->GetClass()->GetName() : L"none");
}

// Before 4.4: Epic applies the match's playlist's tables in the game mode's OnGivenMatchAssignment (to 3.3) or its
// OnPlaylistDataLoaded (3.5 to 4.2), virtual functions the game session and the game state call, which those builds
// keep (Core doesn't hook intact code), and the game state broadcasts nothing then: OnCurrentPlaylistLoaded comes with
// 4.4. The match's playlist is CurrentPlaylistId once the matchmaking service's assignment is being handled
// (HandlingMatchAssignment), but OnGivenMatchAssignment runs only when the server has answered it (Finished), some
// 20 s later on 2.4.2; from 3.5 the tables wait for the game state's playlist (AppliedPlaylistId). So until the warmup
// ends the playlist is looked for every MatchPlaylistCheckInterval, and applied as soon as it is there, so the loot is
// rolled again before the players come. The bus leaving with no playlist rolls the vending machines from the
// default tables (HandleGamePhaseChanged).
static void CheckMatchPlaylist(AFortGameModeAthena* Athena)
{
    FMatchEvents& Events = MatchEventsOf(Athena);
    Events.PlaylistTimer.Invalidate();
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (TablesGameMode.Get() != Athena || !GameState || GameState->GamePhase >= EAthenaGamePhase::GetAircraft())
    {
        return;
    }
    ApplyMatchPlaylist(Athena);
    SetGameModeTimer(Athena, Events.PlaylistTimer, MatchPlaylistCheckInterval, &CheckMatchPlaylist);
}

// The playlist's Supply Llamas, once its additional levels are in, so that none is put where one of their buildings comes:
// their streaming starts with the playlist's own load, and OnCurrentPlaylistLoaded doesn't wait for it. Else as the warmup
// starts (ReadyToStartMatch waits for those levels), or at the bus.
static void SpawnPlaylistLlamas(AFortGameModeAthena* Athena)
{
    FMatchEvents& Events = MatchEventsOf(Athena);
    const AFortGameStateAthena* const GameState = AthenaGameStateOf(Athena);
    if (!GameState || Events.PlaylistRolledFor < 0 || Events.bPlaylistSpawnedLlamas)
    {
        return;
    }
    if (!GameState->AreAllAdditionalPlaylistLevelsVisible())
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the Supply Llamas wait for the playlist's additional levels"));
        return;
    }
    SpawnMapLlamas(Athena);
    Events.bPlaylistSpawnedLlamas = true;
}

// The chests, ammo boxes and Supply Llamas of the match's playlist, before its players come. Epic's calls are
// UpdateLootForBuildingContainers -> AFortAthenaMapInfo::UpdateBuildingContainerSpawns and OnPlaylistDataLoaded ->
// AFortAthenaMapInfo::SpawnLlamas (21.40), just before the broadcast this follows. At the bus they held the game thread
// 0.28 s as it set off (13.00: 2067 containers, 5 llamas). Containers of levels that are shown later (the playlist's own)
// roll at the bus. Not in Creative (Battle Lab too), whose bus phase keeps doing both.
static void SpawnMapItemsFromPlaylist(AFortGameModeAthena* Athena)
{
    FMatchEvents& Events = MatchEventsOf(Athena);
    const AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    if (!GameState || GameState->GamePhase >= EAthenaGamePhase::GetAircraft() || TablesGameMode.Get() != Athena || TablesPlaylistId < 0 || AFortPlayerControllerAthena::IsCreativeMatch(Athena))
    {
        return;
    }
    if (Events.PlaylistRolledFor >= 0)
    {
        if (Events.PlaylistRolledFor != TablesPlaylistId)
        {
            UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: the containers and llamas are playlist %d's, the match's is now %d"), Events.PlaylistRolledFor, TablesPlaylistId);
        }
        return;
    }
    Events.PlaylistRolledFor = TablesPlaylistId;
    if (Events.bSpawnPercentsWaitForAircraft)
    {
        TArray<ABuildingContainer*> Containers;
        int32_t Hidden = 0;
        for (ABuildingContainer* const Container : GetPlacedContainers(Athena->GetWorld()))
        {
            if (!IsInShownLevel(Container))
            {
                ++Hidden;
                continue;
            }
            Containers.Add(Container);
            Events.PlaylistRolledContainers.Add(FWeakObjectPtr(Container));
        }
        if (Hidden > 0)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d placed containers' levels aren't shown yet, they roll at the bus"), Hidden);
        }
        ApplySpawnPercents(Athena, MoveTemp(Containers));
    }
    SpawnPlaylistLlamas(Athena);
}

// The Fill mutators' floors. Their OnPlaylistLoaded (15.20 0x22946A0) spawns them in the same broadcast, and their
// OnGamePhaseChanged only starts them (InitialDelay, then the first step) as the aircraft starts.
template <typename TFunc>
static void ForEachFillFloor(AFortGameModeAthena* Athena, TFunc&& Func)
{
    const TArray<UObject*>* const Mutators = AFortAthenaMutator_Fill::StaticClass() ? Athena->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        AFortAthenaMutator_Fill* const Fill = Cast<AFortAthenaMutator_Fill>((*Mutators)[Index]);
        if (AAthenaFillFloor* const Floor = Fill ? static_cast<AAthenaFillFloor*>(Fill->LavaFloor) : nullptr)
        {
            Func(Floor, Fill);
        }
    }
}

static void SetUpFillFloors(AFortGameModeAthena* Athena)
{
    const AFortGameStateAthena* const GameState = AthenaGameStateOf(Athena);
    const bool bWarmup = GameState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
    ForEachFillFloor(Athena, [bWarmup](AAthenaFillFloor* Floor, AFortAthenaMutator_Fill* Fill)
    {
        Floor->PlaceOnApollo();
        Floor->SetStepOfPlainHeight();
        if (bWarmup)
        {
            Floor->HoldKillHeight(Fill, true);
        }
    });
}

// From 4.4, the tick after the game state's OnCurrentPlaylistLoaded.
static void AfterCurrentPlaylistLoaded(AFortGameModeAthena* Athena)
{
    MatchEventsOf(Athena).PlaylistTimer.Invalidate();
    ApplyMatchPlaylist(Athena);
    SpawnMapItemsFromPlaylist(Athena);
    SetUpFillFloors(Athena);
    UFortQuestManager::PrepareXPEventTable(Athena->GetWorld());
#if WITH_SERVER_CODE
    // 16.00+: where Epic's UFortAsyncAction_CurrentPlaylistReady would call it, with the playlist's loot tables in.
    AFortGameStateAthena* const GameState = AthenaGameStateOf(Athena);
    if (UFortGameStateComponent_Crafting* const Crafting = UFortGameStateComponent_Crafting::FindFor(GameState))
    {
        Crafting->OnPlaylistDataReady(GameState);
    }
#endif
}

namespace
{
    struct FTeamSwitchWatch
    {
        FWeakObjectPtr GameMode;
        // Each player state's team at the last check.
        TMap<const UObject*, uint8_t> Teams;
        bool bLoggedPlaylist = false;
    };
}

// This world's.
static FTeamSwitchWatch TeamSwitches;

// Playground's team switching (4.2 onwards; UFortPlaylistAthena's bAllowTeamSwitching). The switch is the game's:
// 5.10's AFortPlayerControllerAthena::SetTeam_Implementation (0xC0DD10) calls the game mode's ChangeTeam (slot 0xA80,
// 0xDC1310), whose AttemptChangeTeamInfoForController (0xDC1410) has SetTeamInfo (0xDE8240) take the controller out
// of the old AFortTeamInfo (RemoveFromTeam, 0xED0C00: TeamMembers and the AFortTeamPrivateInfo's entry) and into
// the new one (AddToTeam, 0xEB9120: TeamMembers, the player state's SetPlayerTeam with PlayerTeam, PlayerTeamPrivate
// and TeamIndex, and the new AFortTeamPrivateInfo's entry, whose health and shield the game mode's
// ReplicateHealthAndShield keeps up), then kills the pawn so the player comes back on the new team. Nothing in it
// changes the player state's SquadId, which the match assignment gave (each team's players in squad index + 1), and
// nothing in it broadcasts (the player state's OnRep_TeamIndex, 5.40 0xC60330, is the client's alone): so the switch
// is seen at the pawn's death (HandlePawnDied) and as the player comes back (OnPlayerPossessedPawn).
static bool HasTeamSwitching()
{
    return AFortPlayerStateAthena::HasSquadId() && UFortPlaylistAthena::HasAllowTeamSwitching() && AFortGameStateAthena::HasCurrentPlaylist();
}

// A player state the game moved to another team since the last check joins the new team's squad: a player's squad
// on it (else a bot's, else one no player state has), and the team's other player states without it (bots, whose
// own teams have none) join it too, as a Playground team is one squad (MaxSquads 1). Replicated at once, so the
// clients' OnRep_SquadId moves the player between squad bars.
static void CheckTeamSwitches(AFortGameModeAthena* GameMode)
{
    if (!HasTeamSwitching())
    {
        return;
    }
    FTeamSwitchWatch& Watch = TeamSwitches;
    if (Watch.GameMode.Get() != GameMode)
    {
        // Core's TMap can't be copied or moved, so the watch is reset field by field.
        Watch.Teams.Empty();
        Watch.bLoggedPlaylist = false;
        Watch.GameMode = FWeakObjectPtr(GameMode);
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || !Playlist->bAllowTeamSwitching)
    {
        Watch.Teams.Empty();
        return;
    }
    if (!Watch.bLoggedPlaylist)
    {
        Watch.bLoggedPlaylist = true;
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the playlist allows team switching, so a player who changes teams joins the new team's squad"));
    }
    const uint8_t Spectator = EFortTeam::GetSpectator();
    TArray<AFortPlayerStateAthena*> States;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        if (AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState)))
        {
            States.Add(AthenaState);
        }
    }
    bool bSwitched = false;
    for (AFortPlayerStateAthena* State : States)
    {
        const uint8_t Team = static_cast<uint8_t>(State->TeamIndex);
        const uint8_t* const KnownTeam = Watch.Teams.Find(State);
        const uint8_t Known = KnownTeam ? *KnownTeam : Spectator;
        const auto IsNonParticipant = [](AFortPlayerStateAthena* Other) { return UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(Other->GetOwner())); };
        if (!KnownTeam || Known == Team || Known == Spectator || Team == Spectator || IsNonParticipant(State))
        {
            continue;
        }
#if WITH_SERVER_CODE
        // 14.40's Midas' Revenge: a Shadow changes teams and stays in its squad, which is placed and wins together.
        // 16.40's ad hoc squads give the player its team and squad together.
        AController* const StateController = Cast<AController>(reinterpret_cast<UObject*>(State->GetOwner()));
        if (UArsenicCorePlayerComponent::FindFor(StateController) || UFortControllerComponent_AdHocSquads::FindFor(StateController))
        {
            continue;
        }
#endif
        bSwitched = true;
        const auto IsPlayer = [](AFortPlayerStateAthena* Other) { return Cast<APlayerController>(reinterpret_cast<UObject*>(Other->GetOwner())) != nullptr; };
        uint8_t Squad = 0;
        uint8_t BotSquad = 0;
        TSet<uint8_t> Used;
        for (AFortPlayerStateAthena* Other : States)
        {
            const uint8_t OtherSquad = static_cast<uint8_t>(Other->SquadId);
            if (Other == State || OtherSquad == 0)
            {
                continue;
            }
            Used.Add(OtherSquad);
            if (static_cast<uint8_t>(Other->TeamIndex) != Team || IsNonParticipant(Other))
            {
                continue;
            }
            uint8_t& Found = IsPlayer(Other) ? Squad : BotSquad;
            if (Found == 0)
            {
                Found = OtherSquad;
            }
        }
        Squad = Squad ? Squad : BotSquad;
        for (uint32_t Candidate = 255; Squad == 0 && Candidate > 0; --Candidate)
        {
            Squad = Used.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
        }
        if (Squad == 0)
        {
            continue;
        }
        const uint8_t OldSquad = static_cast<uint8_t>(State->SquadId);
        int32_t Joined = 0;
        for (AFortPlayerStateAthena* Other : States)
        {
            if ((Other == State || static_cast<uint8_t>(Other->TeamIndex) == Team) && static_cast<uint8_t>(Other->SquadId) != Squad && !IsNonParticipant(Other)
                && (Other == State || static_cast<uint8_t>(Other->SquadId) == 0 || !IsPlayer(Other)))
            {
                Other->SquadId = Squad;
                Other->ForceNetUpdate();
                GameState->AddPlayerStateToGameMemberInfo(Other);
                Joined += Other == State ? 0 : 1;
            }
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s switched from %s to %s, so they leave squad %u for squad %u%s"), *State->GetPlayerName(), *EFortTeam{ Known }.ToString(),
            *EFortTeam{ Team }.ToString(), OldSquad, Squad, Joined > 0 ? *FString::Printf(TEXT(" (%d of the team's bots join it too)"), Joined) : TEXT(""));
    }
    // Each player state's team now (the states gone since drop out).
    Watch.Teams.Empty();
    for (AFortPlayerStateAthena* State : States)
    {
        Watch.Teams.Add(State, static_cast<uint8_t>(State->TeamIndex));
    }
    // The game's SetTeam (6.00 0xE8C990) took the player out of the alive players without a win check
    // (PreTeamChange, 0xC2C980) and put them back on the new team (PostTeamChange, 0xC2C4C0): the bots' manager
    // counts the teams again, and checks no win (#411's log: a switch to the bots' team ended the match).
    FCoreAthenaBotManager* BotManager = bSwitched ? FCoreAthenaBotManager::Get() : nullptr;
    if (BotManager)
    {
        BotManager->PostTeamChange();
    }
}

bool AFortGameModeAthena::JoinSquadOfNewTeam(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
    UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!PlayerState || !Playlist || !AFortPlayerStateAthena::HasSquadId())
    {
        return true;
    }
    if (UFortPlaylistAthena::HasAllowTeamSwitching() && Playlist->bAllowTeamSwitching)
    {
        CheckTeamSwitches(this);
        return true;
    }
    const uint8_t Team = static_cast<uint8_t>(PlayerState->TeamIndex);
    const int32_t PlaylistSquadSize = UFortPlaylistAthena::HasTeamSizes() ? static_cast<int32_t>(Playlist->MaxSquadSize) : 0;
    const int32_t SquadSize = PlaylistSquadSize > 0 ? PlaylistSquadSize : FCoreAthenaBotManager::MaxSquadSize;
    // The members of each squad, and the squads on the new team in the order of the player states.
    TMap<uint8_t, int32_t> Members;
    TArray<uint8_t> TeamSquads;
    for (APlayerState* const Other : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const OtherState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Other));
        const uint8_t OtherSquad = OtherState && OtherState != PlayerState ? static_cast<uint8_t>(OtherState->SquadId) : 0;
        if (OtherSquad == 0)
        {
            continue;
        }
        ++Members.FindOrAdd(OtherSquad);
        if (static_cast<uint8_t>(OtherState->TeamIndex) == Team && !UFortServerBotManagerAthena::IsNonParticipant(reinterpret_cast<const UObject*>(OtherState->GetOwner())))
        {
            TeamSquads.AddUnique(OtherSquad);
        }
    }
    uint8_t Squad = 0;
    for (const uint8_t Candidate : TeamSquads)
    {
        Squad = Squad == 0 && Members.FindOrAdd(Candidate) < SquadSize ? Candidate : Squad;
    }
    const bool bJoined = Squad != 0 || TeamSquads.Num() == 0;
    for (uint32_t Candidate = 255; Squad == 0 && Candidate > 0; --Candidate)
    {
        Squad = Members.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
    }
    const uint8_t OldSquad = static_cast<uint8_t>(PlayerState->SquadId);
    if (Squad != 0 && Squad != OldSquad)
    {
        PlayerState->SquadId = Squad;
        PlayerState->ForceNetUpdate();
    }
    GameState->AddPlayerStateToGameMemberInfo(PlayerState);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s is on team %u now and leaves squad %u for squad %u%s"), *PlayerState->GetPlayerName(), Team, OldSquad, static_cast<uint8_t>(PlayerState->SquadId),
        bJoined ? TEXT("") : TEXT(", their own as the team's are full"));
    if (FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get())
    {
        BotManager->PostTeamChange();
    }
    return bJoined;
#else
    return true;
#endif
}

bool AFortGameModeAthena::IsRespawningAllowed(AFortPlayerState* PlayerState)
{
    // From 5.41 the build's own, intact and virtual (HookVTables finds its slot), which is what the pawn's death handler
    // goes by when it has the player respawn (6.02 AFortPlayerPawnAthena 0xC486D0: "call [rax+9A8h]", then the respawn
    // time and RespawnPlayerAfterDeath's timer). Core's reading of the playlist below said no for a playlist whose
    // mutator brings the players back (Playlist_Disco has no RespawnType), so each death in Disco Domination was also
    // an elimination: a place, the alive players' count and the spectating, for a player the game then respawned. And
    // it said yes where a mutator says no on a playlist that has a RespawnType (AFortAthenaMutator_Barrier answers by
    // team, 6.02 0xC780C0): the game respawned nobody, and the player was never out.
    const int32_t Index = Natives::AFortGameModeAthena_IsRespawningAllowedIndex;
    if (Index >= 0 && !CallVirtual<bool>(this, Index, PlayerState))
    {
        return false;
    }
    // 6.30 (CL-4573096) moves the answer to the game state: the game mode's IsRespawningAllowed (slot 0x137, 0xCA9560)
    // only returns GameState->IsRespawningAllowed(PlayerState), now reflected (AFortGameStateAthena's 0xCA95E0 asks the
    // game state's GameplayMutators, then the playlist's RespawnType and the storm), and bAllowRespawning is gone, so
    // the slot above isn't looked for. The game state's own answer is asked through its UFunction.
    AFortGameStateAthena* OwnGameState = Index < 0 && AFortGameStateZone::HasIsRespawningAllowed() ? AthenaGameStateOf(this) : nullptr;
    if (OwnGameState && !OwnGameState->IsRespawningAllowed(PlayerState))
    {
        return false;
    }
    const bool bOwnAnswer = Index >= 0 || OwnGameState;
    // 4.2 0xA19780: bAllowRespawning (an unreflected flag OnPlaylistDataLoaded, 0xA1BE40, sets when the loaded playlist's
    // RespawnType isn't None), then true unless the playlist is InfiniteRespawnExceptStorm and the player died in the
    // storm. The playlist's RespawnType stands in for the flag: Core can't read it before 6.01.
    AFortGameStateAthena* GameState = AFortGameStateAthena::HasCurrentPlaylist() && UFortPlaylistAthena::HasRespawnType() ? AthenaGameStateOf(this) : nullptr;
    UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist || Playlist->RespawnType == EAthenaRespawnType::GetNone())
    {
        // From 6.00 the build's own yes stands: a mutator's (Playlist_Disco has no RespawnType).
        return bOwnAnswer;
    }
    // The storm rule. From 6.00 the build's own answer above has it for a stored death (DeathInfo.bInitialized): the
    // death's location against the current circle (6.02 0xBD08A0 -> 0xBD04A0; 7.40 0x...E1179290, 10.40 game state slot
    // 0x960 0x...93BD45C0, 11.31 slot 0x998 0x...91671BB0, 12.61 slot 0x9D8 0x198DEA0 -> 0x1A3A010: SafeZoneIndicator's
    // Radius against the 2D distance from its location to DeathLocation; no indicator or no stored death is a yes), and
    // the pawn's death handler respawns by that answer, not by this function (6.02 0xC486D0; 10.40 OnDeathServer
    // 0x...93C31C70 asks game mode slot 0x9B8): a no from Core's death cause where the build said yes counted out a
    // player the game brought back (a mutator's definite yes, a storm tick as the player got back inside). So a death
    // Core stores the game's way (OnPawnDied's SetDeathInfo) goes by the build's answer alone.
    const AFortPlayerStateAthena* AthenaPlayerState = Cast<AFortPlayerStateAthena>(PlayerState);
    if (bOwnAnswer && AthenaPlayerState && AFortPlayerStateAthena::HasSetDeathInfo() && FDeathInfo::HasInitialized() && AthenaPlayerState->DeathInfo.bInitialized)
    {
        return true;
    }
    // 6.00 already has 6.01's rule in the game mode's slot 0x135 (0xFFFF80091AE35CC0: GameplayMutators +0xED8, their
    // slot 0xC0; then its own unreflected flag +0x8D0 bit 1, not the game state's; then yes unless GamePhase >=
    // SafeZones, RespawnType InfiniteRespawnExceptStorm, DeathInfo.bInitialized and the death's 2D distance to the
    // SafeZoneIndicator over its radius), and the pawn's death handler (slot 0x135, 0xFFFF80091AE994C0) respawns by it,
    // after the controller's OnPawnDied (0xFFFF80091AE98E10) has stored the death: HookVTables finds the slot there by
    // that rule's reads, and OnPawnDied stores the death the game's way, so a 6.00 death takes the path above too.
    // 5.41 has the same rule in the same slot (0xBF1BF0) without the mutators: its own flag first (+0x8C8 bit 0), then
    // the storm test. Its pawn's death handler (0xC56070) asks it too, and its FinishRestartPlayer (0xBE82F0) moves the
    // new pawn over the stored death by the playlist's RespawnHeight.
    // Core's reading of the death cause stands in for the location rule where the build couldn't apply it: before 5.41
    // (4.2 0xA19780's own isn't called; its rule wasn't read) and for a death not stored the game's way (the build's own
    // says yes to it, and a player who died to the storm must be out or a Playground match never ends).
    return !AthenaPlayerState || !AFortPlayerStateAthena::HasEliminator() || Playlist->RespawnType != EAthenaRespawnType::GetInfiniteRespawnExceptStorm()
        || AthenaPlayerState->DeathInfo.DeathCause != EDeathCause::GetOutsideSafeZone();
}

bool AFortGameModeAthena::GetDBNOEnabled(AFortPlayerState* PlayerState)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(this);
    if (Natives::AFortGameModeAthena_GetDBNOEnabled)
    {
        return Natives::AFortGameModeAthena_GetDBNOEnabled(this, PlayerState, GameState);
    }
    // The same rule from the playlist (6.31 0xC9B300 without the game mode's mutators): a playlist without DBNO, or one
    // without it while the player respawns.
    UFortPlaylist* Playlist = GameState && UFortPlaylist::HasDBNOType() && AFortGameStateAthena::HasCurrentPlaylist() ? static_cast<UFortPlaylist*>(GameState->GetCurrentPlaylist()) : nullptr;
    if (!Playlist)
    {
        return true;
    }
    const uint8_t DBNOType = Playlist->DBNOType;
    if (DBNOType == EDBNOType::GetOff())
    {
        return false;
    }
    return DBNOType != EDBNOType::GetNotWhenRespawning() || !IsRespawningAllowed(PlayerState);
}

float AFortGameModeAthena::GetRespawnHeight(const FVector& DeathLocation)
{
    // The playlist's RespawnHeight is a scalable float over its own game data (6.00's Playlist_Playground: Value 1 times
    // the row Playground.RespawnHeight, 15000), read at level 0 as the playlist's other rows are. A value that is no
    // height to skydive from keeps TeleportToSkyDive's 10000: TeleportToSkyDive's own rule (6.00 0xC9D2C0, 4.5 0xAADE20:
    // any height up to 1000 is 10000), which also covers an unset one (0) and a Value left without its row.
    constexpr float MinRespawnHeight = 1000.0f;
    AFortGameStateAthena* GameState = AthenaGameStateOf(this);
    if (UFortPlaylistAthena::HasRespawnHeight())
    {
        UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
        if (!Playlist)
        {
            return DefaultRespawnHeight;
        }
        const FScalableFloat& PlaylistHeight = Playlist->RespawnHeight;
        const float Height = PlaylistHeight.GetValueAtLevel(0.0f);
        return Height > MinRespawnHeight ? Height : DefaultRespawnHeight;
    }
    // Before 5.41 (#426, 4.5's Playground): the playlist says only RespawnLocation Air, which no code left in the build
    // reads (4.5's two readers of the playlist's +0x332 are a struct copy and a pickup's field), and nothing native
    // calls TeleportToSkyDive (4.5 0xAADE20, reached only through its exec thunk), so the height Epic's server used isn't
    // in the image. #426's reporter played Epic's Playground: a respawn came as high as the bus flies. That height is the
    // map info's (InitializeFlightPath's, 4.5 0xA3F020), where it is a height to skydive from over the death.
    AFortAthenaMapInfo* MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    const float Height = MapInfo ? MapInfo->GetAircraftFlightHeight() - DeathLocation.Z : 0.0f;
    return Height > MinRespawnHeight ? Height : DefaultRespawnHeight;
}

bool AFortGameModeAthena::InitializeFlightPath()
{
#if WITH_SERVER_CODE
    // OnPlaylistDataLoaded's (4.2 0xA1BE40): if (!bFlightPathInitialized && MapInfo->IsMapInfoValidForAircraft())
    // { MapInfo->InitializeFlightPath(GameState); bFlightPathInitialized = true; }, which 3.5.1 to 4.1 also have in
    // StartWarmupPhase and StartAircraftPhase (Finder::ResolveFlightPathLive leaves it to them there).
    if (!HasFlightPathInitialized() || bFlightPathInitialized || !Finder::ResolveFlightPathLive(Member_bFlightPathInitialized.GetOffsetChecked()))
    {
        return false;
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(this);
    AFortAthenaMapInfo* MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    if (!MapInfo || !Natives::AFortAthenaMapInfo_IsMapInfoValidForAircraft(MapInfo))
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: the aircraft paths can't be built (map info %s)"), MapInfo ? L"not valid for an aircraft" : L"missing");
        return false;
    }
    Natives::AFortAthenaMapInfo_InitializeFlightPath(MapInfo, GameState);
    bFlightPathInitialized = true;
    return true;
#else
    return false;
#endif
}

void AFortGameModeAthena::ApplyPlaylistDataTablesOnce()
{
#if WITH_SERVER_CODE
    // The tables are global: a match before this world's left its playlist's rows in them until the next assignment, so
    // this world's first rolls would have been that playlist's.
    if (TablesGameMode.Get() == this || !Finder::ResolvePlaylistDataTablesLive())
    {
        return;
    }
    TablesGameMode = this;
    TablesPlaylistId = AppliedPlaylistId(this);
    TakeDefaultLootRows();
    if (const AFortAthenaMapInfo* const MapInfo = AFortAthenaMapInfo::StaticClass() ? FindMapInfo(GetWorld()) : nullptr)
    {
        MapInfo->TakeBaseSpawnRows();
    }
    ApplyPlaylistDataTables();
    TablesLoot = PlaylistLootTables(this, TablesPlaylistId);
    if (TablesPlaylistId >= 0)
    {
        MergeDefaultLootRows(this, TablesPlaylistId, TablesLoot);
    }
    const auto [LootTierData, LootPackages] = TablesLoot;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the world's loot tables are %s (%s, %s)"), TablesPlaylistId >= 0 ? *FString::Printf(TEXT("playlist %d's"), TablesPlaylistId)
        : TEXT("the defaults until the game state has the match's playlist"), LootTierData ? *LootTierData->GetPathName() : L"default loot tiers",
        LootPackages ? *LootPackages->GetPathName() : L"default loot packages");
#endif
}

bool AFortGameModeAthena::RollsFromPlaylistDataTables() const
{
    return TablesGameMode.Get() == this;
}

void AFortGameModeAthena::UpdateLootForBuildingContainers()
{
#if WITH_SERVER_CODE
    // The spawners roll from the playlist's tables (21.40's spawner waits for them: bAthenaPostApplyPlaylistDataTables).
    ABGAConsumableSpawner::SpawnWorldConsumables(GetWorld());

    // Whether a machine stands, its rarity, cost and what it sells are the match's playlist's: the rarity weights and
    // costs are AthenaGameData's Default.VendingMachine rows and the items its Loot_AthenaVending rows, which
    // ApplyPlaylistDataTables (3.5.1 0x9DC890) replaces with the playlist's own (Snipers, High Explosives and Sky Supply
    // have no machines, 6.30's Wild West and Food Fight none either, every weight 0, Solid Gold only Legendary ones,
    // Playground its own weights and costs). From 3.5 the game state has that playlist only from the match's assignment
    // on, so the machines rolled at the world's creation took the default tables in every LTM (#291). They wait for it
    // (HandleCurrentPlaylistLoaded), or for the bus if it never comes.
    // A playlist without vending loot of its own (Blitz) gets the default rows back (MergeDefaultLootRows).
    if (TablesGameMode.Get() == this && TablesPlaylistId < 0 && AFortAthenaMapInfo::StaticClass() && AFortAthenaMapInfo::HasVendingMachines())
    {
        VendingGameMode = this;
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the vending machines wait for the match's playlist"));
        return;
    }
    SpawnMapVendingMachines(this);
#endif
}

// How often the game phase is compared where GamePhaseChanged can't call Core (CheckGamePhase).
static constexpr float GamePhaseCheckInterval = 1.0f;

// The match's pawns, the players' and the bots', tell the game mode when they die (AFortPawn::OnDied): a player's from
// their Possess (OnPlayerPossessedPawn), a bot's once one of the match's events finds it with a pawn. Each is bound
// once (AddUniqueDynamic).
static void BindMatchPawns(AFortGameModeAthena* Athena)
{
    AFortGameStateAthena* GameState = PawnDiedHandler ? AthenaGameStateOf(Athena) : nullptr;
    if (!GameState)
    {
        return;
    }
    const FName Handler = PawnDiedHandler->GetFName();
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AController* Controller = PlayerState ? PlayerState->GetOwningController() : nullptr;
        AFortPawn* Pawn = Controller ? Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
        if (Pawn)
        {
            FMulticastScriptDelegate& OnDied = Pawn->OnDied;
            OnDied.AddUniqueDynamic(Athena, Handler);
            // An Epic bot's controller stores its death (11.00: OnPossesedPawnDied).
            FCoreAthenaBotManager::BindNativeBotPawnDied(Controller, Pawn);
            // And when it is destroyed (HandlePawnDestroyed's log line).
            if (PawnDestroyedHandler)
            {
                Pawn->OnDestroyed.AddUniqueDynamic(Athena, PawnDestroyedHandler->GetFName());
            }
        }
    }
}

// The tick after a pawn of the match died or a player left, the game's death handler or Logout done: the places
// they gave, and a player the game moved to another team (the switch kills the pawn).
static void CheckMatchPlayers(AFortGameModeAthena* Athena)
{
    FMatchEvents& Events = MatchEventsOf(Athena);
    Events.PlayersTimer.Invalidate();
    if (FMatchResults* Results = MatchResultsOf(Athena))
    {
        CheckMatchResults(Athena, *Results);
    }
    CheckTeamSwitches(Athena);
    BindMatchPawns(Athena);
    // A player who left: AFortGameModeAthena::Logout's RemoveFromAlivePlayers ends in the game's win check (6.00
    // 0xC27408, death cause LoggedOut), and the bots' share of it runs here (a team left alone, or every player gone).
    if (Events.bPlayerLeft)
    {
        Events.bPlayerLeft = false;
        if (FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get())
        {
            BotManager->OnPlayerRemoved(nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
        }
    }
}

// How many storm circles the map info defines, -1 when it can't be read. From 7.40 it has one definition whose curve
// levels are the circles (7.40 0xD5D940, 10.40 0x11E72C0: Count at level 0), before it an array with one for each.
static int32_t NumSafeZoneDefinitions(AFortAthenaMapInfo* MapInfo)
{
    if (MapInfo && AFortAthenaMapInfo::HasSafeZoneDefinition())
    {
        // No playlist has near 100 circles: a value outside that isn't a count.
        const float Count = static_cast<FFortSafeZoneDefinition&>(MapInfo->SafeZoneDefinition).Count.GetValueAtLevel(0.0f);
        return Count >= 0.0f && Count <= 100.0f ? static_cast<int32_t>(Count) : -1;
    }
    return MapInfo && AFortAthenaMapInfo::HasSafeZoneDefinitions() ? MapInfo->SafeZoneDefinitions.Num() : -1;
}

// How long each of the match's storm circles holds and shrinks for, as the map info's definitions read now (the
// match's playlist's game data): what StartNewSafeZonePhase sets the storm circle's times from.
static void ReportSafeZoneDefinitions(AFortGameModeAthena* Athena)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    AFortAthenaMapInfo* MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    const int32_t NumCircles = NumSafeZoneDefinitions(MapInfo);
    if (NumCircles < 0)
    {
        return;
    }
    const bool bOneDefinition = AFortAthenaMapInfo::HasSafeZoneDefinition();
    FString Circles;
    for (int32_t Index = 0; Index < NumCircles; ++Index)
    {
        const FFortSafeZoneDefinition& Definition = bOneDefinition ? static_cast<const FFortSafeZoneDefinition&>(MapInfo->SafeZoneDefinition) : MapInfo->SafeZoneDefinitions[Index];
        const float Level = bOneDefinition ? static_cast<float>(Index) : 0.0f;
        Circles += FString::Printf(TEXT("%s%d: %.0f+%.0f (radius %.0f)"), Index ? TEXT(", ") : TEXT(""), Index, Definition.WaitTime.GetValueAtLevel(Level),
            Definition.ShrinkTime.GetValueAtLevel(Level), Definition.Radius.GetValueAtLevel(Level));
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the storm's circles hold and shrink for, in seconds, %s%s"), *Circles,
        AFortAthenaMapInfo::HasSafeZoneStartDelay() ? *FString::Printf(TEXT("; the first comes %.0f s after the safe zones start"), MapInfo->SafeZoneStartDelay.GetValueAtLevel(0.0f)) : TEXT(""));
}

// The match abandon process (9.20 on) for a team Core's bots filled. StartAircraftPhase's StartMatchAbandonProcess
// (9.40 0x1163140, 9.41 0x1161790) counts, for each party reservation, the player states of UFortGameInstance's
// RegisteredPlayers (+0x618, the logged-in players, 9.41 0x14DA0B0) whose id is among its members, and the game
// mode's InactivePlayerArray on its team. A Core bot has neither: no UFortRegisteredPlayerInfo (registering one would
// open MCP profiles for an account that doesn't exist) and no net id for a reservation. So a squad a bot filled stayed
// short and OnMatchAbandonTimeout kicked it (CoreV2 #758). Core's: the tick after the aircraft phase's GamePhaseChanged,
// before the timeout, a team whose players and Core bots make the playlist's MaxTeamSize gets the state its full count
// gives it, TeamLocked. A team that lost a member (RemovedPartyMembers, 9.30 on) or has no bot keeps Epic's state.
//
// Outside the Showdown playlists the process is off (HandleCurrentPlaylistLoaded), but 11.11 (CL-10082788)
// StartMatchAbandonProcess (0x1323170) no longer reads bEnableMatchAbandonProcess for them: it asks the match's
// tournament (0x1A8F550, its own setting or the runtime option, 0x1AA8080) and runs when there is none. Every No Fill or
// short team was CanAbandon and kicked 15 s into the aircraft, with no dialog to answer. There every CanAbandon player
// is TeamLocked, which OnMatchAbandonTimeout (0x130C6B0) leaves in the match.
static void LockTeamsForMatchAbandon(AFortGameModeAthena* Athena)
{
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
    UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!AFortPlayerStateAthena::HasMatchAbandonState() || !Playlist)
    {
        return;
    }
    if (!Playlist->IsShowdownPlaylist())
    {
        int32_t Locked = 0;
        for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
        {
            AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
            if (AthenaState && AthenaState->MatchAbandonState == EMatchAbandonState::GetCanAbandon())
            {
                AthenaState->MatchAbandonState = EMatchAbandonState::GetTeamLocked();
                AthenaState->ForceNetUpdate();
                ++Locked;
            }
        }
        if (Locked > 0)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Match abandon: the build ran the process for %s though it is off; its %d players in short teams are TeamLocked, so they stay"),
                *Playlist->PlaylistNameText(), Locked);
        }
        return;
    }
    if (!BotManager || !UFortPlaylistAthena::HasMaxTeamSize())
    {
        return;
    }
    struct FTeamCount
    {
        int32_t Members = 0;
        int32_t Bots = 0;
        TArray<AFortPlayerStateAthena*> CanAbandon;
    };
    TMap<uint8_t, FTeamCount> Teams;
    for (APlayerState* PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* AthenaState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!AthenaState)
        {
            continue;
        }
        FTeamCount& Team = Teams.FindOrAdd(static_cast<uint8_t>(AthenaState->TeamIndex));
        ++Team.Members;
        if (BotManager->FindBot(reinterpret_cast<const UObject*>(AthenaState)))
        {
            ++Team.Bots;
        }
        else if (AthenaState->MatchAbandonState == EMatchAbandonState::GetCanAbandon())
        {
            Team.CanAbandon.Add(AthenaState);
        }
    }

    TSet<FString> LostMemberParties;
    UPartyBeaconState* State = UPartyBeaconState::IsReflected() ? BeaconStateOf(Athena) : nullptr;
    if (State && FPartyReservation::HasRemovedPartyMembers())
    {
        const TStructArray<FPartyReservation>& Reservations = State->GetMember_Reservations();
        for (int32_t Index = 0; Index < Reservations.Num(); ++Index)
        {
            const FPartyReservation& Reservation = Reservations[Index];
            if (Reservation.GetMember_RemovedPartyMembers().Num() == 0)
            {
                continue;
            }
            const TStructArray<FPlayerReservation>& Members = Reservation.GetMember_PartyMembers();
            for (int32_t Member = 0; Member < Members.Num(); ++Member)
            {
                LostMemberParties.Add(Members[Member].UniqueId.ToString());
            }
        }
    }

    const int32_t MaxTeamSize = Playlist->MaxTeamSize;
    for (const TPair<uint8_t, FTeamCount>& Pair : Teams)
    {
        const FTeamCount& Team = Pair.Value;
        if (Team.Bots == 0 || Team.CanAbandon.Num() == 0 || Team.Members < MaxTeamSize)
        {
            continue;
        }
        bool bLostMember = false;
        for (AFortPlayerStateAthena* AthenaState : Team.CanAbandon)
        {
            bLostMember |= LostMemberParties.Contains(AthenaState->UniqueId.ToString());
        }
        if (bLostMember)
        {
            continue;
        }
        for (AFortPlayerStateAthena* AthenaState : Team.CanAbandon)
        {
            AthenaState->MatchAbandonState = EMatchAbandonState::GetTeamLocked();
            AthenaState->ForceNetUpdate();
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Match abandon: %s is full with %d of Core's bots (%d of %d), so its %d players are TeamLocked"), *EFortTeam{ Pair.Key }.ToString(), Team.Bots,
            Team.Members, MaxTeamSize, Team.CanAbandon.Num());
    }
}

// bDisableGCOnServerDuringMatch: a collection marks some 700,000 objects in one frame, 70 to 105 ms every 61 s of a 13.00 or
// 13.20 match. What read the flag is stripped (the build only sets it and turns it back), so Core's stand-in is the engine's
// own interval, as the game mode sets it for a playlist with a GarbageCollectionFrequency (13.20 0x1DC9933); such a playlist
// keeps its own. Not switched off for good: 1800 s is past the end of a Battle Royale match, and one that goes on longer
// still lets go of its garbage (9,000 to 15,000 objects a minute) well before the engine's limit of 2,162,688 objects.
static void SetMatchGarbageCollection(AFortGameModeAthena* GameMode, bool bDuringMatch)
{
#if WITH_SERVER_CODE
    constexpr float MatchInterval = 1800.0f;
    // The interval to put back; it outlives the game mode, as the console variable does.
    static float DefaultInterval = -1.0f;
    if (bDuringMatch == (DefaultInterval >= 0.0f) || (bDuringMatch && !GameMode->bDisableGCOnServerDuringMatch))
    {
        return;
    }
    IConsoleVariable* const Interval = IConsoleManager::Get().FindConsoleVariable(L"gc.TimeBetweenPurgingPendingKillObjects");
    if (!Interval)
    {
        return;
    }
    if (!bDuringMatch)
    {
        Interval->Set(DefaultInterval);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: garbage is collected every %.1f s again"), DefaultInterval);
        DefaultInterval = -1.0f;
        return;
    }
    AFortGameStateAthena* const GameState = AFortGameStateAthena::HasCurrentPlaylist() ? AthenaGameStateOf(GameMode) : nullptr;
    const UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    const float Current = Interval->GetFloat();
    if ((Playlist && Playlist->GarbageCollectionFrequency > 0.0f) || Current >= MatchInterval)
    {
        return;
    }
    DefaultInterval = Current;
    Interval->Set(MatchInterval);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: no garbage collection during the match (bDisableGCOnServerDuringMatch): every %.0f s instead of %.1f s"), MatchInterval, Current);
#endif
}

static void CheckForBotBrainActivation(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    UObject* const BotManager = GameMode->GetServerBotManager();
    if (BotManager && UFortServerBotManagerAthena::StaticClass() && BotManager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(BotManager)->CheckForBotBrainActivation();
    }
#endif
}

// The game phase the game state is in, when it isn't the one handled last: the bus under way (the chests' and ammo
// boxes' spawn percents, the Supply Llamas, the vending machines still waiting for the match's playlist), the
// match's playlist by the warmup, the warmup's report, room and length, and the match's results.
static void PlaceTeamsLeftAtEnd(AFortGameModeAthena* GameMode);

static void RunGamePhase(AFortGameModeAthena* Athena)
{
    FMatchEvents& Events = MatchEventsOf(Athena);
    AFortGameStateAthena* GameState = AthenaGameStateOf(Athena);
    const uint8_t Phase = GameState ? static_cast<uint8_t>(GameState->GamePhase) : Events.HandledPhase;
    if (Phase == Events.HandledPhase)
    {
        return;
    }
    // The guided tutorial (CoreV2 #1253): from 13.00 on SkipAircraft (13.00 0x1D6C550, 15.10 0x20F7030) starts the safe zones
    // only for a playlist whose SafeZoneStartUp is StartsWithNoAirCraft (or a sandbox's), and Playlist_Tutorial_1's is the
    // default, so its warmup ends in phase None. The enemy of its ambush lesson comes after that, and its brain goes on here.
    if (Phase == EAthenaGamePhase::GetNone() && Events.HandledPhase == EAthenaGamePhase::GetWarmup())
    {
        CheckForBotBrainActivation(Athena);
    }
    Events.HandledPhase = Phase;
    // The players are aboard (the game state's OnRep_GamePhase ran PlacePlayersInAircraft): Epic's bots too.
    if (Phase == EAthenaGamePhase::GetAircraft() && GameState)
    {
        GameState->PlaceBotsInAircraft();
    }
    // The drop has ended (OnAircraftExitedDropZone forced the players out): the bots still aboard leave too.
    if (Phase == EAthenaGamePhase::GetSafeZones() && GameState)
    {
        GameState->JumpBotsOffAircraft();
        // Only now is nobody left on the starter island: a bot's warmup pawn stands there until its exit.
        ForEachFillFloor(Athena, [](AAthenaFillFloor* Floor, AFortAthenaMutator_Fill* Fill) { Floor->HoldKillHeight(Fill, false); });
        // The Combine has no warmup and no aircraft: its course bots' brains go on here.
        AFortAthenaMutator_Crucible::ActivateCourseBotBrains(Athena);
        // Battle Lab (Playlist_BattleLab) has no aircraft either, so PlaceBotsInAircraft never got to the brains: the
        // bots its Bot Grenades spawn (B_Athena_FrenchYedoc's BeginPlay: the server bot manager's SpawnBot) stood
        // still, their configure step's tree start (11.31 CL-10800459 0x12B4B40) refused by bCanActivateBotsBrain.
        // Epic's CheckBotReadyTimerHandle check (21.40) is stripped; a no-op once the aircraft or the Combine set it.
        CheckForBotBrainActivation(Athena);
    }
    // The storm's circles as the match's playlist has them, once the bus is under way and again as the storm starts.
    if (Phase == EAthenaGamePhase::GetAircraft() || Phase == EAthenaGamePhase::GetSafeZones())
    {
        ReportSafeZoneDefinitions(Athena);
    }

    // The bus is under way: the match's playlist is final, and nobody is near the map's containers.
    if (Phase >= EAthenaGamePhase::GetAircraft() && !Events.bAircraftHandled)
    {
        Events.bAircraftHandled = true;
        if (Events.bSpawnPercentsWaitForAircraft)
        {
            Events.bSpawnPercentsWaitForAircraft = false;
            TArray<ABuildingContainer*> Containers;
            for (ABuildingContainer* const Container : GetPlacedContainers(Athena->GetWorld()))
            {
                if (!Events.PlaylistRolledContainers.Contains(FWeakObjectPtr(Container)))
                {
                    Containers.Add(Container);
                }
            }
            if (Events.PlaylistRolledContainers.Num() > 0)
            {
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %d placed containers came after the playlist's roll and roll now"), Containers.Num());
            }
            if (Containers.Num() > 0)
            {
                ApplySpawnPercents(Athena, MoveTemp(Containers));
            }
            Events.PlaylistRolledContainers.Empty();
            ApplyVehicleSpawnPercents(Athena);
        }
        if (!Events.bPlaylistSpawnedLlamas)
        {
            SpawnMapLlamas(Athena);
        }
        ABGAConsumableSpawner::SpawnLateWorldConsumables(Athena->GetWorld());
        LockTeamsForMatchAbandon(Athena);
        StartTimeElapsedStatEvents(Athena);
        Athena->ReportTournamentPlacement();
        ReportIslandEvent(Athena, L"as the bus is under way");
        // 8.30: the Reboot Vans' places, before anyone can use one.
        ABuildingGameplayActorSpawnMachine::SetUpSpawnMachines(Athena->GetWorld());
        ClearGameModeTimer(Athena, Events.PlaylistTimer);
        SpawnWaitingVendingMachines(Athena, L"from the default tables: the bus is under way and the game state has no playlist");
        ABuildingContainer::InitializeWaitingFloorLoot(Athena->GetWorld(), L"from the default tables: the bus is under way and the game state has no playlist");
        ABuildingContainer::LogChestsWithOwnLoot(Athena->GetWorld());
    }
    else if (Phase == EAthenaGamePhase::GetWarmup())
    {
        // The match is assigned before its players come: its playlist is the world's by the warmup, whatever told
        // Core.
        ApplyMatchPlaylist(Athena);
        SpawnPlaylistLlamas(Athena);
    }

    SetMatchGarbageCollection(Athena, Phase >= EAthenaGamePhase::GetWarmup() && Phase < EAthenaGamePhase::GetEndGame());
    WarmupPhaseChanged(Athena);
    if (Phase == EAthenaGamePhase::GetEndGame())
    {
        PlaceTeamsLeftAtEnd(Athena);
        AFortAthenaMutator_SkinChangeOnWin::ServerEndGamePhaseHasStarted(Athena);
        Athena->HoldNextMatchPlayers();
    }
    if (FMatchResults* Results = MatchResultsOf(Athena))
    {
        CheckMatchResults(Athena, *Results);
    }
    CheckTeamSwitches(Athena);
    BindMatchPawns(Athena);
}

bool AFortGameModeAthena::IsMatchEndUnderWay() const
{
#if WITH_SERVER_CODE
    // RunGamePhase handles EndGame the tick after its broadcast, before the results read the winner's XP.
    const AFortGameStateAthena* const GameState = AthenaGameStateOf(const_cast<AFortGameModeAthena*>(this));
    return GameState && GameState->GamePhase == EAthenaGamePhase::GetEndGame() && MatchEventsOf(this).HandledPhase != EAthenaGamePhase::GetEndGame();
#else
    return false;
#endif
}

// The tick after the game state's GamePhaseChanged.
static void AfterGamePhaseChanged(AFortGameModeAthena* Athena)
{
    MatchEventsOf(Athena).PhaseTimer.Invalidate();
    RunGamePhase(Athena);
}

// Where the build has no GamePhaseChanged, or Core couldn't add its native to the game mode's class (no
// UClass::FuncMap): the game state's phase is compared every GamePhaseCheckInterval, and without the pawns' OnDied
// the match's results and team switches are looked at then too. Epic's way is the broadcast BindMatchEvents binds.
static void CheckGamePhase(AFortGameModeAthena* Athena)
{
    FMatchEvents& Events = MatchEventsOf(Athena);
    Events.PhaseTimer.Invalidate();
    RunGamePhase(Athena);
    if (!Events.bPawnsBound)
    {
        if (FMatchResults* Results = MatchResultsOf(Athena))
        {
            CheckMatchResults(Athena, *Results);
        }
        CheckTeamSwitches(Athena);
    }
    SetGameModeTimer(Athena, Events.PhaseTimer, GamePhaseCheckInterval, &CheckGamePhase);
}

void AFortGameModeAthena::BindMatchEvents()
{
#if WITH_SERVER_CODE
    FMatchEvents& Events = MatchEventsOf(this);
    AFortGameStateAthena* GameState = AthenaGameStateOf(this);
    Events.HandledPhase = GameState ? static_cast<uint8_t>(GameState->GamePhase) : 0xFF;
    Events.bPawnsBound = PawnDiedHandler != nullptr;
    // The last world's match may have gone without its EndGame.
    SetMatchGarbageCollection(this, false);

    if (GameState && GamePhaseChangedHandler && AFortGameStateAthena::HasGamePhaseChanged())
    {
        FMulticastScriptDelegate& GamePhaseChanged = GameState->GamePhaseChanged;
        GamePhaseChanged.AddUniqueDynamic(this, GamePhaseChangedHandler->GetFName());
        Events.bPhaseBound = true;
    }
    else
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: the game state's GamePhaseChanged can't call Core (%s), so the game phase is looked at every %.0f s"),
            !GameState ? L"no game state" : !AFortGameStateAthena::HasGamePhaseChanged() ? L"not in this build" : L"Core's handler couldn't be added", GamePhaseCheckInterval);
        SetGameModeTimer(this, Events.PhaseTimer, GamePhaseCheckInterval, &CheckGamePhase);
    }
    // The timer under the minimap: a log line at each of the game state's steps and of the storm's circles.
    if (GameState && GamePhaseStepChangedHandler && AFortGameStateAthena::HasGamePhaseStep())
    {
        FMulticastScriptDelegate& GamePhaseStepChanged = GameState->GamePhaseStepChanged;
        GamePhaseStepChanged.AddUniqueDynamic(this, GamePhaseStepChangedHandler->GetFName());
    }
    if (SafeZoneUpdatedHandler && HasSafeZoneUpdated())
    {
        FMulticastScriptDelegate& SafeZoneUpdated = OnSafeZoneUpdated;
        SafeZoneUpdated.AddUniqueDynamic(this, SafeZoneUpdatedHandler->GetFName());
    }

    // The match's playlist, once its assignment gives the world another one (ApplyPlaylistDataTablesOnce took the map
    // URL's): from 4.4 when it has loaded, before that looked for (CheckMatchPlaylist).
    const bool bPlaylistTables = TablesGameMode.Get() == this;
    const bool bPlaylistLoaded = bPlaylistTables && GameState && CurrentPlaylistLoadedHandler && AFortGameStateAthena::HasCurrentPlaylistLoaded();
    if (bPlaylistLoaded)
    {
        FMulticastScriptDelegate& OnCurrentPlaylistLoaded = GameState->OnCurrentPlaylistLoaded;
        OnCurrentPlaylistLoaded.AddUniqueDynamic(this, CurrentPlaylistLoadedHandler->GetFName());
    }
    else if (bPlaylistTables)
    {
        CheckMatchPlaylist(this);
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match runs from the game state's GamePhaseChanged%s%s%s"), Events.bPhaseBound ? L"" : L" (looked at)",
        bPlaylistLoaded ? L", its OnCurrentPlaylistLoaded" : bPlaylistTables ? L", the match's playlist looked for until the warmup ends" : L"",
        PawnDiedHandler ? L", the pawns' OnDied and the player states' OnDestroyed" : L", the match's results and team switches looked at with the phase");
    // 6.20's Playground minigames: their final scores to their leaderboards (only where RecordScore was restored).
    AFortMinigameState::BindWorld(GetWorld());
    // 7.10's and 7.20's Creative games: their players' inventories reset as each starts and ends (only where
    // ClearPlayerInventories was restored).
    AFortMinigame::BindWorld(GetWorld());
    // 7.40+ Creative radios: the song they play by default.
    ABuildingPropMusicPlayer::BindWorld(GetWorld());
#endif
}

static void StartTimeElapsedStatEvents(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    // 🟡 Core's: no build keeps a TimeElapsed sender (0x21 isn't among 11.00's stripped sender calls). The XP row
    // (TimeElapsed, "Survival Time", up to 30 a match) and AFortPlayerStateAthena::NumMinutesAlive (11.00) read as one
    // event a minute; no data of the build names the interval, so it is the minute those names say.
    constexpr float TimeElapsedInterval = 60.0f;
    UWorld* World = GameMode->GetWorld();
    FMatchEvents& Events = MatchEventsOf(GameMode);
    if (!World || Events.TimeElapsedTimer.IsValid() || static_cast<uint8_t>(EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"TimeElapsed")) == Reflection::InvalidEnumValue)
    {
        return;
    }
    World->GetTimerManager().SetTimer(Events.TimeElapsedTimer, FTimerDelegate::CreateWeakLambda(GameMode, [GameMode]() { GameMode->SendTimeElapsedStatEvents(); }), TimeElapsedInterval, true);
#endif
}

void AFortGameModeAthena::HandleGamePhaseChanged()
{
#if WITH_SERVER_CODE
    FMatchEvents& Events = MatchEventsOf(this);
    // From the warmup to the safe zones without a tick in between: SkipAircraft (11.01 0x12E9CA0) restarts the players as
    // soon as this broadcast returns, so the bots' part can't wait for the next tick.
    AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
    UObject* const BotManager = GameState && GameState->GamePhase == EAthenaGamePhase::GetSafeZones() && Events.HandledPhase <= EAthenaGamePhase::GetWarmup() ? GetServerBotManager() : nullptr;
    if (BotManager && UFortServerBotManagerAthena::StaticClass() && BotManager->IsA(UFortServerBotManagerAthena::StaticClass()))
    {
        reinterpret_cast<UFortServerBotManagerAthena*>(BotManager)->SetPlayerBotsRestartLeft();
    }
    if (const AFortAthenaMutator_DadBro* const DadBro = GameState ? AFortAthenaMutator_DadBro::GetCurrent(this) : nullptr)
    {
        DadBro->ReportPhase(GameState->GamePhase);
    }
    // The warmup begins in HandleMatchHasStarted, after the match state's InProgress broadcast that releases the
    // navigation's initial lock in 12.00 (UAthenaNavSystem::RemoveNavigationLocks, live-confirmed): this only reports
    // the lock and the henchman spawners, and releases a lock still on as a fallback.
    if (GameState && GameState->GamePhase == EAthenaGamePhase::GetWarmup() && Events.HandledPhase != EAthenaGamePhase::GetWarmup())
    {
        UAthenaNavSystem::RemoveNavigationLocks(GetWorld(), true, L"as the warmup begins");
    }
    else if (GameState && GameState->GamePhase == EAthenaGamePhase::GetAircraft() && Events.HandledPhase != EAthenaGamePhase::GetAircraft())
    {
        // The manager that still waited for the match's bot settings: none can be forced any more.
        MakeServerBotManager(this, GameState, false);
        UAthenaNavSystem::RemoveNavigationLocks(GetWorld(), true, L"as the aircraft starts");
    }
    else if (BotManager && Events.HandledPhase != EAthenaGamePhase::GetWarmup())
    {
        // Battle Lab (16.00 CL-15685441, CoreV2 #1303) has neither: its match starts in the safe zones. Without this its
        // island got no navmesh, and no NPC or animal there could walk (to the bait, or after the player who tamed it).
        UAthenaNavSystem::RemoveNavigationLocks(GetWorld(), true, L"as the safe zones start without a warmup");
    }
    if (!Events.PhaseTimer.IsValid())
    {
        SetGameModeTimer(this, Events.PhaseTimer, NextTickDelay, &AfterGamePhaseChanged);
    }
#endif
}

void AFortGameModeAthena::HandleGamePhaseStepChanged()
{
#if WITH_SERVER_CODE
    ReportGamePhaseStep(this, L"the game state's step changed");
    if (AFortGameStateAthena* WarmupGameState = AthenaGameStateOf(this); WarmupGameState && AFortGameStateAthena::HasGamePhaseStep())
    {
        WarmupStepChanged(this, static_cast<uint8_t>(WarmupGameState->GamePhaseStep));
    }
    // Food Fight (6.30): the same broadcast is the one the Barrier mutator's own OnGamePhaseStepChanged hears (its
    // BeginPlay binds it); its server part, which the build doesn't have, runs from here.
    AFortGameStateAthena* StepGameState = AthenaGameStateOf(this);
    if (StepGameState && AFortGameStateAthena::HasGamePhaseStep())
    {
        AFortAthenaMutator_Barrier::ForEachBarrierMutator(this, [](AFortAthenaMutator_Barrier* Barrier, AFortGameModeAthena* GameMode, uint8_t Step) { Barrier->OnGamePhaseStepChanged(GameMode, Step); },
            static_cast<uint8_t>(StepGameState->GamePhaseStep));
    }
#endif
}

// 12.61 (CL-13498980): a player in the water storm swims. The build has the movement (AFortPlayerPawn::StartFloating,
// replicated to the clients from 12.61) and nothing that starts it: neither its code nor the storm's Blueprint calls
// StartFloating or EndFloating, so Epic's server most likely did, in code the client build doesn't have. The water is
// where AFortAthenaMutator_StormVehicleHelper's Tick (0x1B1B960) has it for the vehicles: outside the circle and below
// WallHeight. A player also swims in and out through its top, which no event of the build tells, hence the timer.
#if WITH_SERVER_CODE
static constexpr float FloatingInterval = 0.1f;

static void UpdateFloatingPlayers(AFortGameModeAthena* GameMode)
{
    AFortSafeZoneIndicator* const Indicator = static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator);
    if (!Indicator || !Indicator->IsOceanActive())
    {
        return;
    }
    const float WallHeight = GetDefault<AFortAthenaMutator_StormVehicleHelper>()->WallHeight;
    const FVector Center = Indicator->GetSafeZoneCenter();
    const float Radius = Indicator->Radius;
    // The players only: a bot's path following can't steer the floating movement.
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AController* const Controller = reinterpret_cast<AController*>(Alive[Index]);
        AFortPlayerPawn* const Pawn = Controller ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Controller->GetPawn())) : nullptr;
        // The mutator takes a player out of a vehicle first.
        if (!Pawn || Pawn->IsDead() || Pawn->GetVehicleActor())
        {
            continue;
        }
        const FVector Location = Pawn->GetTransform().GetLocation();
        const float X = Location.X - Center.X;
        const float Y = Location.Y - Center.Y;
        if (X * X + Y * Y > Radius * Radius && Location.Z < WallHeight)
        {
            // A first call on a skydiving or gliding player only ends that; the next one floats them.
            if (!Pawn->IsInFloatingMovement())
            {
                if (!Pawn->HasStartedFloating())
                {
                    UE_LOG(LogFortGameModeAthena, Log, TEXT("Water storm: %s swims (%.0f below the top, %.0f outside the circle)"), *Pawn->GetName(), WallHeight - Location.Z,
                        FMath::Sqrt(X * X + Y * Y) - Radius);
                }
                Pawn->StartFloating();
            }
        }
        else if (Pawn->HasStartedFloating())
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Water storm: %s is out of the water"), *Pawn->GetName());
            Pawn->EndFloating();
        }
    }
    SetGameModeTimer(GameMode, MatchEventsOf(GameMode).FloatingTimer, FloatingInterval, &UpdateFloatingPlayers);
}
#endif

void AFortGameModeAthena::HandleSafeZoneUpdated()
{
#if WITH_SERVER_CODE
    if (AFortPlayerPawn::HasFloating() && AFortAthenaMutator_StormVehicleHelper::HasWallHeight())
    {
        UpdateFloatingPlayers(this);
    }
    // What 16.00's StartNewSafeZonePhase lost before it broadcasts this (AFortSafeZoneIndicator::bPhaseTimesMissing).
    AFortSafeZoneIndicator* const Indicator = SafeZoneIndicator;
    AFortGameStateAthena* const GameState = Indicator && AFortSafeZoneIndicator::bPhaseTimesMissing && AFortAthenaMapInfo::HasSafeZoneDefinition() ? AthenaGameStateOf(this) : nullptr;
    AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    if (MapInfo)
    {
        const FFortSafeZoneDefinition& Definition = MapInfo->SafeZoneDefinition;
        const float Level = static_cast<float>(static_cast<int32_t>(SafeZonePhase));
        Indicator->SetPhaseTimes(Definition.WaitTime.GetValueAtLevel(Level), Definition.ShrinkTime.GetValueAtLevel(Level));
    }
    if (Indicator && AFortSafeZoneIndicator::HasFutureReplicator() && !AFortSafeZoneIndicator::bFutureReplicationRequested)
    {
        Indicator->RequestFutureReplication();
    }
    ReportGamePhaseStep(this, L"a new storm circle");
    // Food Fight (6.30): the storm has its circles now, which the restaurants stand around.
    AFortAthenaMutator_Barrier::ForEachBarrierMutator(this, [](AFortAthenaMutator_Barrier* Barrier, AFortGameModeAthena* GameMode, uint8_t) { Barrier->OnSafeZoneUpdated(GameMode); }, 0);
#endif
}

// One log line: the step and the time left as the server's game state has them, and what every client's works its
// own out from (the phase, the storm circle the game state replicates, its hold and shrink times, the bus's drop
// times), with Event as what happened.
static void ReportGamePhaseStep(AFortGameModeAthena* GameMode, const wchar_t* Event)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    UWorld* World = GameMode->GetWorld();
    if (!GameState || !World || !AFortGameStateAthena::HasGamePhaseStep())
    {
        return;
    }
    const float Now = World->GetTimeSeconds();
    // A time against now: "12 s ahead", "3 s ago".
    const auto Against = [Now](float Time) { return Time >= Now ? FString::Printf(TEXT("%.0f s ahead"), Time - Now) : FString::Printf(TEXT("%.0f s ago"), Now - Time); };

    // The storm circle: the game mode's own, and the one the game state replicates, which the clients' timers read.
    AFortSafeZoneIndicator* Indicator = static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator);
    AFortSafeZoneIndicator* Replicated = AFortGameStateAthena::HasSafeZoneIndicator() ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : Indicator;
    FString Circle = TEXT("no storm circle yet");
    if (Indicator)
    {
        const int32_t NumCircles = NumSafeZoneDefinitions(static_cast<AFortAthenaMapInfo*>(GameState->MapInfo));
        Circle = FString::Printf(TEXT("storm circle %d%s"), static_cast<int32_t>(GameMode->SafeZonePhase), NumCircles >= 0 ? *FString::Printf(TEXT(" of %d"), NumCircles) : TEXT(""));
        if (AFortSafeZoneIndicator::HasShrinkTimes())
        {
            const float Start = Indicator->SafeZoneStartShrinkTime;
            const float Finish = Indicator->SafeZoneFinishShrinkTime;
            Circle += FString::Printf(TEXT(", it starts to shrink %s and has shrunk %s"), *Against(Start), *Against(Finish));
        }
        if (AFortSafeZoneIndicator::HasNextCenter())
        {
            Circle += FString::Printf(TEXT(", radius %.0f to %.0f"), static_cast<float>(Indicator->Radius), static_cast<float>(Indicator->NextRadius));
        }
        if (AFortSafeZoneIndicator::HasPausedForPreview() && Indicator->bPausedForPreview)
        {
            Circle += L", only shown for now (bPausedForPreview)";
        }
        if (AFortGameModeAthena::HasSafeZoneActive() && GameMode->bSafeZonePaused)
        {
            Circle += L", its phases held (bSafeZonePaused)";
        }
        Circle += Replicated == Indicator ? L"; the game state replicates it" : Replicated ? L"; the game state replicates ANOTHER one" : L"; the game state replicates NONE";
        // Which clients have it: a client without an actor channel for it has no storm circle at all (#412: nothing on
        // its map, and its timer at 0:00 from the bus on). A circle spawned this frame has none yet.
        if (UNetDriver* Driver = Natives::UNetConnection_ActorChannels >= 0 ? World->GetNetDriver() : nullptr)
        {
            int32_t Open = 0;
            int32_t WithChannel = 0;
            for (UNetConnection* Connection : static_cast<const TArray<UNetConnection*>&>(Driver->ClientConnections))
            {
                if (Connection && Connection->State == USOCK_Open)
                {
                    ++Open;
                    WithChannel += Connection->ActorChannels.FindRef(Indicator) ? 1 : 0;
                }
            }
            Circle += FString::Printf(TEXT(", and %d of %d clients have a channel for it"), WithChannel, Open);
        }
    }
    if (AFortGameStateAthena::HasSafeZonesStartTime())
    {
        Circle += FString::Printf(TEXT("; SafeZonesStartTime %s"), *Against(GameState->SafeZonesStartTime));
    }
    if (AFortGameStateAthena::HasCountdowns() && (GameState->bIsInCountdown || GameState->bIsInFinalCountdown))
    {
        Circle += GameState->bIsInFinalCountdown ? L"; the playlist's final countdown runs" : L"; the playlist's countdown runs";
    }

    // The bus's drop times, which the aircraft phase's steps are.
    FString Bus;
    if (static_cast<uint8_t>(GameState->GamePhase) == EAthenaGamePhase::GetAircraft() && AFortGameStateAthena::HasAircrafts() && AFortAthenaAircraft::HasDropTimes())
    {
        for (AFortAthenaAircraft* Aircraft : static_cast<const TArray<AFortAthenaAircraft*>&>(GameState->Aircrafts))
        {
            if (Aircraft)
            {
                Bus += FString::Printf(TEXT("; a bus's drop starts %s and ends %s"), *Against(Aircraft->DropStartTime), *Against(Aircraft->DropEndTime));
            }
        }
    }

    UFortPlaylistAthena* Playlist = AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    const FString StartUp = Playlist && UFortPlaylistAthena::HasSafeZoneStartUp()
        ? FString::Printf(TEXT("; %s's SafeZoneStartUp %d"), *Playlist->PlaylistNameText(), static_cast<int32_t>(static_cast<uint8_t>(Playlist->SafeZoneStartUp))) : FString();
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the timer's step is %s with %.0f s left (%s), phase %s, at %.1f s: %s%s%s"), *GameState->GamePhaseStep.ToString(),
        static_cast<float>(GameState->GamePhaseStepTimeRemaining), Event, *GameState->GamePhase.ToString(), Now, *Circle, *Bus, *StartUp);
#endif
}

void AFortGameModeAthena::SetPlaylistContextTags(const FGameplayTagContainer& PlaylistContextTags)
{
#if WITH_SERVER_CODE
    // Every quest stat event of the match has the game mode's GameContextTags for its context (AFortGameMode::
    // GetGameContextTags, slot 0x12C on 6.20, 0xC6F330: +0x5B0): UFortQuestManager::GetSourceAndContextTags (0x12F7590)
    // asks the world's AFortGameMode for them, AFortGameModeZone::Killed (0xEEC130) passes them to its Kill and
    // KillContribution, and the controller's flush of its pawn's damage (0x1286380) to its Damage. In Battle Royale
    // nothing native left in the builds fills them (OnInitWorldRecordComplete, 0xEE2AE0, is Save the World's world
    // record). The client's quest manager, with no game mode, takes them from the game state instead (slot 0xE4,
    // 0xC6FAA0): AFortGameStateAthena::GetAthenaPlaylistContextTags (0xC6EF90), the playlist's GameplayTagContainer with
    // the tag of its team size (Solo, Duo, Squad; all of them for a playlist with bIgnoreDefaultQuests), which is also
    // what the game state's OnCurrentPlaylistLoaded passes the game mode once the playlist has loaded
    // (OnPlaylistDataLoadCompleted, 0xC7A3D0, right after AFortGameModeAthena::OnPlaylistDataLoaded). Fortnitemares'
    // challenges count only there: their objectives' context is Athena.Playlist.Deimos (killingblow_athena_deimos_monster,
    // damage_athena_deimos_*, visit_location_sevenseals_fortnitemares, dance_location_fortnitemares_gargoyle_*), a parent
    // of Playlist_Deimos_Solo's Athena.Playlist.Deimos.Solo, which Core's playlist-id tag (AddPlaylistContextTag) never
    // named, so none of them moved. The previous playlist's tags (the map URL's, before the match's assignment) go.
    FMatchEvents& Events = MatchEventsOf(this);
    FGameplayTagContainer& Context = GameContextTags;
    FGameplayTagContainer Kept;
    for (const FGameplayTag& Tag : Context.GameplayTags)
    {
        if (!Events.PlaylistContextTagNames.Contains(Tag.TagName))
        {
            Kept.AddTag(Tag);
        }
    }
    Kept.AppendTags(PlaylistContextTags);
    Context = Kept;
    Events.PlaylistContextTagNames.Reset();
    Events.bHasPlaylistContextTags = true;
    FString Names;
    for (const FGameplayTag& Tag : PlaylistContextTags.GameplayTags)
    {
        Events.PlaylistContextTagNames.Add(Tag.TagName);
        Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + Tag.TagName.ToString();
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Quests: the match's playlist %d gives its quest events the context tags [%s] (the game state's GetAthenaPlaylistContextTags), %d tag(s) with their parents in the game mode's ")
        TEXT("GameContextTags now"), static_cast<int32_t>(CurrentPlaylistId), *Names, Context.GameplayTags.Num());
#endif
}

TArray<UObject*>* AFortGameModeAthena::GetGameplayMutatorList() const
{
    if (GameplayMutatorsOffset() >= 0)
    {
        return &GetMember_GameplayMutators();
    }
    UFortMutatorListComponent* List = Member_MutatorListComponent.IsAvailable() && UFortMutatorListComponent::HasMutators() ? MutatorListComponent : nullptr;
    return List ? &List->GetMember_Mutators() : nullptr;
}

bool AFortGameModeAthena::IsInEndGamePhase() const
{
    const AFortGameStateAthena* const GameState = AthenaGameStateOf(const_cast<AFortGameModeAthena*>(this));
    return GameState && GameState->GamePhase >= EAthenaGamePhase::GetEndGame();
}

// StartEndGamePhaseTeam, or where it isn't found the places alone: the game's SetTeamPlace for each player still here.
static void PlaceTeamAtEnd(AFortGameModeAthena* GameMode, uint8_t Team, int32_t Placement)
{
#if WITH_SERVER_CODE
    const uint8_t DeathCause = static_cast<uint8_t>(Placement == 1 ? EDeathCause::GetWonMatch() : EDeathCause::GetUnspecified());
    AFortGameStateAthena* const GameState = AthenaGameStateOf(GameMode);
    if (Finder::ResolveStartEndGamePhaseTeamLive())
    {
        // The game state's WinningPlayerState, one of the winning players: the clients of the others play the win's slow
        // motion from its OnRep.
        APlayerState* WinningPS = nullptr;
        for (APlayerState* const PlayerState : GameState && Placement == 1 ? static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
        {
            AFortPlayerStateAthena* const State = WinningPS ? nullptr : Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
            if (State && static_cast<uint8_t>(State->TeamIndex) == Team && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner())))
            {
                WinningPS = PlayerState;
            }
        }
        Natives::AFortGameModeAthena_StartEndGamePhaseTeam(GameMode, Team, WinningPS, Placement, nullptr, nullptr, DeathCause);
        return;
    }
    for (APlayerState* const PlayerState : GameState ? static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        AFortPlayerControllerAthena* const Controller = State && static_cast<uint8_t>(State->TeamIndex) == Team ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner())) : nullptr;
        if (!Controller)
        {
            continue;
        }
        if (Natives::AFortPlayerControllerAthena_SetTeamPlace)
        {
            Natives::AFortPlayerControllerAthena_SetTeamPlace(Controller, Placement);
        }
        State->Place = Placement;
        if (AFortPlayerStateAthena::HasGetSecondsAlive() && static_cast<int32_t>(State->SecondsAlive) <= 0)
        {
            State->SecondsAlive = State->GetSecondsAlive();
        }
        State->ForceNetUpdate();
        if (Placement == 1 && AFortPlayerControllerAthena::HasClientNotifyTeamWonFinisher())
        {
            Controller->ClientNotifyTeamWon(nullptr, nullptr, EDeathCause{ DeathCause });
        }
    }
#endif
}

// The place the player's team has: any of its players', or its team info's. 0 without one.
static int32_t PlaceOfTeam(AFortPlayerStateAthena* State)
{
    AFortTeamInfo* const Team = AFortPlayerState::HasPlayerTeam() ? static_cast<AFortTeamInfo*>(State->PlayerTeam) : nullptr;
    const AFortTeamInfoAthena* const AthenaTeam = Team ? Cast<AFortTeamInfoAthena>(reinterpret_cast<UObject*>(Team)) : nullptr;
    return FMath::Max(static_cast<int32_t>(State->Place), AthenaTeam ? AthenaTeam->GetTeamPlacement() : 0);
}

void AFortGameModeAthena::PlaceRemainingTeams(int32_t Placement)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
    TArray<uint8_t> Teams;
    // A team is placed as a whole, so one place among its players is the team's: a player of it still at 0 (a late joiner)
    // has it from CheckMatchResults.
    TArray<uint8_t> PlacedTeams;
    for (APlayerState* const PlayerState : GameState ? static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        AFortPlayerControllerAthena* const Controller = State ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner())) : nullptr;
        if (State && PlaceOfTeam(State) > 0)
        {
            PlacedTeams.AddUnique(static_cast<uint8_t>(State->TeamIndex));
        }
        else if (Controller && !Controller->IsDisconnecting())
        {
            Teams.AddUnique(static_cast<uint8_t>(State->TeamIndex));
        }
    }
    for (const uint8_t Team : PlacedTeams)
    {
        Teams.RemoveSingle(Team);
    }
    for (const uint8_t Team : Teams)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match ends with team %d still without a place: place %d"), static_cast<int32_t>(Team), Placement);
        PlaceTeamAtEnd(this, Team, Placement);
    }
#endif
}

bool AFortGameModeAthena::EndMatchForTeams(const TArray<uint8_t>& WinningTeams)
{
#if WITH_SERVER_CODE
    if (!Natives::AFortGameModeAthena_StartEndGamePhase || !AthenaGameStateOf(this) || IsInEndGamePhase())
    {
        return false;
    }
    for (const uint8_t Team : WinningTeams)
    {
        PlaceTeamAtEnd(this, Team, 1);
    }
    PlaceRemainingTeams(2);
    // With no winning controller it only runs EndGamePhaseShared.
    Natives::AFortGameModeAthena_StartEndGamePhase(this, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
    return true;
#else
    return false;
#endif
}

// A match that ended with a team still in it and without a place, whose players would get no result, XP or held quest
// progress. The build's modes place every team as they end (GrantLossToAllRemainingTeams), except in Operation:
// Infiltration's draw (2 rounds each, 14.10 0x2127D50): it only hands both teams to EndGamePhaseShared, whose use of them
// is stripped. Both won there. It runs the tick after the phase changed, and every end of the build's (last team standing,
// scoring, GrantVictoryToAllRemainingTeams) and Core's writes its places in the call that changes the phase. Without
// a winner in any other mode (an admin's end) nobody is placed.
static void PlaceTeamsLeftAtEnd(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = AthenaGameStateOf(GameMode);
    if (!GameState || !AFortPlayerState::HasPlayerTeam() || !Finder::ResolveStartEndGamePhaseTeamLive())
    {
        return;
    }
    bool bHasWinner = false;
    for (APlayerState* const PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        bHasWinner = bHasWinner || (State && PlaceOfTeam(State) == 1);
    }
    UClass* const InfiltrationClass = bHasWinner ? nullptr : FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_Infiltration");
    if (bHasWinner || (InfiltrationClass && UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<const UObject*>(GameMode), InfiltrationClass).Num() > 0))
    {
        GameMode->PlaceRemainingTeams(bHasWinner ? 2 : 1);
    }
#endif
}

bool AFortGameModeAthena::ShouldDeferPlayerTeamPlacementOnPawnDied(AController* Controller) const
{
#if WITH_SERVER_CODE
    // As the game mode asks its mutators (CheckWinConditionOnPlayerRemoval, CL-9901083 0x12F1750): the first 2 answers.
    const TArray<UObject*>* const Mutators = Finder::ResolveShouldDeferPlayerTeamPlacementOnPawnDiedLive() ? GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        AFortAthenaMutator* const Mutator = Cast<AFortAthenaMutator>((*Mutators)[Index]);
        bool bShouldDefer = false;
        if (Mutator && (!AFortAthenaMutator::HasMutatorActive() || Mutator->bMutatorActive)
            && Mutator->FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied(bShouldDefer, Controller) == 2)
        {
            return bShouldDefer;
        }
    }
#endif
    return false;
}

bool AFortGameModeAthena::ShouldRemoveFromAlivePlayers(uint8_t DeathCause) const
{
#if WITH_SERVER_CODE
    if (!Finder::ResolveCheckWinConditionOnPlayerRemovalLive() || Natives::AFortAthenaMutator_ShouldRemoveFromAlivePlayersIndex < 0)
    {
        return true;
    }
    // 12.61 0xFFFF80099A97DB3F: "cmp al, 12h; jb ...; cmp al, 13h; jbe skip; sub al, 2Fh; cmp al, 2; jbe skip".
    if (DeathCause == EDeathCause::GetBanhammer() || DeathCause == EDeathCause::GetRemovedFromGame() || DeathCause == EDeathCause::GetLoggedOut()
        || DeathCause == EDeathCause::GetTeamSwitchSuicide() || DeathCause == EDeathCause::GetWonMatch())
    {
        return true;
    }
    // FMutatorContextIterator(nullptr, this, false): every mutator of the game mode.
    const TArray<UObject*>* const Mutators = GetGameplayMutatorList();
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        AFortAthenaMutator* const Mutator = Cast<AFortAthenaMutator>((*Mutators)[Index]);
        bool bShouldRemove = true;
        if (Mutator && Mutator->FortGameModeAthena_ShouldRemoveFromAlivePlayers(bShouldRemove) == 2)
        {
            return bShouldRemove;
        }
    }
#endif
    return true;
}

// The team's place as OnPawnDied gives it, for a player still among the alive ones who goes out without that handler, if they
// are the last of their team. Returns whether the team got it; bOutTeamOut says whether the team is out.
static bool PlaceTeamOutWithPlayer(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, AFortPlayerControllerAthena* Player, AFortPlayerStateAthena* State, bool& bOutTeamOut)
{
    const FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get();
    const uint8_t Team = static_cast<uint8_t>(State->TeamIndex);
    bOutTeamOut = (!BotManager || !BotManager->HasPlayersTeamBotsLeft(Team)) && !AFortAthenaAIBotController::HasTeamBotsLeft(State);
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    for (AFortPlayerControllerAthena* Other : Alive)
    {
        AFortPlayerStateAthena* OtherState = Other && Other != Player ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Other->PlayerState))) : nullptr;
        bOutTeamOut = bOutTeamOut && (!OtherState || static_cast<uint8_t>(OtherState->TeamIndex) != Team);
    }
    // As OnPawnDied gives it, unless the match's mutator does. Not to the only team there is (a match with one team in it
    // from the start): its place would be 1, a win for leaving.
    // Nor to a Getaway team that escaped, which has won though the match goes on.
    const bool bPlace = !AFortAthenaMutator_Heist::HasEscaped(GameMode, State) && bOutTeamOut && GameState->TeamsLeft > 1
        && !GameMode->ShouldDeferPlayerTeamPlacementOnPawnDied(reinterpret_cast<AController*>(Player));
    if (bPlace)
    {
        Player->PlaceTeamOut(GameState, GameState->TeamsLeft);
    }
    // As OnPawnDied does for a last player who dies (OnTeamWipedOutEvent is broadcast whatever the cause). A team can be
    // queued twice: Logout may still kill the leaver's pawn (NoteKilledLeaving), or a teammate died while this player
    // waited to respawn. The first timer then kicks them all and the second finds nobody.
    if (bOutTeamOut && AFortGameModeAthena::HasForceKickAfterDeath())
    {
        GameMode->QueueTeamForServerRemoval(Team);
    }
    return bPlace;
}

// 9.41 (0xFFFF8009861EFBCA) to 12.61 call the shared empty function with (this, PC), and 21.40's own copy is a bare ret
// (client build). 8.51 (CL-6165369 0xF98A80, from FixupInvalidRespawnStats 0x1009670 and Air Royale's OnVehicleDied) still
// has the body: RemoveFromAlivePlayers(PC, nobody, Unspecified, with the win check). The cause reaches the winners' notices
// when it ends the match. Before it, 8.51 puts the player's team second if it leads a score mode (0xFC0D70): not restored.
void AFortGameModeAthena::CleanupLatePlayerRespawnAttempt(AFortPlayerControllerAthena* PC)
{
#if WITH_SERVER_CODE
    if (!PC || !Natives::AFortGameModeAthena_RemoveFromAlivePlayers)
    {
        return;
    }
    // A player a mode's mutator keeps among the alive players (12.50+, ShouldRemoveFromAlivePlayers) stays bMarkedAlive after
    // a death that doesn't respawn, so PawnPendingDestroy calls this for them too as their dead pawn goes (12.61
    // 0xFFFF80099AA0A35A), and FixupInvalidRespawnStats as their respawn is invalidated. RemoveFromAlivePlayers keeps them
    // again and runs its win check; their match isn't over, so its quest progress is still held (sending it now emptied
    // their end-of-match list).
    if (!ShouldRemoveFromAlivePlayers(EDeathCause::GetUnspecified()))
    {
        Natives::AFortGameModeAthena_RemoveFromAlivePlayers(this, PC, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified(), false);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("CleanupLatePlayerRespawnAttempt: %s has no pawn and no respawn, the match's mutators keep them among the alive players: still in the match"), *PC->GetName());
        return;
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("CleanupLatePlayerRespawnAttempt: %s has no pawn and no respawn (pawn destroyed without dying, or respawn no longer allowed), the player is out of the match"), *PC->GetName());
    // Core's: they died to come back (OnPawnDied, bRespawning) or never died, so nothing of OnPawnDied's way out ran: their
    // team's place, which its players already out wait for, the hold of the win check over Core's bots, and their screen.
    AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
    AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PC->PlayerState)));
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    const bool bInMatch = GameState && State && GameState->GamePhase > EAthenaGamePhase::GetWarmup() && GameState->GamePhase < EAthenaGamePhase::GetEndGame()
        && Alive.Contains(PC) && !AFortPlayerControllerAthena::IsCreativeMatch(this);
    FCoreAthenaBotManager* const BotManager = bInMatch ? FCoreAthenaBotManager::Get() : nullptr;
    bool bTeamOut = false;
    if (bInMatch)
    {
        PlaceTeamOutWithPlayer(this, GameState, PC, State, bTeamOut);
    }
    if (BotManager)
    {
        BotManager->HoldNativeWinCheck(GameState, IsSquadPlay(GameState));
    }
    Natives::AFortGameModeAthena_RemoveFromAlivePlayers(this, PC, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified(), false);
    if (BotManager)
    {
        BotManager->OnPlayerRemoved(nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
    }
    // Core's: the player is out of the match, so the quest progress it held goes out, as at the end of Core's OnPawnDied
    // (UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress; where Epic's server sent it isn't in any image).
    if (UFortPlayerControllerAthenaXPComponent* MatchXPComponent = UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress()
        ? static_cast<UFortPlayerControllerAthenaXPComponent*>(PC->XPComponent) : nullptr)
    {
        UFortRegisteredPlayerInfo* PlayerInfo = static_cast<UFortRegisteredPlayerInfo*>(PC->MyPlayerInfo);
        MatchXPComponent->SendEndOfMatchQuests(PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr);
    }
    if (!bInMatch)
    {
        return;
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("CleanupLatePlayerRespawnAttempt: %s is out (place %d, %d players and %d teams left)"), *PC->GetName(), static_cast<int32_t>(State->Place),
        static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->TeamsLeft));
    if (bTeamOut)
    {
        SendTeamEndOfMatchMedals(State);
    }
    if (UWorld* const World = GetWorld())
    {
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(static_cast<AFortPlayerController*>(PC), &AFortPlayerController::SendMatchStatsForPlayer));
    }
    Reflection::FParams Params(AFortPlayerControllerAthena::StaticFunction_ClientFinishedInteractionInZone());
    Params.Call(PC);
    // The match's results are looked at the tick after, as for a death.
    HandlePawnDied();
#endif
}

void AFortGameModeAthena::SendTeamEndOfMatchMedals(const AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = UFortPlayerControllerAthenaXPComponent::IsAvailable() ? AthenaGameStateOf(this) : nullptr;
    if (!GameState || !PlayerState)
    {
        return;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* const Member : PlayerArray)
    {
        AFortPlayerStateAthena* const MemberState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Member));
        AFortPlayerControllerAthena* const MemberController = MemberState && MemberState->TeamIndex == PlayerState->TeamIndex
            ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(MemberState->GetOwner())) : nullptr;
        if (UFortPlayerControllerAthenaXPComponent* const MemberXPComponent = MemberController
            ? static_cast<UFortPlayerControllerAthenaXPComponent*>(MemberController->XPComponent) : nullptr)
        {
            MemberXPComponent->SendEndOfMatchMedals();
        }
    }
#endif
}

void AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall(AFortGameModeAthena* GameMode, AFortPlayerControllerAthena* PC)
{
    if (GameMode)
    {
        GameMode->CleanupLatePlayerRespawnAttempt(PC);
    }
}

static void (*EndGamePhaseSharedOG)(AFortGameModeAthena* This) = nullptr;

// 16.00 (CL-15685441 0x4297BEC). Epic revives in the loop that makes the alive players' pawns undamageable, after the
// EndGamePhaseStarted event (15.50 0x22F4659); no part of the check is left there, so the winners stand up right after it.
static void EndGamePhaseSharedHK(AFortGameModeAthena* This)
{
    EndGamePhaseSharedOG(This);
    const TArray<AFortPlayerControllerAthena*>& Alive = This->AlivePlayers;
    for (int32_t Index = 0; Index < Alive.Num(); ++Index)
    {
        AFortPlayerPawnAthena* const Pawn = Alive[Index] ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Alive[Index]->GetPawn())) : nullptr;
        if (Pawn && Pawn->bIsDBNO)
        {
            Pawn->ForceReviveFromDBNO();
        }
    }
}

void AFortGameModeAthena::HookEndGamePhaseSharedCalls()
{
#if WITH_SERVER_CODE
    void* Shared = nullptr;
    const std::vector<uint8_t*> Calls = Finder::EndGamePhaseSharedCalls(AActor::CanBeDamagedOffset(), AActor::CanBeDamagedMask(), Shared);
    EndGamePhaseSharedOG = reinterpret_cast<decltype(EndGamePhaseSharedOG)>(Shared);
    for (uint8_t* const Call : Calls)
    {
        Hooks::RedirectCall(L"AFortGameModeAthena::EndGamePhaseShared (ForceReviveFromDBNO)", Call, reinterpret_cast<void*>(&EndGamePhaseSharedHK));
    }
#endif
}

#if WITH_SERVER_CODE
// 11.31 (CL-10800459) moved ServerBotManagerClass to the game mode and cut the manager's making out entirely: the bots
// mutator's BeginPlay (11.31 0x16414A0, 13.00 0x1E97790) only reads the game mode's ServerBotManager (+0x12E8; 13.00
// +0x1340) and, when there is one, calls SetBotMutator; nothing but the constructors writes it and no stub of the call is
// left. 🟡 Best guess: Epic's game mode makes it from its own class before the match starts; Core makes it once the
// playlist's bots mutator is in (13.00+: starts the one CreateServerBotManagerForPlaylist made), and hands it the
// mutator itself (Core's SetBotMutator, which also starts the services 11.30 needed). Not copied before 13.00: the
// mutator's bBotHostileToHumanPlayersOnly into the manager (+0x1D8, unreflected), which BeginPlay does only when the
// manager already exists. bPlaylistMutatorOnly: only for a bots mutator the playlist's modifiers have already spawned,
// none without one (that waits for ForceNativeBots, from ReadyToStartMatch).
static void MakeServerBotManager(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, bool bPlaylistMutatorOnly)
{
    if (!AFortGameModeAthena::HasServerBotManagerClass() || AFortAthenaMutator_Bots::HasServerBotManagerClass() || (GameMode->GetServerBotManager() && !GameMode->IsServerBotManagerWaitingForPlaylist()) || !FCoreAthenaBotManager::HasNativePlayerBots()
        || !UFortServerBotManagerAthena::IsAvailable() || !AFortAthenaMutator_Bots::IsAvailable())
    {
        return;
    }
    const auto BotMutators = UGameplayStatics::GetAllActorsOfClass(GameMode, AFortAthenaMutator_Bots::StaticClass());
    if (BotMutators.Num() > 0)
    {
        GameMode->CreateServerBotManager(nullptr, reinterpret_cast<AFortAthenaMutator_Bots*>(BotMutators[0]));
    }
    // A playlist with no bots mutator still spawns AI through the game mode's manager: 12.00's Battle Lab Bot Grenades
    // (B_Athena_FrenchYedoc_*'s BeginPlay: GetServerBotManager, IsValid, SpawnBot with its BotData; SpawnBot 0x18B2D00
    // and its configure step 0x18A4650 need only the manager's world and CachedGameMode), and Season 12's henchmen and
    // bosses (BP_MANG_Spawner's SpawnAndConfigureAI spawns through GetServerBotManager) on every playlist whose
    // AdditionalLevelsServerOnly bring the spy bases' *_MANG levels, Arena's Playlist_ShowdownAlt_* among them (12.21:
    // ten MANG levels, its OverrideGameData keeps Default.Mang.Spawner.ShouldSpawn and the Boss rows at 1, and no
    // Phoebe modifier), where none spawned (CoreV2 #1088). 🟡 Best guess, as above: Epic's game mode made the manager
    // whatever the playlist. Core makes the mutator-less one only once no forced Phoebe can come (a sandbox playlist
    // never gets one; elsewhere ForceNativeBots has settled or Force player AIs is off), so a forced mutator still
    // finds none and gets its own. Off is only taken from a report of the match's own mode: one from before its playlist
    // is of the mode the server waits on, and a tournament's own bots or a mode's lobby fill came too late after it.
    else if (!bPlaylistMutatorOnly)
    {
        const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(GameMode);
        const bool bAwaitsReport = Watch && Watch->bMatchPlaylist && !Watch->bMatchPlaylistReported && !Watch->bUnsupported;
        // ForceNativeBots places none once the warmup is over, whatever the backend still says.
        const bool bForcedMayCome = GameState->GamePhase <= EAthenaGamePhase::GetWarmup()
            && (bAwaitsReport || !FCoreAthenaBotManager::Get() || FCoreAthenaBotManager::Get()->IsNativeBotsForcePending());
        if (bForcedMayCome && !FCoreAthenaBotManager::SandboxPlaylistKind(GameState->GetCurrentPlaylist()))
        {
            return;
        }
        // Its bots' loot and item tags, which SetBotMutator starts elsewhere: with the loot octree empty, 12.41's Bot Grenade
        // bots found nothing to loot, and PatrolAround sent them all to the storm circle's place, the map's centre (CoreV2
        // #1211). The on-ground POIs stay empty here: the build's own fill is only called by its SetBotMutator (12.00
        // 0x18B01D0 -> 0x1895A50), so without a mutator Epic's bots had none to travel to either.
        if (GameMode->CreateServerBotManager(nullptr, nullptr))
        {
            GameMode->GetServerBotManager()->StartBotMutatorServices();
        }
        // A mode the panel has the bots off in has its line already (ReportWarmup).
        const FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get();
        if (BotManager && !(Watch && Watch->bLoggedBotsModeOff))
        {
            BotManager->LogNoNativeBots(GameState->GetCurrentPlaylist());
        }
    }
}
#endif

void AFortGameModeAthena::HandleCurrentPlaylistLoaded(const FGameplayTagContainer* PlaylistContextTags)
{
#if WITH_SERVER_CODE
    if (PlaylistContextTags)
    {
        SetPlaylistContextTags(*PlaylistContextTags);
        // 11.30's Star Wars event: its playlists' match servers were the show's mesh Edges (Athena/CoreGalileoMeshRoot.h).
        FCoreGalileoMeshRoot::SetUp(this, *PlaylistContextTags);
    }
    // The game state broadcasts it right after the playlist's modifiers registered (OnPlaylistDataLoadCompleted, 6.01
    // 0xC1C6A0, after UpdatePlaylistDependentData), so their mutators have taken the match's property overrides.
    // The playlist's own bots mutator is in, so its manager starts here where ReadyToStartMatch hasn't yet. Too late on
    // 13.00 for what reads the manager as it starts (CreateServerBotManagerForPlaylist): the broadcast waits for the loot's
    // item definitions there (0x1D90BD0, an async load after UpdatePlaylistDependentData), one frame after the levels show.
    if (AFortGameStateAthena* const ManagerGameState = AthenaGameStateOf(this))
    {
        MakeServerBotManager(this, ManagerGameState, true);
    }
    if (AFortAthenaMutator_Gibson::StaticClass())
    {
        for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortAthenaMutator_Gibson::StaticClass()))
        {
            reinterpret_cast<AFortAthenaMutator_Gibson*>(Mutator)->MakeSquadCompositionLibrary();
        }
    }
    // Best guess: Epic's game mode calls OnGameModeMutatorRegistered as each mutator registers with it. No call of the slot on
    // a mutator was found on 12.61 or 15.10, so it runs here, once the playlist's have all registered. For two of the three
    // classes with a body: VehicleSwap's would add the surfboards' vehicle override, whose event Core-Backend doesn't send.
    if (AFortAthenaMutator_EnvironmentalDamage::StaticClass())
    {
        for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortAthenaMutator_EnvironmentalDamage::StaticClass()))
        {
            AFortAthenaMutator_EnvironmentalDamage* const EnvironmentalDamage = reinterpret_cast<AFortAthenaMutator_EnvironmentalDamage*>(Mutator);
            if (EnvironmentalDamage->OnGameModeMutatorRegistered())
            {
                const float Multiplier = EnvironmentalDamage->DamageMultiplier;
                UE_LOG(LogFortGameModeAthena, Log, TEXT("%s registered with the game mode: environment damage x%.2f%s"), *EnvironmentalDamage->GetName(), Multiplier,
                    Multiplier == 0.0f ? L", vehicles break nothing" : L"");
            }
        }
    }
    if (AFortAthenaMutator_SafezoneBlacklist::HasBlacklistEntries())
    {
        for (AActor* const Mutator : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), AFortAthenaMutator_SafezoneBlacklist::StaticClass()))
        {
            AFortAthenaMutator_SafezoneBlacklist* const Blacklist = reinterpret_cast<AFortAthenaMutator_SafezoneBlacklist*>(Mutator);
            const TArray<UObject*>& Entries = Blacklist->BlacklistEntries;
            const int32_t NumEntries = Entries.Num();
            if (NumEntries > 0 && Blacklist->OnGameModeMutatorRegistered())
            {
                UE_LOG(LogFortGameModeAthena, Log, TEXT("%s registered with the game mode: the storm stays out of the places of %d of its %d entries"), *Blacklist->GetName(), Entries.Num(),
                    NumEntries);
            }
        }
    }
    RequestNativeBotSettings(this);
    LetNextMatchPlayersIn(true);
    if (AFortGameStateAthena* GameState = AthenaGameStateOf(this))
    {
        GameState->ReportPropertyOverrides();
        GameState->ApplyMutatorGameDifficulty();
        // The mutators the playlist's modifiers spawned, as the game mode and the game state heard of them: the lists
        // the game's own code asks (a death's respawn, Disco Domination's score and dance floors). Nothing to say on a
        // playlist without mutators.
        const TArray<UObject*>* ModeList = GetGameplayMutatorList();
        const TArray<UObject*>* StateList = GameState->GetGameplayMutatorList();
        const int32_t ModeMutators = ModeList ? ModeList->Num() : 0;
        const int32_t StateMutators = StateList ? StateList->Num() : 0;
        if (ModeMutators > 0 || StateMutators > 0)
        {
            UFortPlaylistAthena* Playlist = GameState->GetCurrentPlaylist();
            UE_LOG(LogFortGameModeAthena, Log, TEXT("PLAYLIST: %s's mutators: %d answer for the game mode, %d for the game state%s"), Playlist ? *Playlist->PlaylistNameText() : L"the playlist",
                ModeMutators, StateMutators, AFortGameStateAthena::HasAllowRespawning() ? (GameState->bAllowRespawning ? L"; bAllowRespawning is set" : L"; bAllowRespawning isn't set") : L"");
        }
        if (AFortAthenaMutator_DadBro* const DadBro = AFortAthenaMutator_DadBro::GetCurrent(this))
        {
            DadBro->StartListening();
        }
        // The match abandon process (9.20 on, CoreV2 #758) marks a short team CanAbandon, and its timeout kicks the team
        // unless each player answered Continue. The answer comes only from FortTournamentAbandonMatchDialog (9.30 on),
        // which UFortHUDScoringAlert opens; the HUD's scoring alert is the Showdown one (ShowdownScoringHUD_C,
        // AbandonMatchClass TournamentAbandonMatchDialog_C), built in a Showdown match: a 9.00 Arena client logs
        // "[UFortShowdownScoringHUDAlert] OnGamePhaseChanged" (logs694), a 9.41 Playlist_DefaultSquad client nothing and
        // was kicked with no dialog to answer (logs758/r3). Epic's Showdown playlists are also the ones without squad fill
        // (bAllowSquadFillOption false, bEnforceFullSquadInUI). So the process runs, as configured, in the Showdown
        // playlists (IsShowdownPlaylist) and is off for any other match.
        // 11.11 (CL-10082788) reads the option only in a tournament's match: LockTeamsForMatchAbandon covers the others.
        if (UFortPlaylistAthena* MatchPlaylist = AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr)
        {
            UFortRuntimeOptions* RuntimeOptions = UFortRuntimeOptions::HasEnableMatchAbandonProcess() ? UFortRuntimeOptions::GetMutable() : nullptr;
            bool* const Enable = RuntimeOptions ? &RuntimeOptions->GetMember_bEnableMatchAbandonProcess()
                : AFortPlayerStateAthena::HasMatchAbandonState() && Member_bEnableMatchAbandonProcess.IsAvailable() ? &GetMember_bEnableMatchAbandonProcess() : nullptr;
            if (Enable)
            {
                // The configured value, read before Core first changes it (one match per server process).
                static const bool bConfigured = *Enable;
                *Enable = bConfigured && MatchPlaylist->IsShowdownPlaylist();
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Match abandon: the process is %s for %s (configured %s; its dialog is the Showdown HUD's)"), *Enable ? L"on" : L"off",
                    *MatchPlaylist->PlaylistNameText(), bConfigured ? L"on" : L"off");
            }
        }
        // 6.10's in-game tournaments (CoreV2 #418): a Showdown playlist's match is a tournament's, once, as it loads.
        UFortPlaylistAthena* Playlist = AFortPlayerStateAthena::FindStaticFunction_ClientReportTeamKill() && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
        if (Playlist && Playlist->IsShowdownPlaylist())
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Tournament: %s is a tournament's playlist: each team's eliminations go to its players as they grow (ClientReportTeamKill), its stats once ")
                TEXT("its match is reported (%s), and its placement as the game state's TeamsLeft and the players' Place replicate"),
                *Playlist->PlaylistNameText(), AFortPlayerStateAthena::FindStaticFunction_ClientNotifyTournamentStatsFinal()
                    ? L"ClientNotifyTournamentStatsFinal" : L"this build has no ClientNotifyTournamentStatsFinal");
        }
    }
    // A playlist that brings its players back says how far over their death once, as it loads (#411).
    // Where the game state has the rule it isn't asked with no player: 14.30's AFortAthenaMutator_Argon reads the player's
    // team unchecked (0x1320790).
    AFortGameStateAthena* const RuleState = AFortGameStateZone::HasIsRespawningAllowed() ? AthenaGameStateOf(this) : nullptr;
    UFortPlaylistAthena* const RespawnPlaylist = RuleState && UFortPlaylistAthena::HasRespawnType() && AFortGameStateAthena::HasCurrentPlaylist() ? RuleState->GetCurrentPlaylist() : nullptr;
    if (RespawnPlaylist ? RespawnPlaylist->RespawnType != EAthenaRespawnType::GetNone() : !AFortGameStateZone::HasIsRespawningAllowed() && IsRespawningAllowed(nullptr))
    {
        // Before 5.41 the height is the bus's over each death: said as the bus's height in the world.
        UWorld* LogWorld = GetWorld();
        AFortGameStateAthena* LogState = LogWorld ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(LogWorld->GetGameState())) : nullptr;
        AFortAthenaMapInfo* MapInfo = LogState ? static_cast<AFortAthenaMapInfo*>(LogState->MapInfo) : nullptr;
        const float FlightHeight = MapInfo ? MapInfo->GetAircraftFlightHeight() : -1.0f;
        if (UFortPlaylistAthena::HasRespawnHeight())
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match's playlist brings its players back %.0f over where they died (the playlist's RespawnHeight, or 10000 where that is no height to ")
                TEXT("skydive from; the bus flies at %.0f)"), GetRespawnHeight(FVector(0.0f, 0.0f, 0.0f)), FlightHeight);
        }
        else
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the match's playlist brings its players back as high as the bus flies, %.0f (%s; 10000 over a death where that is no height to skydive from)"),
                FlightHeight, FlightHeight >= 0.0f ? L"the map info's AircraftHeight over the map info" : L"this build's map info has no AircraftHeight");
        }
    }
    // Creative (#602, #604): the islands' AI (8.00+ creature spawners) walks the navmesh the islands' own invoker boxes
    // build, on the geometry of the island levels and playsets that stream in during the match. Without the static
    // meshes' navigation collision that geometry isn't navigation relevant: a headless 8.30 Creative server with
    // Temp_Island_Flat_60x60_001 streamed into FortVolumeActor_2 had the volume's CreativeVolumeNavInvoker but no navmesh
    // on the island for 4 minutes (the rift's Deimos_EQS_RiftSlots failed, every creature's spawn at the rift's own spot
    // collided), and had it within 30 s once the meshes had theirs. The playlist is known only now; the meshes that
    // stream in later get theirs in their own PostLoad.
    if (AFortPlayerControllerAthena::IsCreativeMatch(this))
    {
        UNavCollision::CreateOnServer();
    }
    FMatchEvents& Events = MatchEventsOf(this);
    // 7.00's Creative, for the log only: what the hub has once the playlist's levels (Athena_Playground,
    // PG_Island_GroupMaster, StarterIsland) have streamed in and their rifts registered (each as it begins play).
    if (AFortPlayerControllerAthena::IsCreativeMatch(this) && !Events.CreativeHubTimer.IsValid())
    {
        SetGameModeTimer(this, Events.CreativeHubTimer, CreativeHubLogDelay, [](AFortGameModeAthena* GameMode) { AFortCreativePortalManager::LogHub(GameMode); });
    }
    if (!Events.IslandEventTimer.IsValid())
    {
        SetGameModeTimer(this, Events.IslandEventTimer, IslandEventLogDelay, [](AFortGameModeAthena* GameMode)
        {
            ReportIslandEvent(GameMode, L"as the match's playlist is in");
            FTimerHandle& Timer = MatchEventsOf(GameMode).IslandEventTimer;
            Timer.Invalidate();
            SetGameModeTimer(GameMode, Timer, IslandEncounterLogDelay, [](AFortGameModeAthena* Athena) { ReportIslandEvent(Athena, L"a minute later"); });
        });
    }
    TakeGatedPlacedVehicles(this);
    if (!Events.PlaylistTimer.IsValid())
    {
        SetGameModeTimer(this, Events.PlaylistTimer, NextTickDelay, &AfterCurrentPlaylistLoaded);
    }
#endif
}

void AFortGameModeAthena::HandlePawnDied()
{
#if WITH_SERVER_CODE
    FMatchEvents& Events = MatchEventsOf(this);
    if (!Events.PlayersTimer.IsValid())
    {
        SetGameModeTimer(this, Events.PlayersTimer, NextTickDelay, &CheckMatchPlayers);
    }
#endif
}

// Who the players spectating a dead pawn watch next: SpectateOnDeath, which looks every two seconds, takes the dead view
// target's KillerForSpectatorRotation (6.00 0xC6C450; 7.40 0xD92DA0 and 13.00 0x1DCC0E0 in the pick it calls), a
// teammate first. Without one it is the first pawn alive, whoever that is. A player's pawn gets it from OnPawnDied; a
// player bot's, and the pawn of a player who left (AFortDisconnectedAIController), have no such controller, and nothing
// here set it for them. Best guess at Epic's place: the pawn's death, which OnDied is.
static void SetKillerForSpectators(AActor* DamagedActor, AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    AFortPlayerPawnAthena* Pawn = AFortPlayerPawnAthena::HasKillerForSpectatorRotation() ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(DamagedActor)) : nullptr;
    // A Guided Missile's shooter, not the missile (AFortPlayerControllerAthena::OnPawnDied).
    APawn* const KillerPawn = AFortRemoteControlledPawnAthena::ToPlayersOwnPawn(InstigatedBy ? InstigatedBy->GetPawn() : nullptr);
    if (Pawn && KillerPawn && KillerPawn != static_cast<APawn*>(Pawn) && !static_cast<APawn*>(Pawn->KillerForSpectatorRotation))
    {
        Pawn->KillerForSpectatorRotation = KillerPawn;
    }
#endif
}

// The death of a pawn whose player left the match (bIsDisconnectedPawn). Up to 9.10 its stand-in was a player controller, so
// AFortPlayerControllerAthena::OnPawnDied handled it as any player's. An AFortDisconnectedAIController has no handler of its
// own and the pawn's death (9.41 0x11E1EB0) only tells the mutators and broadcasts OnFortPlayerDied and OnDied, so nobody
// saw who eliminated the player and the eliminator got nothing. Epic's 9.00 notes: they can be damaged and count for
// elimination points. The player state is still there, replicated (AddInactivePlayer, 9.41 0x1134760), and Logout has taken
// the player out of the match. Best guess at Epic's place: the pawn's death, which OnDied is.
static void HandleDisconnectedPawnDied(AFortGameModeAthena* GameMode, AActor* DamagedActor, AController* InstigatedBy)
{
#if WITH_SERVER_CODE
    AFortPawn* const Pawn = AFortPawn::HasIsDisconnectedPawn() ? Cast<AFortPawn>(reinterpret_cast<UObject*>(DamagedActor)) : nullptr;
    AController* const StandIn = Pawn && Pawn->bIsDisconnectedPawn ? static_cast<AController*>(Pawn->Controller) : nullptr;
    AFortPlayerStateAthena* const State = StandIn && !Cast<APlayerController>(reinterpret_cast<UObject*>(StandIn))
        ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(StandIn->PlayerState))) : nullptr;
    if (!State || !AFortPlayerStateAthena::HasSetDeathInfo())
    {
        return;
    }
    // The minute is over (AFortPawn::KillDisconnectedPawn, 9.41 0x18ED080): no elimination, and silent.
    const FGameplayTag SilentTag{ FName(L"Gameplay.Effect.InstantDeath.Silent", FNAME_Find) };
    if (AFortPawn::HasDeathTags() && !SilentTag.TagName.IsNone() && Pawn->DeathTags.HasTag(SilentTag))
    {
        return;
    }
    AFortPlayerStateAthena* const KillerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State->StoreDeath(Pawn, InstigatedBy != StandIn ? InstigatedBy : nullptr)));
    const uint8_t DeathCause = AFortPlayerStateAthena::HasToDeathCause() ? static_cast<uint8_t>(State->DeathInfo.DeathCause) : EDeathCause::GetUnspecified();
    // The storm and a fall name whoever hurt the pawn last.
    const bool bEarned = KillerState && KillerState != State && static_cast<uint8_t>(KillerState->TeamIndex) != static_cast<uint8_t>(State->TeamIndex)
        && DeathCause != EDeathCause::GetOutsideSafeZone() && DeathCause != EDeathCause::GetFallDamage();
    GameMode->NoteRespawnDeath(State, bEarned ? KillerState : nullptr);
    if (AFortGameStateAthena* const GameState = bEarned ? AthenaGameStateOf(GameMode) : nullptr)
    {
        AFortAthenaAIBotController::AddPlayerBotKill(GameMode, KillerState);
        if (FCoreAthenaBotManager* const BotManager = FCoreAthenaBotManager::Get())
        {
            BotManager->OnRespawningPlayerKilled(KillerState);
        }
        GameState->OnPostEarnedKill(KillerState);
        AFortPlayerControllerAthena::SendEarnedEliminationEvent(KillerState, Pawn);
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s, who left the match, died (cause %d, %s)"), *State->GetPlayerName(), static_cast<int32_t>(DeathCause),
        bEarned ? *KillerState->GetPlayerName() : L"nobody's elimination");
#endif
}

// A player bot's death, logged with its killer, place and whether its controller was still in the aircraft (Core's).
static void LogBotDeath(AFortGameModeAthena* GameMode, AActor* DamagedActor, float Damage, AController* InstigatedBy, AActor* DamageCauser, const FVector& HitLocation, FName BoneName)
{
#if WITH_SERVER_CODE
    // Core's diagnostic for Epic's player bots (11.00+, Phoebe): the server logs no bot death of its own. Whether the bot's
    // controller is still in the aircraft says whether it ever left the bus (UFortControllerComponent_Aircraft, which
    // BP_PhoebePlayerController has; AFortAthenaAIBotController's exit needs IsInAircraft).
    APawn* Pawn = Cast<APawn>(reinterpret_cast<UObject*>(DamagedActor));
    AController* Controller = Pawn ? static_cast<AController*>(Pawn->Controller) : nullptr;
    if (!Pawn || !Controller || Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)))
    {
        return;
    }
    const AFortGameStateAthena* GameState = AthenaGameStateOf(GameMode);
    UClass* AircraftClass = UFortControllerComponent_Aircraft::StaticClass();
    const TArray<UActorComponent*> Components = AircraftClass ? Controller->GetComponentsByClass(AircraftClass) : TArray<UActorComponent*>();
    const UFortControllerComponent_Aircraft* Aircraft = Components.Num() > 0 ? reinterpret_cast<const UFortControllerComponent_Aircraft*>(Components[0]) : nullptr;
    const AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
    // The cause by its name and the death's tags: a death with no damage and no killer is a ForceKill, whose reason is
    // the tag. 12.00-12.61's henchmen and bosses (BP_MangPlayerPawn_Parent) answer storm damage (OnDamageServer, a
    // Gameplay.Damage.OutsideSafeZone tag) with NPC.Ability.NonAttack.TeleportOut, which GAS_MANG's GAB_StormDespawn_MANG
    // turns into ForceKill(Gameplay.Effect.InstantDeath.Silent) 0-3 s later: the build's own despawn, which ToDeathCause
    // (12.60 0x1A5F1C0) maps to no cause (Unspecified, 50).
    FString Cause = TEXT("not stored yet");
    if (State && AFortPlayerStateAthena::HasSetDeathInfo() && FDeathInfo::HasInitialized() && State->DeathInfo.bInitialized)
    {
        const uint8_t Value = static_cast<uint8_t>(State->DeathInfo.DeathCause);
        const FString Name = EDeathCause::StaticEnumInfo().GetValueName(Value);
        Cause = FString::FromInt(Value) + (Name.IsEmpty() ? FString() : L" (" + Name + L")");
    }
    if (AFortPawn* const FortPawn = AFortPawn::HasDeathTags() ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Pawn)) : nullptr)
    {
        const TArray<FGameplayTag>& Tags = static_cast<const FGameplayTagContainer&>(FortPawn->DeathTags).GameplayTags;
        Cause += Tags.Num() > 0 ? L", death tags " : L", no death tags";
        for (int32_t Index = 0; Index < Tags.Num(); ++Index)
        {
            Cause += (Index > 0 ? L", " : L"") + Tags[Index].TagName.ToString();
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: %s (%s) died: %.0f damage by %s with %s, at (%.0f, %.0f, %.0f) bone %s, %s; phase %s, death cause %s"), *Pawn->GetName(),
        *Controller->GetName(), Damage, InstigatedBy ? *InstigatedBy->GetName() : L"nobody",
        DamageCauser ? *DamageCauser->GetName() : L"nothing", HitLocation.X, HitLocation.Y, HitLocation.Z, *BoneName.ToString(),
        !Aircraft ? L"no aircraft component" : (Aircraft->IsInAircraft() ? L"still in the aircraft" : L"not in the aircraft"),
        GameState ? *GameState->GamePhase.ToString() : L"unknown", *Cause);
#endif
}

void AFortGameModeAthena::NoteWarmupDeath(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    // A death on the warmup island, where 6.30 lets players hurt each other (bAllowDamageInWarmup, #452): the player
    // comes back there and stays in the match, so the killer the death stored isn't their eliminator in the match's
    // results (EliminatedBy, which the kills are counted from where the server doesn't count them).
    FMatchResults* Results = PlayerState ? MatchResultsOf(this) : nullptr;
    const FString AccountId = Results ? AccountIdOf(PlayerState) : FString();
    if (AccountId.IsEmpty())
    {
        return;
    }
    FMatchPlayer& Player = Results->Players.FindOrAdd(AccountId);
    NoteStayingDeath(Player, PlayerState);
    AFortPlayerStateAthena* Eliminator = Player.StayingDeathEliminator;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s died on the warmup island (by %s): no elimination, they come back there"), *PlayerState->GetPlayerName(),
        Eliminator && Eliminator != PlayerState ? *Eliminator->GetPlayerName() : L"nobody");
#endif
}

void AFortGameModeAthena::NoteRespawnDeath(AFortPlayerStateAthena* PlayerState, AFortPlayerStateAthena* KillerPlayerState)
{
#if WITH_SERVER_CODE
    // The player comes back (the playlist's respawn) or has left the match already, so the killer the death stored
    // isn't their eliminator out of the match (EliminatedBy, which holds one per player). The elimination is still the
    // killer's: one more of their kills, which the next look at the results gives their KillScore (the HUD's eliminations). A bot that did it counts its
    // own; one the player left is still theirs.
    FMatchResults* Results = PlayerState && !AFortPlayerStateAthena::CountsKills() ? MatchResultsOf(this) : nullptr;
    if (!Results)
    {
        return;
    }
    const FString AccountId = AccountIdOf(PlayerState);
    if (!AccountId.IsEmpty())
    {
        NoteStayingDeath(Results->Players.FindOrAdd(AccountId), PlayerState);
    }
    const FString KillerId = AccountIdOf(KillerPlayerState);
    if (!KillerId.IsEmpty())
    {
        FMatchPlayer& Killer = Results->Players.FindOrAdd(KillerId);
        ++Killer.RespawnKills;
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s eliminated %s, who comes back or had left (%d such eliminations)"), *KillerPlayerState->GetPlayerName(), *PlayerState->GetPlayerName(),
            Killer.RespawnKills);
    }
#endif
}

void AFortGameModeAthena::NoteDeathSourceTags(AFortPlayerControllerAthena* Controller, AFortPlayerStateAthena* PlayerState, AFortPawn* DeadPawn)
{
#if WITH_SERVER_CODE
    FMatchResults* const Results = MatchResultsOf(this);
    const FString AccountId = Results ? AccountIdOf(PlayerState) : FString();
    if (!AccountId.IsEmpty())
    {
        Results->Players.FindOrAdd(AccountId).SourceTags = PlacementSourceTags(Controller, DeadPawn);
    }
#endif
}

void AFortGameModeAthena::NoteEliminatedAgain(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    // EliminatedBy holds one eliminator a player: a player who dies in the match with one from an earlier life came back
    // from it (a Reboot Van, 8.30; a mode that keeps its dead players in, ShouldRemoveFromAlivePlayers). That elimination
    // stays its eliminator's, and the place is free for this death's, which got no elimination before.
    FMatchResults* Results = PlayerState && !AFortPlayerStateAthena::CountsKills() ? MatchResultsOf(this) : nullptr;
    const FString AccountId = Results ? AccountIdOf(PlayerState) : FString();
    FMatchPlayer* const Player = !AccountId.IsEmpty() ? Results->Players.Find(AccountId) : nullptr;
    if (!Player || Player->EliminatedBy.IsEmpty())
    {
        return;
    }
    if (FMatchPlayer* const Eliminator = Results->Players.Find(Player->EliminatedBy); Eliminator && Eliminator->Team != Player->Team)
    {
        ++Eliminator->RespawnKills;
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s is eliminated again, %s keeps the earlier elimination (%d such eliminations)"), *PlayerState->GetPlayerName(),
            *Player->EliminatedBy, Eliminator->RespawnKills);
    }
    Player->EliminatedBy = FString();
#endif
}

void AFortGameModeAthena::NoteEliminatedBy(AFortPlayerStateAthena* PlayerState, AFortPlayerStateAthena* KillerPlayerState)
{
#if WITH_SERVER_CODE
    FMatchResults* const Results = PlayerState && KillerPlayerState && !AFortPlayerStateAthena::CountsKills() ? MatchResultsOf(this) : nullptr;
    const FString AccountId = Results ? AccountIdOf(PlayerState) : FString();
    const FString KillerId = Results ? AccountIdOf(KillerPlayerState) : FString();
    if (!AccountId.IsEmpty() && !KillerId.IsEmpty())
    {
        Results->Players.FindOrAdd(AccountId).EliminatedBy = KillerId;
    }
#endif
}

void AFortGameModeAthena::QueueTeamForServerRemoval(uint8_t Team)
{
#if WITH_SERVER_CODE
    // Core's reconstruction: 21.40 names it (its lambdas), and no build has its body. 7.20 (CL-4727874) keeps its three
    // log lines with no code left that uses them: "QueueTeamForServerRemoval: ForceKickAfterDeathMode = %i,
    // ForceKickAfterDeathTime = %f" (0x3CDEAB0), "QueueTeamForServerRemoval: bShouldKick result = %s" (0x3CDED10) and
    // "Queuing all players in team [%s] to be kicked from spectating after %f seconds" (0x3CDEE00, the team as an
    // EFortTeam). The v7.20 notes: "Players will automatically be removed from the match after 60 seconds of spectating
    // after being eliminated", which the Showdown playlists ask for (ForceKickAfterDeathMode KickAll,
    // ForceKickAfterDeathTime 60; HandleCurrentPlaylistLoaded copies them, 0xD0E167). The kick is the game session's, as
    // the game mode's other kicks are (a player who didn't load, 0xD0D76B). Core's: KickPrivate kicks nobody, as nothing
    // tells Core which matches count as private (no shipped playlist uses it), and the reason text is Core's (Epic's
    // went with the code).
    UWorld* World = HasForceKickAfterDeath() ? GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    const uint8_t Mode = ForceKickAfterDeathMode;
    const float KickTime = ForceKickAfterDeathTime;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("QueueTeamForServerRemoval: ForceKickAfterDeathMode = %d, ForceKickAfterDeathTime = %f"), static_cast<int32_t>(Mode), KickTime);
    const bool bShouldKick = Mode == EForceKickAfterDeathMode::GetKickAll();
    UE_LOG(LogFortGameModeAthena, Log, TEXT("QueueTeamForServerRemoval: bShouldKick result = %s"), bShouldKick ? L"true" : L"false");
    if (!bShouldKick || !Finder::ResolveGameSessionKickLive())
    {
        return;
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Queuing all players in team [%s] to be kicked from spectating after %f seconds"), *EFortTeam{ Team }.ToString(), KickTime);
    const TWeakObjectPtr<AFortGameModeAthena> WeakThis(this);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, Team]()
    {
        AFortGameModeAthena* GameMode = WeakThis.Get();
        UWorld* GameWorld = GameMode ? GameMode->GetWorld() : nullptr;
        AGameSession* Session = GameMode ? static_cast<AGameSession*>(GameMode->GameSession) : nullptr;
        if (!GameWorld || !Session)
        {
            return;
        }
        // The team's players still here (a controller that left is gone already), each kicked from spectating.
        TArray<AFortPlayerControllerAthena*> Players;
        for (FConstPlayerControllerIterator Iterator = GameWorld->GetPlayerControllerIterator(); Iterator; ++Iterator)
        {
            AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Iterator->Get()));
            AFortPlayerStateAthena* State = Controller
                ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Controller)->PlayerState))) : nullptr;
            if (State && static_cast<uint8_t>(State->TeamIndex) == Team)
            {
                Players.Add(Controller);
            }
        }
        const FText Reason = UKismetTextLibrary::Conv_StringToText(FString(L"You were removed from the match after being eliminated."));
        int32_t Kicked = 0;
        for (AFortPlayerControllerAthena* Controller : Players)
        {
            Kicked += Session->KickPlayer(reinterpret_cast<APlayerController*>(Controller), Reason) ? 1 : 0;
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("QueueTeamForServerRemoval: team [%s]'s %d of %d players kicked from spectating"), *EFortTeam{ Team }.ToString(), Kicked, Players.Num());
    }), FMath::Max(KickTime, 0.01f), false);
#endif
}

void AFortGameModeAthena::NotePlayerOut(AFortPlayerControllerAthena* Controller, bool bOut)
{
#if WITH_SERVER_CODE
    FMatchResults* Results = Controller ? MatchResultsOf(this) : nullptr;
    const FString AccountId = Results ? AccountIdOf(Controller->PlayerState) : FString();
    if (!AccountId.IsEmpty())
    {
        Results->Players.FindOrAdd(AccountId).bOut = bOut;
    }
#endif
}

void AFortGameModeAthena::K2_OnLogout(AController* ExitingController)
{
#if WITH_SERVER_CODE
    // AGameModeBase::Logout's event, which AFortGameModeAthena::Logout reaches through its Super before it takes a player
    // still in the match out of it (13.00 0x1D472E0, 10.40 0x11CE420, 7.40: RemoveFromAlivePlayers with the logged out
    // cause, and its win check). A pawn that died as its player left (PawnLeavingGame) had OnPawnDied first and isn't
    // among the alive players here. The rest had none of its work: a player still in the bus, and on the builds with
    // AFortDisconnectedAIController (10.40+) one whose pawn is left standing. So their team got no place, which its
    // players already out wait for, and with Core's bots in the match the win check, which reads the bots in PlayersLeft
    // and not among the alive players, gave the one other player left the win.
    AFortPlayerControllerAthena* Player = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(ExitingController));
    // 15.00+: before anything else, as the character stays in the talk otherwise.
    UFortPlayerConversationComponent::ServerAbortConversation(Player);
    // 15.00+: bars are kept however the player leaves, as Epic's stash was written all through the match.
    if (UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(Player))
    {
        InventoryService->ReleaseGlobalCurrencyStash();
    }
    AFortGameStateAthena* GameState = Player ? AthenaGameStateOf(this) : nullptr;
    AFortPlayerStateAthena* State = GameState ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState))) : nullptr;
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    if (!State || GameState->GamePhase <= EAthenaGamePhase::GetWarmup()
        || GameState->GamePhase >= EAthenaGamePhase::GetEndGame() || !Alive.Contains(Player) || AFortPlayerControllerAthena::IsCreativeMatch(this))
    {
        return;
    }
    if (AFortAthenaMutator_Bodyguard* const Bodyguard = AFortAthenaMutator_Bodyguard::GetCurrent(GetWorld()))
    {
        Bodyguard->AFortGameModeAthena_OnLogout(ExitingController);
    }
    // The end of the leaving: AController::Destroyed runs Logout, then AActor::Destroyed broadcasts OnDestroyed.
    reinterpret_cast<AActor*>(Player)->OnDestroyed.AddUniqueDynamic(this, PlayerDestroyedHandler->GetFName());
    // Marvel Standoff's last three may be the ones who stay.
    if (AFortAthenaMutator_PlayerMarker* const PlayerMarker = AFortAthenaMutator_PlayerMarker::GetCurrent(GetWorld()))
    {
        PlayerMarker->UpdateMarkersOfTeamNextTick(static_cast<uint8_t>(State->TeamIndex));
    }

    FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get();
    if (!Natives::AFortPlayerControllerAthena_SetTeamPlace)
    {
        // Up to 1.9 only the win check: the place's native isn't looked for where the pawn-death handler is the build's own.
        if (BotManager)
        {
            BotManager->HoldNativeWinCheck(GameState, IsSquadPlay(GameState));
        }
        return;
    }
    State->SecondsAlive = State->GetSecondsAlive();
    bool bTeamOut = false;
    const bool bPlace = PlaceTeamOutWithPlayer(this, GameState, Player, State, bTeamOut);
    const bool bEscaped = AFortAthenaMutator_Heist::HasEscaped(this, State);
    if (FMatchResults* Results = MatchResultsOf(this))
    {
        if (FMatchPlayer* Result = UpdateMatchPlayer(*Results, State))
        {
            Result->Kills = State->GetKills();
            Result->BotKills = FMath::Min(FCoreAthenaBotManager::BotKillsOf(State), FMath::Max(Result->Kills, 0));
            Result->bLeftAsLast = bPlace;
            Result->bOut = Result->bOut || bEscaped;
        }
        if (bEscaped)
        {
            // Nobody may have died since the van left, which is what has the results looked at: the winner's report, medals
            // and quest progress go out now, while their controller is here.
            CheckMatchResults(this, *Results);
        }
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s leaves the match alive (place %d, %d players and %d teams left with them)"), *Player->GetName(), static_cast<int32_t>(State->Place),
        static_cast<int32_t>(GameState->PlayersLeft), static_cast<int32_t>(GameState->TeamsLeft));
    if (BotManager)
    {
        BotManager->HoldNativeWinCheck(GameState, IsSquadPlay(GameState));
    }
#endif
}

bool AFortGameModeAthena::HasTeammateInMatch(const AController* Controller)
{
    // Without the list a teammate may be in.
    return !HasAlivePlayers() || CountTeammatesInMatch(Controller) > 0;
}

int32_t AFortGameModeAthena::CountTeammatesInMatch(const AController* Controller)
{
    if (!HasAlivePlayers())
    {
        return 0;
    }
    const auto TeamOf = [](const AController* Member) -> int32_t
    {
        const AFortPlayerStateAthena* const State = Member ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Member->PlayerState))) : nullptr;
        return State ? static_cast<int32_t>(static_cast<uint8_t>(State->TeamIndex)) : INDEX_NONE;
    };
    const int32_t Team = TeamOf(Controller);
    const auto IsTeammate = [&](const AController* Member) { return Member != Controller && Team != INDEX_NONE && TeamOf(Member) == Team; };
    int32_t NumTeammates = 0;
    const TArray<AFortPlayerControllerAthena*>& Players = AlivePlayers;
    for (AFortPlayerControllerAthena* const Player : Players)
    {
        if (IsTeammate(reinterpret_cast<const AController*>(Player)))
        {
            ++NumTeammates;
        }
    }
    if (HasAliveBots())
    {
        const TArray<AFortAthenaAIBotController*>& Bots = AliveBots;
        for (AFortAthenaAIBotController* const Bot : Bots)
        {
            if (IsTeammate(reinterpret_cast<const AController*>(Bot)))
            {
                ++NumTeammates;
            }
        }
    }
    return NumTeammates;
}

void AFortGameModeAthena::RemoveFromAliveBotsWithFinisher(AFortAthenaAIBotController* BotController, APawn* FinisherPawn)
{
#if WITH_SERVER_CODE
    // The victory slow motion (the game state's OnWinnerAnnounced) plays on a winner's client when WinningTeam arrives as
    // 4 or more (15.10 OnRep_WinningTeam 0x2121920, the same from 12.00 to 21.40) or when ClientNotify(Team)Won names
    // their own pawn as the finisher. The playlist's first team is 3, the one Core's first player gets, so that player
    // needs the finisher, and 12.00 to 15.30's RemoveFromAliveBots (15.10 0x20E01B0) passes its win check none: a match
    // whose last opponent was a bot ended without it (#1308). Epic fixed that in 15.50: the bot's death keeps the
    // instigator's pawn (FinisherPawn, +0xDC0, 0x1FE572E) and RemoveFromAliveBots hands it on (0x231921E).
    // So the removal that would end the match is made here, without its win check (bIsTeamSwitching), and the check gets
    // the finisher. The game's own removal follows (OnAgentGameOver): the bot is no longer in AliveBots, and the win
    // check does nothing outside the Aircraft and SafeZones phases.
    // From 15.00 the pawn calls the bot's own death handler itself after OnDied (15.10 0x2B70560). Up to 14.60 OnPossess
    // binds it to OnDied, and BindPossessedPawnDied puts Core's ahead of it.
    AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
    if (!GameState || !BotController || !FinisherPawn || GameState->TeamsLeft != 2 || !HasAliveBots() || !Finder::ResolveRemoveFromAliveBotsLive()
        || !static_cast<const TArray<AFortAthenaAIBotController*>&>(AliveBots).Contains(BotController))
    {
        return;
    }
    const int32_t PreviousPlayersLeft = GameState->PlayersLeft;
    const int32_t PreviousTeamsLeft = GameState->TeamsLeft;
    Natives::AFortGameModeAthena_RemoveFromAliveBots(this, BotController, true);
    Natives::AFortGameModeAthena_CheckWinConditionOnPlayerRemoval(this, nullptr, nullptr, PreviousPlayersLeft, PreviousTeamsLeft, FinisherPawn, nullptr, EDeathCause::GetUnspecified());
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s is out, finished by %s (%d teams left, game phase %d)"), *BotController->GetName(), *FinisherPawn->GetName(),
        static_cast<int32_t>(GameState->TeamsLeft), static_cast<int32_t>(static_cast<uint8_t>(GameState->GamePhase)));
#endif
}

void AFortGameModeAthena::OnTeamBotOut(AFortAthenaAIBotController* Bot, AFortPlayerStateAthena* BotState)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
    AFortTeamInfo* const Team = BotState && AFortPlayerState::HasPlayerTeam() && AFortTeamInfo::HasTeamMembers() ? static_cast<AFortTeamInfo*>(BotState->PlayerTeam) : nullptr;
    if (!GameState || !Team || GameState->GamePhase <= EAthenaGamePhase::GetWarmup() || AFortAthenaAIBotController::HasTeamBotsLeft(BotState, Bot)
        || (GameState->GamePhase == EAthenaGamePhase::GetAircraft() && HasTeammateInMatch(reinterpret_cast<const AController*>(Bot))))
    {
        return;
    }
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    TArray<AFortPlayerControllerAthena*> Players;
    for (AController* const Member : static_cast<const TArray<AController*>&>(Team->TeamMembers))
    {
        AFortPlayerControllerAthena* const Player = Member ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Member)) : nullptr;
        if (Player && Alive.Contains(Player))
        {
            return;
        }
        if (Player)
        {
            Players.Add(Player);
        }
    }
    // A bots' own team too: once no player is left, the bots' win (12.00 0x17AF9C0, 13.00 0x1D40E70) goes to the first
    // teams with members and without it, and a dead bot stays a member until its controller is destroyed.
    AFortTeamInfoAthena* const AthenaTeam = Cast<AFortTeamInfoAthena>(reinterpret_cast<UObject*>(Team));
    if (AthenaTeam && AthenaTeam->SetTeamIsDead())
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: team %d's last bot is out, the team is dead (bTeamIsDead, %d teams left)"), static_cast<int32_t>(static_cast<uint8_t>(BotState->TeamIndex)),
            static_cast<int32_t>(GameState->TeamsLeft));
    }
    const uint8_t TeamIndex = static_cast<uint8_t>(BotState->TeamIndex);
    FMatchResults* const Results = MatchResultsOf(this);
    if (GameState->GamePhase >= EAthenaGamePhase::GetEndGame() || !Results || !Natives::AFortPlayerControllerAthena_SetTeamPlace)
    {
        return;
    }
    // The place its players would have got as the last of them went out (AFortPlayerControllerAthena::OnPawnDied): the
    // build's RemoveFromAliveBots (12.61 0x194D860) has no part for it. Epic likely placed the team there. It ran before
    // this and took the team off TeamsLeft up to 11.31 (0x12A9720, from OnPossesedPawnDied 0x12AB760): OnPossess bound it
    // to the pawn first. From 12.00 it runs after this (BindPossessedPawnDied). 11.00 binds a native handler instead, order
    // unread: a bot still among the alive ones has its team still counted.
    const bool bStillCounted = HasAliveBots() && static_cast<const TArray<AFortAthenaAIBotController*>&>(AliveBots).Contains(Bot);
    const int32_t Place = GameState->TeamsLeft + (bStillCounted ? 0 : 1);
    bool bPlaced = false;
    for (AFortPlayerControllerAthena* const Player : Players)
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState)));
        if (State && State->Place <= 0 && !ShouldDeferPlayerTeamPlacementOnPawnDied(reinterpret_cast<AController*>(Player)))
        {
            Player->PlaceTeamOut(GameState, Place);
            bPlaced = true;
        }
    }
    // And those who left: the match's results are looked at the tick after this death.
    for (auto& [AccountId, Player] : Results->Players)
    {
        if (Players.Num() == 0 && Player.Team == TeamIndex && Player.Place == 0 && !Player.bReported)
        {
            Player.Place = Place;
            bPlaced = true;
        }
    }
    if (bPlaced)
    {
        if (HasForceKickAfterDeath())
        {
            QueueTeamForServerRemoval(TeamIndex);
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: team %d, a player's, is out with its last bot (place %d, %d teams left)"), static_cast<int32_t>(TeamIndex), Place, static_cast<int32_t>(GameState->TeamsLeft));
    }
#endif
}

void AFortGameModeAthena::NoteKilledLeaving(AFortPlayerControllerAthena* Controller)
{
#if WITH_SERVER_CODE
    if (FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get())
    {
        BotManager->ReleaseNativeWinCheck();
    }
    FMatchResults* Results = MatchResultsOf(this);
    if (FMatchPlayer* Player = Results ? Results->Players.Find(AccountIdOf(Controller->PlayerState)) : nullptr)
    {
        Player->bLeftAsLast = false;
    }
#endif
}

void AFortGameModeAthena::PrepareAlivePlayerRemoval(AFortPlayerControllerAthena* Player)
{
#if WITH_SERVER_CODE
    // 1.7.2's own handler (0x437C30) calls the zone's first, with the stripped inventory drop in it, then gives the place and
    // calls RemoveFromAlivePlayers (0x3FAE10). That one's solo win is the count from before above 1 (PlayersLeft, which has
    // Core's bots in it) with one alive player after: of two players among bots, one died and the other won at once.
    // Only for that death: 1.9's handler also reads PlayersLeft for what the player outlived.
    // The team win is TeamsLeft at 1 or fewer, once a team whose TeamAlivePlayers count reaches 0 is taken off it: in 50v50
    // the last player of a side died, and the match ended with that side's bots still in. The handler reads the team's
    // place from TeamsLeft before that, so TeamsLeft stays right and the bots are counted into the teams instead.
    AFortGameStateAthena* GameState = !Natives::AFortGameModeAthena_RemoveFromAlivePlayers ? AthenaGameStateOf(this) : nullptr;
    FCoreAthenaBotManager* BotManager = GameState ? FCoreAthenaBotManager::Get() : nullptr;
    const TArray<AFortPlayerControllerAthena*>& Alive = AlivePlayers;
    if (!BotManager || GameState->GamePhase <= EAthenaGamePhase::GetWarmup() || !Alive.Contains(Player))
    {
        return;
    }
    if (IsSquadPlay(GameState))
    {
        BotManager->HoldNativeTeamWinCheck();
    }
    else if (Alive.Num() == 2)
    {
        BotManager->HoldNativeWinCheck(GameState, false);
    }
    // The bots' recount and win check, the tick after.
    MatchEventsOf(this).bPlayerLeft = true;
    HandlePawnDied();
#endif
}

void AFortGameModeAthena::HandlePlayerDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    // Logout has taken the player out: the counts are right again before they replicate; the results and the bots' share
    // of the win check come the tick after. A leaver's player state isn't always destroyed (AFortGameModeAthena's
    // AddInactivePlayer keeps it, 10.40 0x11B3E40, 13.00 0x1D29620), so HandlePlayerStateDestroyed can't tell.
    if (FCoreAthenaBotManager* BotManager = FCoreAthenaBotManager::Get())
    {
        BotManager->ReleaseNativeWinCheck();
    }
    MatchEventsOf(this).bPlayerLeft = true;
    HandlePawnDied();
#endif
}

void AFortGameModeAthena::HandlePlayerStateDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    // The player's place as they leave: a player who leaves the match alive is out of it (AFortGameModeAthena's Logout
    // takes them out of the alive players, RemoveFromAlivePlayers), and their team's place comes with it when they were
    // its last. Their player state has left the game state's PlayerArray by now (APlayerState::Destroyed), so it is read
    // here, and the match's results, and the bots' share of Logout's win check, are looked at the tick after.
    AFortPlayerStateAthena* State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(DestroyedActor));
    if (!State)
    {
        return;
    }
    if (FMatchResults* Results = MatchResultsOf(this))
    {
        if (FMatchPlayer* Player = UpdateMatchPlayer(*Results, State))
        {
            Player->Kills = State->GetKills();
            Player->BotKills = FMath::Min(FCoreAthenaBotManager::BotKillsOf(State), FMath::Max(Player->Kills, 0));
            // A winner who leaves before the report has won.
            Player->bOut = Player->bOut || Player->Place == 1;
        }
    }
    MatchEventsOf(this).bPlayerLeft = true;
    HandlePawnDied();
    // Creative (7.00): the leaving player's island is saved and checked in, and their rift is free again.
    AFortPlayerControllerAthena::ReleaseCreativePortal(reinterpret_cast<AFortPlayerState*>(State));
#endif
}

void AFortGameModeAthena::HandlePawnDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(DestroyedActor));
    if (!Pawn)
    {
        return;
    }
    // The replication graph's connections forget the pawn, as a later engine's RemoveNetworkActor has them do for every
    // actor it removes (UReplicationGraph::RemoveActorInfoFromConnections, #411): a dead pawn's entry keeps its tear-off
    // flag, and the next pawn spawned at its address was opened and closed on that connection every frame. Core is told
    // of the match's pawns only (their OnDestroyed); any other actor's entry goes when the world spawns an actor at its
    // address (UReplicationGraph::HandleActorSpawned, #412).
    UWorld* World = GetWorld();
    UNetDriver* Driver = World ? World->GetNetDriver() : nullptr;
    UReplicationGraph* Graph = Driver && Driver->HasReplicationDriver() ? Cast<UReplicationGraph>(reinterpret_cast<UObject*>(static_cast<UReplicationDriver*>(Driver->ReplicationDriver))) : nullptr;
    const int32_t Removed = Graph ? Graph->RemoveActorInfoFromConnections(Pawn) : -1;
    // Each connection's always relevant node lets the pawn go as its LastPawn (9.00, #671): a pawn spawned at its address
    // later, the one a player leaves the bus with, would be taken for it and never sent to them.
    const int32_t Released = UFortReplicationGraphNode_AlwaysRelevant_ForConnection::ForgetDestroyedPawn(Graph, Pawn);
    if (Released > 0)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s (0x%llX) is destroyed, %d connection%s always relevant node let it go as its last pawn"), *Pawn->GetName(),
            reinterpret_cast<uintptr_t>(Pawn), Released, Released == 1 ? L"'s" : L"s'");
    }
    // A dead pawn's line only: the warmup pawns the aircraft phase destroys, alive, would be a line for every player at once.
    const bool bTornOff = Pawn->bTearOff;
    const bool bDying = Pawn->bIsDying;
    if (bTornOff || bDying)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: the dead pawn %s (0x%llX) is destroyed, %s; %s"), *Pawn->GetName(), reinterpret_cast<uintptr_t>(Pawn), bTornOff ? L"torn off" : L"not torn off",
            Removed >= 0 ? *FString::Printf(TEXT("%d connections forget it"), Removed) : Graph ? TEXT("the connections' entries for it are left as they are") : TEXT("no replication graph"));
    }
#endif
}

void AFortGameModeAthena::OnPlayerPossessedPawn(AFortPlayerController* Player, APawn* Pawn)
{
#if WITH_SERVER_CODE
    if (!Player)
    {
        return;
    }
    if (AFortPawn* FortPawn = PawnDiedHandler ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Pawn)) : nullptr)
    {
        FMulticastScriptDelegate& OnDied = FortPawn->OnDied;
        OnDied.AddUniqueDynamic(this, PawnDiedHandler->GetFName());
        if (PawnDestroyedHandler)
        {
            FortPawn->OnDestroyed.AddUniqueDynamic(this, PawnDestroyedHandler->GetFName());
        }
    }
    if (AActor* PlayerState = PlayerStateDestroyedHandler ? reinterpret_cast<AActor*>(static_cast<APlayerState*>(Player->PlayerState)) : nullptr)
    {
        PlayerState->OnDestroyed.AddUniqueDynamic(this, PlayerStateDestroyedHandler->GetFName());
    }
    CheckTeamSwitches(this);
    AFortPlayerControllerAthena::BindCreativeModeEnabledChanged(Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Player)));
    // 7.40: the player's squad and team for the clients' squad maps (GameMemberInfoArray), once the game has placed them
    // (the game mode's squad assignment, 7.40 0xD4DC50, writes SquadId from the session's squads). A player Core places
    // later gets theirs from PlaceLatePlayerInSquad, and a respawn's Possess finds their item already there.
    AFortGameStateAthena* GameState = AthenaGameStateOf(this);
    AFortPlayerStateAthena* AthenaState = GameState ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Player->PlayerState))) : nullptr;
    if (AthenaState)
    {
        GameState->AddPlayerStateToGameMemberInfo(AthenaState);
    }
    // Creative (7.00): the player's rift of the hub, with their last used island loading into it.
    if (AFortPlayerControllerAthena* AthenaPlayer = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Player)))
    {
        AthenaPlayer->ClaimCreativePortal();
    }
    if (AFortAthenaMutator_CobaltHighTower* const HighTower = Pawn ? AFortAthenaMutator_CobaltHighTower::GetCurrent(this) : nullptr)
    {
        HighTower->HandleInitNewPlayer(reinterpret_cast<AController*>(Player));
    }
    if (AFortAthenaMutator_PlayerMarker* const PlayerMarker = Pawn ? AFortAthenaMutator_PlayerMarker::GetCurrent(GetWorld()) : nullptr)
    {
        PlayerMarker->HandleInitNewPlayer(reinterpret_cast<AController*>(Player));
    }
    // The playlist's loadout on the pawn just possessed (8.50's Endgame teams, Slide, Blades, Close Encounters).
    if (Pawn && GameState && GameState->GamePhase >= EAthenaGamePhase::GetWarmup() && GameState->GamePhase < EAthenaGamePhase::GetEndGame())
    {
        GiveMutatorStartingItems(this, reinterpret_cast<AController*>(Player), GameState->GamePhase == EAthenaGamePhase::GetAircraft());
    }
    TryToApplyGameplayEffect(Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Pawn)));
#endif
}

void AFortGameModeAthena::TryToApplyGameplayEffect(AFortPlayerPawn* Pawn)
{
#if WITH_SERVER_CODE
    if (!Pawn || !Finder::ResolveTryToApplyGameplayEffectLive(AFortAthenaMutator_GameplayEffect::EnableMutatorOffset()) || !FFortMutatorIterator::IsAvailable())
    {
        return;
    }
    UAbilitySystemComponent* const AbilitySystem = static_cast<UAbilitySystemComponent*>(Pawn->AbilitySystemComponent);
    for (FFortMutatorIterator It(reinterpret_cast<const AActor*>(Pawn), AthenaGameStateOf(this)); It; ++It)
    {
        AFortAthenaMutator_GameplayEffect* const EffectMutator = AFortAthenaMutator_GameplayEffect::HasGameplayEffectClass() ? Cast<AFortAthenaMutator_GameplayEffect>(It.operator->()) : nullptr;
        UClass* const EffectClass = EffectMutator ? static_cast<UClass*>(EffectMutator->GameplayEffectClass) : nullptr;
        if (EffectClass && AbilitySystem && AbilitySystem->GetGameplayEffectCount(EffectClass) > 0)
        {
            continue;
        }
        if (It->FortGameModeAthena_TryToApplyGameplayEffect(Pawn) == 2)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("TryToApplyGameplayEffect: %s gets %s"), *Pawn->GetName(), EffectClass ? *EffectClass->GetName() : L"a mutator's effect");
            break;
        }
    }
#endif
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandleGamePhaseChanged)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandleGamePhaseChanged();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandleGamePhaseStepChanged)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandleGamePhaseStepChanged();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandleSafeZoneUpdated)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandleSafeZoneUpdated();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandleCurrentPlaylistLoaded)
{
    // The signature's PlaylistContextTags (6.20: PlaylistName, then PlaylistContextTags), read where the broadcast put
    // it, the frame's Locals (ProcessEvent's copy of the parameter struct), by name: a build whose signature has no such
    // parameter passes none.
    const FGameplayTagContainer* PlaylistContextTags = nullptr;
    const FName ParameterName(L"PlaylistContextTags", FNAME_Find);
    uint8_t* const Locals = Natives::FFrame_Locals >= 0 ? P_STACK.Locals : nullptr;
    for (const UProperty* Field = Locals && CurrentPlaylistLoadedHandler && !ParameterName.IsNone() ? CurrentPlaylistLoadedHandler->GetChildProperties() : nullptr;
         Field && !PlaylistContextTags; Field = Field->Next)
    {
        const UProperty* Property = reinterpret_cast<const UProperty*>(Field);
        if (Field->GetFName() == ParameterName && Field->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) && Property->GetSize() == static_cast<int32_t>(sizeof(FGameplayTagContainer)))
        {
            PlaylistContextTags = reinterpret_cast<const FGameplayTagContainer*>(Locals + Property->GetOffset_ForInternal());
        }
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandleCurrentPlaylistLoaded(PlaylistContextTags);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandlePawnDied)
{
    // The parameters are read by name from the signature's properties: OnDied's signature isn't the same in every build
    // (11.00 CL-9603448: DamagedActor, Damage, InstigatedBy, DamageCauser, HitLocation, FHitComponent, BoneName, Momentum).
    const uint8_t* Locals = P_STACK.Locals;
    const auto Param = [Locals](const wchar_t* Name, int32_t Size) -> const void*
    {
        UProperty* Property = Locals && PawnDiedHandler ? PawnDiedHandler->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property && Property->ElementSize == Size ? Property->ContainerPtrToValuePtr<void>(Locals) : nullptr;
    };
    const auto Object = [&Param](const wchar_t* Name) { const void* Value = Param(Name, sizeof(UObject*)); return Value ? *static_cast<UObject* const*>(Value) : nullptr; };
    const void* Damage = Param(L"Damage", sizeof(float));
    const void* HitLocation = Param(L"HitLocation", sizeof(FVector));
    const void* BoneName = Param(L"BoneName", sizeof(FName));
    P_FINISH;
    P_NATIVE_BEGIN;
    AFortGameModeAthena* GameMode = static_cast<AFortGameModeAthena*>(Context);
    SetKillerForSpectators(reinterpret_cast<AActor*>(Object(L"DamagedActor")), reinterpret_cast<AController*>(Object(L"InstigatedBy")));
    LogBotDeath(GameMode, reinterpret_cast<AActor*>(Object(L"DamagedActor")), Damage ? *static_cast<const float*>(Damage) : 0.0f, reinterpret_cast<AController*>(Object(L"InstigatedBy")),
        reinterpret_cast<AActor*>(Object(L"DamageCauser")), HitLocation ? *static_cast<const FVector*>(HitLocation) : FVector(), BoneName ? *static_cast<const FName*>(BoneName) : FName());
    HandleDisconnectedPawnDied(GameMode, reinterpret_cast<AActor*>(Object(L"DamagedActor")), reinterpret_cast<AController*>(Object(L"InstigatedBy")));
    GameMode->HandlePawnDied();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandlePlayerStateDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandlePlayerStateDestroyed(DestroyedActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execK2_OnLogout)
{
    P_GET_OBJECT(AController, ExitingController);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->K2_OnLogout(ExitingController);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandlePlayerDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandlePlayerDestroyed(DestroyedActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortGameModeAthena::execHandlePawnDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortGameModeAthena*>(Context)->HandlePawnDestroyed(DestroyedActor);
    P_NATIVE_END;
}

void AFortGameModeAthena::AddDelegateHandlers()
{
    // The game's broadcasts call each bound UFunction through ProcessEvent (ProcessMulticastDelegate, 5.40 0x2ECA90), so
    // Core's natives go on the Battle Royale game mode's class, the object they are bound with, with each delegate's own
    // parameters.
    UClass* AthenaClass = StaticClass();
    if (!AthenaClass)
    {
        return;
    }
    const auto Add = [AthenaClass](const wchar_t* Name, FNativeFuncPtr Thunk, UClass* DelegateClass, const wchar_t* DelegateName) -> UFunction*
    {
        const UFunction* Signature = DelegateClass ? DelegateClass->FindDelegateSignature(DelegateName) : nullptr;
        return Signature ? AthenaClass->AddNativeFunction(Name, Thunk, Signature) : nullptr;
    };
    GamePhaseChangedHandler = Add(L"HandleGamePhaseChanged", &execHandleGamePhaseChanged, AFortGameStateAthena::StaticClass(), L"GamePhaseChanged");
    GamePhaseStepChangedHandler = Add(L"HandleGamePhaseStepChanged", &execHandleGamePhaseStepChanged, AFortGameStateAthena::StaticClass(), L"GamePhaseStepChanged");
    SafeZoneUpdatedHandler = Add(L"HandleSafeZoneUpdated", &execHandleSafeZoneUpdated, AthenaClass, L"OnSafeZoneUpdated");
    CurrentPlaylistLoadedHandler = Add(L"HandleCurrentPlaylistLoaded", &execHandleCurrentPlaylistLoaded, AFortGameStateAthena::StaticClass(), L"OnCurrentPlaylistLoaded");
    PawnDiedHandler = Add(L"HandlePawnDied", &execHandlePawnDied, AFortPawn::StaticClass(), L"OnDied");
    // Only with the pawns' OnDied: without it the results are looked at with the phase, the leaving player's among them.
    PlayerStateDestroyedHandler = PawnDiedHandler && AActor::HasOnDestroyed() ? Add(L"HandlePlayerStateDestroyed", &execHandlePlayerStateDestroyed, AActor::StaticClass(), L"OnDestroyed") : nullptr;
    // The same delegate on the pawns themselves, bound where their OnDied is.
    PawnDestroyedHandler = PawnDiedHandler && AActor::HasOnDestroyed() ? Add(L"HandlePawnDestroyed", &execHandlePawnDestroyed, AActor::StaticClass(), L"OnDestroyed") : nullptr;
    // A player leaves the match alive: K2_OnLogout is a Blueprint event with no body of its own (13.00's Athena_GameMode has
    // none), so the native goes on this class under the event's name, and the engine's call by name finds it there.
    PlayerDestroyedHandler = PawnDiedHandler && AActor::HasOnDestroyed() ? Add(L"HandlePlayerDestroyed", &execHandlePlayerDestroyed, AActor::StaticClass(), L"OnDestroyed") : nullptr;
    const UFunction* const LogoutEvent = PlayerDestroyedHandler ? AthenaClass->FindFunctionByName(FName(L"K2_OnLogout")) : nullptr;
    if (!LogoutEvent || !AthenaClass->AddNativeFunction(L"K2_OnLogout", &execK2_OnLogout, LogoutEvent))
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: K2_OnLogout has no native, a player who leaves the match alive gives their team no place"));
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: Core's handlers for GamePhaseChanged %s, OnCurrentPlaylistLoaded %s, OnDied %s, OnDestroyed %s (a pawn's %s)"), GamePhaseChangedHandler ? L"added" : L"none",
        CurrentPlaylistLoadedHandler ? L"added" : L"none", PawnDiedHandler ? L"added" : L"none", PlayerStateDestroyedHandler ? L"added" : L"none", PawnDestroyedHandler ? L"added" : L"none");
}

void AFortGameModeAthena::HookVTables()
{
    AddDelegateHandlers();
    FCoreSnowMeshRoot::AddNatives();
    FCoreGalileoMeshRoot::AddNatives();
    // IsRespawningAllowed's own slot (from 6.01), on a Battle Royale server: only a build whose game state reflects
    // bAllowRespawning is looked at.
    if (Configuration::Get().IsBattleRoyale() && StaticClass() && AFortGameStateAthena::HasAllowRespawning())
    {
        Finder::ResolveIsRespawningAllowedLive(GameplayMutatorsOffset(), AFortGameStateAthena::AllowRespawningOffset(), AFortGameStateAthena::AllowRespawningMask());
    }
    // 6.00 has the same function in the same slot (0xFFFF80091AE35CC0), with the flag on the game mode, unreflected, so
    // it is found by its storm rule's reads, and so is 5.41's (0xBF1BF0). Gated to those: neither bAllowRespawning
    // (6.01-6.22) nor the game state's IsRespawningAllowed UFunction (6.30 on), and not before 5.41's changelist: the
    // older 5.x rule wasn't read.
    else if (Configuration::Get().IsBattleRoyale() && Packed::Changelist() >= FirstOwnRespawnRuleChangelist && StaticClass() && !AFortGameStateZone::HasIsRespawningAllowed()
        && GameplayMutatorsOffset() >= 0 && UFortPlaylistAthena::HasRespawnType() && AFortPlayerStateAthena::HasEliminator() && FDeathInfo::HasInitialized())
    {
        Finder::ResolveIsRespawningAllowedLive(GameplayMutatorsOffset(), -1, 0, UFortPlaylistAthena::RespawnTypeOffset(),
            AFortPlayerStateAthena::DeathInfoOffset() + FDeathInfo::InitializedOffset());
    }
    // The game mode's DBNO check for a player (6.31), which Core's player bots ask before they go down.
    // 7.20 (CL-4727874) keeps the game mode's mutators in its mutator list component, which the check walks through a
    // mutator iterator (each component's Mutators).
    const ptrdiff_t ListOffset = GameplayMutatorsOffset() >= 0 ? GameplayMutatorsOffset() : (HasMutatorListComponent() ? UFortMutatorListComponent::MutatorsOffset() : -1);
    if (Configuration::Get().IsBattleRoyale() && StaticClass() && UFortPlaylist::HasDBNOType() && ListOffset >= 0)
    {
        Finder::ResolveDBNOEnabledLive(UFortPlaylist::DBNOTypeOffset(), ListOffset, GameplayMutatorsOffset() < 0);
    }
    // The game session's kick, which QueueTeamForServerRemoval's timer uses (6.10 on), looked for now so a boot shows it.
    if (Configuration::Get().IsBattleRoyale() && StaticClass() && HasForceKickAfterDeath())
    {
        Finder::ResolveGameSessionKickLive();
    }

    // 11.00 (CL-9562734, CL-9603448) strips AFortGameModeAthena::ReadyToStartMatch_Implementation to a remnant that
    // returns false (0x12F4E00), so AGameMode::Tick never starts the match: no HandleMatchHasStarted, no StartWarmupPhase,
    // the game phase stays Setup and the players wait on the loading screen (the Chapter 2 intro's movie never starts).
    UFunction* const ReadyFunction = StaticClass() ? AGameMode::FindStaticFunction_ReadyToStartMatch() : nullptr;
    const int32_t ReadyIndex = ReadyFunction && Configuration::Get().IsBattleRoyale() && Member_WarmupRequiredPlayerCount.IsAvailable() && AFortGameStateAthena::HasPlaylistDataLoadState()
        ? Finder::StrippedAthenaReadyToStartMatchIndex(Finder::ImplementationIndex(ReadyFunction), AFortGameMode::WorldIsReadyOffset(), AGameMode::MatchStateOffset())
        : -1;
    if (ReadyIndex >= 0)
    {
        UObject* AthenaDefault = StaticClass()->GetDefaultObject(false);
        void* const Stripped = AthenaDefault ? (*reinterpret_cast<void***>(AthenaDefault))[ReadyIndex] : nullptr;
        int32_t Restored = 0;
        for (TObjectIterator<UClass> It; It && Stripped; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[ReadyIndex] == Stripped)
            {
                Restored += Hooks::SwapVTable(L"AFortGameModeAthena::ReadyToStartMatch_Implementation", VTable, ReadyIndex, reinterpret_cast<void*>(&ReadyToStartMatch_ImplementationHK)) ? 1 : 0;
            }
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Finder: AFortGameModeAthena::ReadyToStartMatch_Implementation is stripped, restored in %d classes"), Restored);
    }

    UClass* AthenaClass = StaticClass();
    UObject* ZoneDefault = AthenaClass ? AFortGameModeZone::StaticClass()->GetDefaultObject(false) : nullptr;
    void** ZoneVTable = ZoneDefault ? *reinterpret_cast<void***>(ZoneDefault) : nullptr;
    if (!ZoneVTable || !Natives::AFortGameModeZone_SpawnDefaultPawnFor)
    {
        return;
    }

    // AFortGameModeAthena::SpawnDefaultPawnFor_Implementation (1.7.2 0x3FEE60) keeps its four "SpawnDefaultPawnFor:
    // Failed due to no ..." checks and returns null where it spawned the pawn, so nothing spawns: not on the warmup island,
    // not on a warmup respawn, not when jumping from the aircraft or at its forced drop (all RestartPlayer). Its slot is the
    // Zone mode's; the Zone mode's restoration (the checks, then AFortGameMode's spawn at the start spot) is the same, apart
    // from the aircraft (SpawnDefaultPawnFor_Implementation).
    // The first slot holding it: vtables sit back to back (no RTTI), so the next class's repeats it, which
    // Finder::VTableIndex counts as ambiguous.
    int32_t SpawnIndex = -1;
    for (int32_t Index = 0; Index < 0x200 && SpawnIndex < 0; ++Index)
    {
        SpawnIndex = ZoneVTable[Index] == reinterpret_cast<void*>(Natives::AFortGameModeZone_SpawnDefaultPawnFor) ? Index : -1;
    }
    if (SpawnIndex < 0)
    {
        UE_LOG(LogFortGameModeAthena, Error, TEXT("Finder: AFortGameModeZone::SpawnDefaultPawnFor_Implementation's slot not found, Battle Royale players won't spawn"));
        return;
    }
    for (TObjectIterator<UClass> It; SpawnIndex >= 0 && It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(AthenaClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[SpawnIndex] != reinterpret_cast<void*>(&SpawnDefaultPawnFor_ImplementationHK))
        {
            Hooks::SwapVTable(L"AFortGameModeAthena::SpawnDefaultPawnFor_Implementation", VTable, SpawnIndex, reinterpret_cast<void*>(&SpawnDefaultPawnFor_ImplementationHK));
        }
    }
}

APawn* AFortGameModeAthena::SpawnDefaultPawnFor_ImplementationHK(AFortGameModeAthena* This, AController* NewPlayer, AActor* StartSpot)
{
    return This->SpawnDefaultPawnFor_Implementation(NewPlayer, StartSpot);
}

#if WITH_SERVER_CODE
// Core's: the plots in the playlist's additional levels have their own levels too. Those stream in only after the level with
// the plot is visible, which is all AreAllAdditionalPlaylistLevelsVisible waits for. 13.00's and 13.20's
// Apollo_POI_Fortilla_MANG_Foundation is only a plot (StartDisabled), and The Fortilla's BP_MANG_Spawner is in the plot's
// level; its level script moves the plot and turns it on from its own playlist-ready callback (Apollo_WaterSetup_Foundations). The match's
// start opens the navigation's initial lock; a spawner that begins play after that skips its Delay(3), so its playlist-ready
// callback and its faction component's are two next-tick timers of the same expiry (UFortAsyncAction_CurrentPlaylistReady,
// 13.20 Activate 0x1CC8160 -> 0x1CD7590), which the timer heap runs in either order. Run first, the spawner takes the
// component's class default (Athena.Faction.Default.POI.Box): Box Factory's henchmen at The Fortilla. No such wait is
// known of Epic's (best guess: their servers had the playlist long before the players).
static bool AreAdditionalPlaylistLevelsFoundationsVisible(AFortGameStateAthena* GameState)
{
    // A plot whose level never comes in must not keep the match from starting.
    constexpr float MaxWait = 30.0f;
    // A plot without a level is either about to be turned on by its level script (the next tick or two) or stays off.
    constexpr float MaxWaitForPlots = 1.0f;
    constexpr int32_t MinChecksForPlots = 5;
    static FWeakObjectPtr WaitingFor;
    static float WaitStart = 0.0f;
    static int32_t Checks = 0;
    static FString WaitingForPlot;
    UWorld* const World = GameState->GetWorld();
    if (!World || !Natives::ULevelStreaming_IsLevelVisible || Natives::AFortGameState_AdditonalPlaylistLevelsOffset <= 0
        || !ABuildingFoundation::HasLevelStreamInfo() || !ULevelStreaming::HasLoadedLevel() || !ULevelStreaming::HasShouldBeVisible())
    {
        return true;
    }
    TArray<ULevel*> PlaylistLevels;
    const FScriptArray& Entries = *reinterpret_cast<const FScriptArray*>(reinterpret_cast<const uint8_t*>(GameState) + Natives::AFortGameState_AdditonalPlaylistLevelsOffset);
    const uint8_t* Entry = static_cast<const uint8_t*>(Entries.GetData());
    for (int32_t Index = 0; Entry && Index < Entries.Num(); ++Index, Entry += 24)
    {
        ULevelStreaming* const Streaming = *reinterpret_cast<ULevelStreaming* const*>(Entry);
        if (Streaming && Streaming->LoadedLevel)
        {
            PlaylistLevels.Add(Streaming->LoadedLevel);
        }
    }
    if (PlaylistLevels.Num() == 0)
    {
        return true;
    }
    const ABuildingFoundation* Pending = nullptr;
    bool bStreaming = false;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(GameState, ABuildingFoundation::StaticClass()))
    {
        const ABuildingFoundation* const Foundation = static_cast<ABuildingFoundation*>(Actor);
        if (!PlaylistLevels.Contains(Foundation->GetLevel()))
        {
            continue;
        }
        ULevelStreaming* const Streaming = Foundation->LevelStreamInfo;
        if (Streaming ? Streaming->bShouldBeVisible && !Natives::ULevelStreaming_IsLevelVisible(Streaming)
            : ABuildingFoundation::HasFoundationEnabledState() && Foundation->FoundationEnabledState != EDynamicFoundationEnabledState::GetDisabled())
        {
            Pending = Foundation;
            bStreaming = Streaming != nullptr;
            if (bStreaming)
            {
                break;
            }
        }
    }
    const float Now = World->GetTimeSeconds();
    // Once: the wait is over, so a live log shows how.
    const auto StopWaiting = [&](const wchar_t* Why) -> bool
    {
        if (WaitingFor.Get() == GameState && WaitingForPlot.Len() > 0)
        {
            UE_LOG(LogFortGameModeAthena, Log, TEXT("PLAYLIST: the match waited %.1f s for %s's own level: %s"), Now - WaitStart, *WaitingForPlot, Why);
            WaitingForPlot = FString();
        }
        return true;
    };
    if (!Pending)
    {
        return StopWaiting(L"it is in");
    }
    if (WaitingFor.Get() != GameState)
    {
        WaitingFor = FWeakObjectPtr(GameState);
        WaitStart = Now;
        Checks = 0;
        WaitingForPlot = Pending->GetName();
        UE_LOG(LogFortGameModeAthena, Log, TEXT("PLAYLIST: the match waits for %s's own level (a plot in the playlist's additional levels)"), *Pending->GetName());
    }
    ++Checks;
    if (bStreaming)
    {
        return Now - WaitStart >= MaxWait && StopWaiting(L"the time ran out with it still streaming in");
    }
    return Now - WaitStart >= MaxWaitForPlots && Checks >= MinChecksForPlots && StopWaiting(L"the plot was never turned on");
}
#endif

// 10.40 CL-9380822 0x11D8640, 11.00's offsets (Finder::StrippedAthenaReadyToStartMatchIndex).
bool AFortGameModeAthena::ReadyToStartMatch_Implementation()
{
#if WITH_SERVER_CODE
    static const FName WaitingToStart(L"WaitingToStart");
    if (!bWorldIsReady || MatchState != WaitingToStart)
    {
        return false;
    }
    AFortGameStateAthena* GameState = AthenaGameStateOf(this);
    // Testing only (-CoreBotMatch, a headless bots-only match) with Epic's own bots: nobody is assigned, so the world's
    // playlist (the map URL's playlistId) is set as OnGivenMatchAssignment's SetCurrentPlaylistId would, which places
    // its Phoebe mutator, and the match starts with no ready players.
    const bool bBotMatch = Configuration::Get().bBotMatch && FCoreAthenaBotManager::HasNativePlayerBots();
    // It waits for the reservation beacon, which AFortGameSessionDedicated::RegisterServer makes and a real assignment
    // needs: before it, 13.00's hotfix hasn't activated the Gibson and Lager plugins (no Marauders, no sharks) and the
    // dynamic foundations aren't in (The Fortilla's crew spawned over the sea).
    const bool bCanBeAssigned = !AFortGameSession::HasReservationBeacon() || BeaconStateOf(this);
    wchar_t TestPath[256] = {}; // TEST ONLY
    static FWeakObjectPtr TestFor;
    if (bBotMatch && bCanBeAssigned && GameState && TestFor.Get() != GameState && GetEnvironmentVariableW(L"CORE_TEST_PLAYLIST", TestPath, 256))
    {
        TestFor = FWeakObjectPtr(GameState);
        UFortPlaylistAthena* const TestPlaylist = LoadObject<UFortPlaylistAthena>(nullptr, TestPath);
        UE_LOG(LogFortGameModeAthena, Log, TEXT("TEST: playlist %s: %d"), TestPath, TestPlaylist ? static_cast<int32_t>(TestPlaylist->PlaylistId) : -1);
        if (TestPlaylist)
        {
            CurrentPlaylistId = static_cast<int32_t>(TestPlaylist->PlaylistId);
        }
        void SM1Begin(UWorld* World);
        SM1Begin(GetWorld());
    }
    if (bBotMatch && bCanBeAssigned && GameState && !GameState->bPlaylistDataIsLoaded && !GameState->bPlaylistDataIsActivelyLoading && CurrentPlaylistId >= 0)
    {
        static FWeakObjectPtr PlaylistSetFor;
        if (PlaylistSetFor.Get() != GameState)
        {
            PlaylistSetFor = FWeakObjectPtr(GameState);
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: -CoreBotMatch: a match of Epic's bots only, on the world's playlist %d"), static_cast<int32_t>(CurrentPlaylistId));
            AFortAthenaMutator_Bots::ApplyMatchAverageMMR(nullptr);
            CreateServerBotManagerForPlaylist();
            GameState->SetCurrentPlaylistId(static_cast<int32_t>(CurrentPlaylistId));
        }
    }
    if (!GameState || !GameState->bPlaylistDataIsLoaded)
    {
        return false;
    }
    // The playlist's bots mutator's manager is made at OnCurrentPlaylistLoaded (HandleCurrentPlaylistLoaded) where the
    // mutator was in by then; this makes it for one spawned later, and the mutator-less one.
    MakeServerBotManager(this, GameState, false);
    // The bots mutator's BeginPlay waits for the match assignment's broadcast to build its spawning infos and bot count
    // (InitializeMMRInfos), and spawns nothing while the assignment has no players. With no assignment the mutator is
    // given the one player a match needs (the bots fill the rest of the playlist's MaxPlayers) and run here once the
    // playlist is in.
    if (bBotMatch && Finder::ResolvePhoebeInitializeMMRInfosLive())
    {
        static FWeakObjectPtr MMRInfosFor;
        if (MMRInfosFor.Get() != GameState)
        {
            MMRInfosFor = FWeakObjectPtr(GameState);
            for (AActor* Mutator : UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaMutator_Bots::StaticClass()))
            {
                int32_t& AssignedPlayers = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(Mutator) + Natives::AFortAthenaMutator_Bots_AssignedPlayersOffset);
                AssignedPlayers = FMath::Max(AssignedPlayers, 1);
                UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: -CoreBotMatch: %s builds its spawning infos with no match assignment (%d assigned player)"), *Mutator->GetName(), AssignedPlayers);
                Natives::AFortAthenaMutator_Bots_InitializeMMRInfos(reinterpret_cast<AFortAthenaMutator_Bots*>(Mutator));
            }
        }
    }
    AFortVolumeManager* VolumeManager = static_cast<AFortVolumeManager*>(GameState->VolumeManager);
    if (!GameState->AreAllAdditionalPlaylistLevelsLoaded() || !GameState->AreAllAdditionalPlaylistLevelsVisible() || (VolumeManager && VolumeManager->AreIslandsLoading()))
    {
        return false;
    }
    if (bBotMatch)
    {
        if (!AreAdditionalPlaylistLevelsFoundationsVisible(GameState))
        {
            return false;
        }
        bool DBPlayersReady(); if (TestPath[0] && !DBPlayersReady()) { return false; } // TEST ONLY
        // A match that starts with no players is an orphaned server to HandleMatchHasStarted, whose check then ends it
        // OrphanedServerCheckTime later (10 minutes into a headless 11.00 match), mid-match; at 0 it isn't armed.
        if (Member_OrphanedServerCheckTime.IsAvailable())
        {
            OrphanedServerCheckTime = 0.0f;
        }
        // A dead bot's controller goes in PerformDeadBotsCleanup (CL-9603448 0x13C8CC0), and AController::Destroyed
        // calls Logout, whose "Logout called on final player.  Restarting session." ends the match when GetNumPlayers
        // (NumPlayers + NumTravellingPlayers) is 0: the second bot death ended a headless match 199 s in. One
        // travelling player stands in for the player a real match has; nothing travels on a headless test server.
        if (AGameMode::HasNumPlayers() && NumTravellingPlayers <= 0)
        {
            NumTravellingPlayers = 1;
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: -CoreBotMatch: GetNumPlayers counts one travelling player, so a bot's Logout doesn't restart the session"));
        }
        return true;
    }
    return Natives::AFortGameModeAthena_NumReadyPlayers && Natives::AFortGameModeAthena_NumReadyPlayers(this, false) >= WarmupRequiredPlayerCount
        && AreAdditionalPlaylistLevelsFoundationsVisible(GameState);
#else
    return false;
#endif
}

bool AFortGameModeAthena::ReadyToStartMatch_ImplementationHK(AFortGameModeAthena* This)
{
    return This->ReadyToStartMatch_Implementation();
}

#if WITH_SERVER_CODE
namespace
{
    // 9.00's game mode keeps these in unreflected members (+0xA10 the timer, +0xA18 what is left to clear, +0xA28 what stays).
    struct FAreaClearing
    {
        // Whose areas these are: the server's next match has a game mode of its own, and starts with none.
        TWeakObjectPtr<AFortGameModeAthena> GameMode;
        FTimerHandle TimerHandle;
        TArray<FWeakObjectPtr> BuildingsToClear;
        TArray<FWeakObjectPtr> ActorsToKeep;
    };
}

static FAreaClearing AreaClearing;

static void ClearNextBuilding(AFortGameModeAthena* GameMode)
{
    while (AreaClearing.BuildingsToClear.Num() > 0)
    {
        const int32_t Last = AreaClearing.BuildingsToClear.Num() - 1;
        ABuildingActor* const Building = Cast<ABuildingActor>(AreaClearing.BuildingsToClear[Last].Get());
        AreaClearing.BuildingsToClear.RemoveAt(Last);
        if (!Building || Building->IsPendingKill() || Building->bDestroyed)
        {
            continue;
        }
        if (Natives::ABuildingActor_DieIndex < 0)
        {
            Finder::ResolveBuildingRestorationLive(ABuildingSMActor::EditingPlayerOffset());
        }
        if (Natives::ABuildingActor_DieIndex >= 0)
        {
            Building->Die(FGameplayTag{ FName(L"Gameplay.Effect.InstantDeath.StructuralSupport") }, nullptr, reinterpret_cast<AActor*>(GameMode));
        }
        else
        {
            Building->K2_DestroyActor();
        }
        break;
    }
}
#endif

void AFortGameModeAthena::ClearArea(const FClearAreaParams& Area, AActor* Keep)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World || Area.CapsuleRadius <= 0.0f || Area.CapsuleHalfHeight <= 0.0f)
    {
        return;
    }
    if (AreaClearing.GameMode.Get() != this)
    {
        // The last game mode's timer went with it (CreateWeakLambda).
        AreaClearing.GameMode = this;
        AreaClearing.TimerHandle.Invalidate();
        AreaClearing.BuildingsToClear.Empty();
        AreaClearing.ActorsToKeep.Empty();
    }
    AreaClearing.ActorsToKeep.AddUnique(FWeakObjectPtr(reinterpret_cast<UObject*>(Keep)));
    TArray<AActor*> ActorsToKeep;
    for (const FWeakObjectPtr& Kept : AreaClearing.ActorsToKeep)
    {
        if (UObject* const Object = Kept.Get())
        {
            ActorsToKeep.Add(reinterpret_cast<AActor*>(Object));
        }
    }
    // 🟡 The build overlaps with the collision channel 14, which Core has no call for: every object type, for the buildings
    // among what it finds. Core's: no plot (its whole streamed building would go with it) and nothing invulnerable.
    TArray<uint8_t> ObjectTypes;
    for (uint8_t ObjectType = 0; ObjectType < 32; ++ObjectType)
    {
        ObjectTypes.Add(ObjectType);
    }
    const TArray<AActor*> Found = UKismetSystemLibrary::CapsuleOverlapActors(reinterpret_cast<UObject*>(this), Area.Location, Area.CapsuleRadius, Area.CapsuleHalfHeight, ObjectTypes, ABuildingActor::StaticClass(),
        ActorsToKeep);
    int32_t Added = 0;
    for (AActor* const Actor : Found)
    {
        ABuildingActor* const Building = Cast<ABuildingActor>(reinterpret_cast<UObject*>(Actor));
        if (!Building || Building->bDestroyed || (ABuildingFoundation::StaticClass() && Building->IsA(ABuildingFoundation::StaticClass())) || (ABuildingActor::HasInvulnerable() && Building->bIsInvulnerable)
            || static_cast<const FGameplayTagContainer&>(Building->StaticGameplayTags).HasAny(Area.IgnoreTags) || AreaClearing.BuildingsToClear.Contains(FWeakObjectPtr(Building)))
        {
            continue;
        }
        AreaClearing.BuildingsToClear.Add(FWeakObjectPtr(Building));
        ++Added;
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("ClearArea: %d buildings make room for %s at (%.0f, %.0f, %.0f), %.0f around and %.0f up and down"), Added, Keep ? *Keep->GetName() : L"nothing",
        Area.Location.X, Area.Location.Y, Area.Location.Z, Area.CapsuleRadius, Area.CapsuleHalfHeight);
    if (AreaClearing.BuildingsToClear.Num() == 0)
    {
        AreaClearing.ActorsToKeep.Empty();
        return;
    }
    if (AreaClearing.TimerHandle.IsValid())
    {
        return;
    }
    World->GetTimerManager().SetTimer(AreaClearing.TimerHandle, FTimerDelegate::CreateWeakLambda(this, [this]()
    {
        ClearNextBuilding(this);
        if (AreaClearing.BuildingsToClear.Num() == 0)
        {
            GetWorld()->GetTimerManager().ClearTimer(AreaClearing.TimerHandle);
            AreaClearing.ActorsToKeep.Empty();
        }
    }), 0.05f, true);
#endif
}

void AFortGameModeAthena::ClearAreaCall(AFortGameModeAthena* GameMode, const FClearAreaParams& Area, AActor* Keep)
{
    if (GameMode)
    {
        GameMode->ClearArea(Area, Keep);
    }
}

void AFortGameModeAthena::HookCallSites()
{
    for (uint8_t* const Call : Finder::ClearAreaCalls())
    {
        Hooks::RedirectCall(L"AFortGameModeAthena::ClearArea", Call, reinterpret_cast<void*>(&ClearAreaCall));
    }
    // StartAircraftPhase's per-player cleanup after the warmup pawn is destroyed is stripped (a call to the shared empty
    // function), so the warmup island's loot went onto the aircraft (#86). 2.2 compiles in the call it took on 1.8.1 and
    // later (AFortPlayerController::ActivateSlot), which removes nothing, so the loot went onto the aircraft again (#190).
    if (uint8_t* Call = Finder::AircraftPhasePlayerCleanupCall(AFortPlayerController::QuickBarsOffset()))
    {
        Hooks::RedirectCall(L"AFortGameModeAthena::StartAircraftPhase player cleanup", Call, reinterpret_cast<void*>(&AircraftPhasePlayerCleanupCall));
    }
    if (UFortServerBotManagerAthena::IsAvailable() && AFortAthenaMutator_Bots::IsAvailable() && Member_ServerBotManager.IsAvailable())
    {
        bool bReturnsManager = false;
        if (uint8_t* Call = !AFortAthenaMutator_Bots::HasServerBotManagerClass() ? nullptr : Finder::BotMutatorCreateServerBotManagerCall(AFortAthenaMutator_Bots::ServerBotManagerClassOffset(), Member_ServerBotManager.GetOffsetChecked(), &bReturnsManager))
        {
            Hooks::RedirectCall(L"AFortAthenaMutator_Bots::BeginPlay CreateServerBotManager", Call,
                bReturnsManager ? reinterpret_cast<void*>(&CreateServerBotManagerReturnCall) : reinterpret_cast<void*>(&CreateServerBotManagerCall));
        }
        if (Member_SpawningPolicyManager.IsAvailable() && AFortAthenaSpawningPolicyManager::IsAvailable())
        {
            AFortAthenaMutator_Bots::HookWarmupUnpause();
        }
        UFortAthenaMutator_PlayerBotSpawningPolicyData::HookVTables();
    }
}

// FExec's one virtual after its destructor, in the game mode's second vtable; This is the FExec part (16.00 +0xA18).
static bool (*ExecNative)(void* This, UWorld* World, const wchar_t* Cmd, FOutputDevice& Ar) = nullptr;

// AFortGameModeAthena::Exec. The build's (16.00 0x16C9C74) still takes both commands and answers true.
static bool ExecHK(void* This, UWorld* World, const wchar_t* Cmd, FOutputDevice& Ar)
{
    if (!ExecNative(This, World, Cmd, Ar))
    {
        return false;
    }
    AFortGameModeAthena* const GameMode = World && Cmd ? Cast<AFortGameModeAthena>(static_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    AFortSafeZoneIndicator* const Indicator = GameMode ? GameMode->SafeZoneIndicator : nullptr;
    AFortGameStateAthena* const GameState = Indicator ? AthenaGameStateOf(GameMode) : nullptr;
    if (!GameState)
    {
        return true;
    }
    // 15.50 0x22F4AB6 and 0x22F4B01.
    if (FParse::Command(&Cmd, TEXT("SKIPSHRINKSAFEZONE")))
    {
        Indicator->StartShrinkNow(AFortSafeZoneIndicator::SkippedShrinkDuration);
    }
    else if (FParse::Command(&Cmd, TEXT("STARTSHRINKSAFEZONE")) && GameState->GetServerWorldTimeSeconds() < Indicator->SafeZoneStartShrinkTime)
    {
        Indicator->OffsetShrinkTimesFromServerTime(0.0f);
    }
    return true;
}

static void (*GracefulShutdownInitiatedNative)(AFortGameModeAthena* This) = nullptr;

// AFortGameModeAthena::GracefulShutdownInitiated, whose two arguments 16.00 (0x42A0FD8) dropped: a Creative playlist's storm that
// hasn't begun to move does so now, for as long as the players have left (15.50 0x2301C2B to 0x2301CBB).
static void GracefulShutdownInitiatedCall(AFortGameModeAthena* GameMode)
{
    GracefulShutdownInitiatedNative(GameMode);
    AFortSafeZoneIndicator* const Indicator = GameMode->SafeZoneIndicator;
    AFortGameStateAthena* const GameState = Indicator ? AthenaGameStateOf(GameMode) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    const UFortGlobals* const Globals = Playlist ? UFortGlobals::Get() : nullptr;
    if (Globals && Globals->bEnableCreativeMode && UFortPlaylistAthena::HasEnableCreativeMode() && Playlist->bEnableCreativeMode
        && Indicator->SafeZoneStartShrinkTime > GameState->GetServerWorldTimeSeconds())
    {
        Indicator->StartShrinkNow(static_cast<float>(static_cast<int32_t>(GameMode->CreativeModeGracefulShutdownTime)));
    }
}

void AFortGameModeAthena::HookSafeZoneCommands()
{
#if WITH_SERVER_CODE
    uintptr_t Exec = 0;
    for (const uintptr_t Site : Finder::StringRefs(L"SKIPSHRINKSAFEZONE"))
    {
        const uintptr_t Function = Finder::FunctionStart(Site);
        Exec = Function && !Finder::ReadOnlySlotsHolding(Function).empty() ? Function : Exec;
    }
    if (!Exec)
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Finder: AFortGameModeAthena::Exec not found, the storm's console commands do nothing"));
        return;
    }
    for (void** const Slot : Finder::ReadOnlySlotsHolding(Exec))
    {
        Hooks::SwapVTable(L"AFortGameModeAthena::Exec", Slot, 0, reinterpret_cast<void*>(&ExecHK), reinterpret_cast<void**>(&ExecNative));
    }

    // FAKEGRACEFULSHUTDOWN's call in Exec (16.00 0x30FE1C5); the dedicated session's GracefulShutdown (0x483F97D) is the other.
    if (!Member_CreativeModeGracefulShutdownTime.IsAvailable() || !Member_SafeZoneIndicator.IsAvailable())
    {
        return;
    }
    for (const std::pair<uintptr_t, uintptr_t>& Call : Finder::DecodedDirectCalls(Exec))
    {
        if (Finder::ReadsMemberAt(Call.second, static_cast<int32_t>(Member_CreativeModeGracefulShutdownTime.GetOffsetChecked()))
            && Finder::ReadsMemberAt(Call.second, static_cast<int32_t>(Member_SafeZoneIndicator.GetOffsetChecked())))
        {
            GracefulShutdownInitiatedNative = reinterpret_cast<decltype(GracefulShutdownInitiatedNative)>(Call.second);
            break;
        }
    }
    if (!GracefulShutdownInitiatedNative)
    {
        UE_LOG(LogFortGameModeAthena, Warning, TEXT("Finder: AFortGameModeAthena::GracefulShutdownInitiated not found"));
        return;
    }
    for (const uintptr_t Call : Finder::CallsTo(reinterpret_cast<uintptr_t>(GracefulShutdownInitiatedNative), true))
    {
        Hooks::RedirectCall(L"AFortGameModeAthena::GracefulShutdownInitiated", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&GracefulShutdownInitiatedCall));
    }
#endif
}

// The manager CreateServerBotManagerForPlaylist made, until CreateServerBotManager starts it. Core's, not a member of Epic's.
static FWeakObjectPtr ServerBotManagerWaitingForPlaylist;

bool AFortGameModeAthena::IsServerBotManagerWaitingForPlaylist() const
{
    UObject* const Waiting = ServerBotManagerWaitingForPlaylist.Get();
    return Waiting && Waiting == reinterpret_cast<UObject*>(GetServerBotManager());
}

UFortServerBotManagerAthena* AFortGameModeAthena::NewServerBotManager(UClass* InServerBotManagerClass)
{
#if WITH_SERVER_CODE
    // 11.31+ keeps the class on the game mode.
    UClass* const RequestedClass = InServerBotManagerClass ? InServerBotManagerClass : static_cast<UClass*>(ServerBotManagerClass);
    UClass* const ManagerClass = RequestedClass && RequestedClass->IsChildOf(UFortServerBotManagerAthena::StaticClass())
        ? RequestedClass : UFortServerBotManagerAthena::StaticClass();
    UFortServerBotManagerAthena* const Manager = NewObject<UFortServerBotManagerAthena>(reinterpret_cast<UObject*>(this), ManagerClass);
    if (!Manager)
    {
        UE_LOG(LogFortGameModeAthena, Error, TEXT("Battle Royale bots: the game mode couldn't make its server bot manager (%s)"), *ManagerClass->GetName());
        return nullptr;
    }
    ServerBotManager = reinterpret_cast<UObject*>(Manager);
    Manager->CachedGameMode = this;
    Manager->CachedGameState = AthenaGameStateOf(this);
    Manager->CacheAIPopulationTracker(GetWorld());
    return Manager;
#else
    return nullptr;
#endif
}

void AFortGameModeAthena::CreateServerBotManagerForPlaylist()
{
#if WITH_SERVER_CODE
    // 13.00's Marauders (AFortAthenaMutator_Gibson, GameplayMod_Gibson on the default playlists) copy the game mode's
    // ServerBotManager into their CachedBotManager (+0x3F8) once, in InitMutator (CL-13649278 0xACCA60): in BeginPlay
    // (0xACAB30) where the playlist's levels show already, else as the game state broadcasts that they do. Without one they
    // give up for the match ("CachedBotManager is invalid": no patrol paths, no pods, no squads). Epic's server had it
    // before the world began play: UAthenaAISystem::StartPlay takes it from the game mode (its stripped GetServerBotManager
    // call), and the bots mutator's BeginPlay (0x1E97790) hands itself to it. Core's: made as the match's playlist is
    // about to load, before any of its modifiers spawns, and started (CreateServerBotManager: Core's SetBotMutator, the AI
    // system's link, the spawning policies) when it was before, once the playlist's bots mutator is in or none can come.
    // Builds without the Marauders have no mutator that needs it earlier and keep making it then.
    if (!AFortAthenaMutator_Gibson::StaticClass() || !HasServerBotManagerClass() || AFortAthenaMutator_Bots::HasServerBotManagerClass() || GetServerBotManager() || !FCoreAthenaBotManager::HasNativePlayerBots()
        || !UFortServerBotManagerAthena::IsAvailable() || !AFortAthenaMutator_Bots::IsAvailable() || !Finder::ResolveCachePointsOnNavMeshTimerLive())
    {
        return;
    }
    if (UFortServerBotManagerAthena* const Manager = NewServerBotManager(nullptr))
    {
        ServerBotManagerWaitingForPlaylist = FWeakObjectPtr(reinterpret_cast<UObject*>(Manager));
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: the game mode made its server bot manager %s before the match's playlist loads"), *reinterpret_cast<UObject*>(Manager)->GetName());
    }
#endif
}

UObject* AFortGameModeAthena::CreateServerBotManager(UClass* InServerBotManagerClass, AFortAthenaMutator_Bots* InBotMutator)
{
#if WITH_SERVER_CODE
    // The manager goes in the game mode's level (its outer), where its constructor registers its tick functions. One per
    // match: a second bots mutator shares it.
    UFortServerBotManagerAthena* const ExistingManager = GetServerBotManager();
    UFortServerBotManagerAthena* const Manager = ExistingManager ? ExistingManager : NewServerBotManager(InServerBotManagerClass);
    if (!Manager)
    {
        return nullptr;
    }
    Manager->CachedGameMode = this;
    Manager->CachedGameState = AthenaGameStateOf(this);
    Manager->CacheAIPopulationTracker(GetWorld());
    if (IsServerBotManagerWaitingForPlaylist())
    {
        ServerBotManagerWaitingForPlaylist = FWeakObjectPtr();
        Manager->ResetPointsOnNavMesh();
    }
    if (InBotMutator)
    {
        Manager->SetBotMutator(InBotMutator);
    }
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: the game mode made its server bot manager %s for %s"), *reinterpret_cast<UObject*>(Manager)->GetName(),
        InBotMutator ? *reinterpret_cast<UObject*>(InBotMutator)->GetName() : L"no mutator");
    // The world's AI system began play before the playlist's bots mutator made the manager (StartPlay's link found none).
    if (UAthenaAISystem* const AISystem = FCoreAthenaBotManager::HasNativePlayerBots() ? UAthenaAISystem::Get(GetWorld()) : nullptr)
    {
        AISystem->SetPlayerBotManager(Manager);
    }
    CreateSpawningPolicyManager();
    return reinterpret_cast<UObject*>(Manager);
#else
    return GetServerBotManager();
#endif
}

void AFortGameModeAthena::CreateSpawningPolicyManager()
{
#if WITH_SERVER_CODE
    // Core's fallback for Epic's spawn, which 11.00's client build doesn't have: run with the server bot manager, from the
    // bots mutator's BeginPlay. The manager's BeginPlay adds it to the game state's GameplayMutatorObservers (0x17115C0),
    // and the game state hands each observer a playlist modifier's mutators once it has spawned them all (0x1721C70), so
    // the playlist's Phoebe mutator reaches its SpawningPolicyMutatorList and turns its tick on. Core's forced Phoebe
    // isn't a modifier's: it is handed over here (its BeginPlay spawns this manager) or by SpawnPhoebeMutator.
    if (!Member_SpawningPolicyManager.IsAvailable() || !AFortAthenaSpawningPolicyManager::IsAvailable() || SpawningPolicyManager)
    {
        return;
    }
    FTransform SpawnTransform;
    SpawnTransform.Rotation.W = 1.0f;
    AActor* Manager = UGameplayStatics::BeginDeferredActorSpawnFromClass(this, AFortAthenaSpawningPolicyManager::StaticClass(), SpawnTransform,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn, reinterpret_cast<AActor*>(this));
    if (!Manager)
    {
        UE_LOG(LogFortGameModeAthena, Error, TEXT("Battle Royale bots: the game mode couldn't spawn its spawning policy manager, so no bot spawns"));
        return;
    }
    SpawningPolicyManager = reinterpret_cast<UObject*>(Manager);
    UGameplayStatics::FinishSpawningActor(Manager, SpawnTransform);
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale bots: the game mode spawned its spawning policy manager %s"), *reinterpret_cast<UObject*>(Manager)->GetName());
    AFortAthenaMutator_Bots::RegisterForcedMutatorWith(reinterpret_cast<AFortAthenaSpawningPolicyManager*>(Manager));
#endif
}

void AFortGameModeAthena::UnPauseWarmup()
{
#if WITH_SERVER_CODE
    // UpdateWarmupPhase's next tick then starts the warmup's countdown ("Warmup phase initiated").
    if (Natives::AFortGameModeAthena_PauseWarmupOffset > 0)
    {
        *(reinterpret_cast<uint8_t*>(this) + Natives::AFortGameModeAthena_PauseWarmupOffset) &= static_cast<uint8_t>(~Natives::AFortGameModeAthena_PauseWarmupMask);
    }
#endif
}

void AFortGameModeAthena::CreateServerBotManagerCall(AFortGameModeAthena* GameMode, UClass* InServerBotManagerClass, AFortAthenaMutator_Bots* InBotMutator)
{
    if (GameMode)
    {
        GameMode->CreateServerBotManager(InServerBotManagerClass, InBotMutator);
    }
}

UObject* AFortGameModeAthena::CreateServerBotManagerReturnCall(AFortGameModeAthena* GameMode, UClass* InServerBotManagerClass)
{
    UObject* const Manager = GameMode ? GameMode->CreateServerBotManager(InServerBotManagerClass, nullptr) : nullptr;
#if WITH_SERVER_CODE
    // FortServerBotManagerAthena.cpp is built into Core.dll only.
    if (Manager)
    {
        static_cast<UFortServerBotManagerAthena*>(Manager)->StartBotMutatorServicesNextTick();
    }
#endif
    return Manager;
}

void AFortGameModeAthena::AircraftPhasePlayerCleanupCall(AController* Controller, uint8_t InQuickBar, int32_t Slot, float ActivateDelay, bool bUpdatePreviousFocusedSlot)
{
    AFortPlayerControllerAthena* PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));

    // A player boarding in build mode keeps it on their client (#222). The client leaves build mode only when its own
    // quickbar's focus moves off the building bar (FocusSlot, 2.5 0xC5D9D0, pops BuildPreviewModeInputComponent there
    // through 0xE1C490); a focus moved on the server (the pickaxe slot's activation below, or Possess's when the player
    // leaves the aircraft) reaches the client as replicated values, which never run it. Its ClientRestart's
    // RefocusQuickBars (0xE2DBC0) only acts while the building bar still has the focus, so the player landed with the
    // pickaxe in hand and the build preview out. AFortPlayerController's ExecuteInventoryItem (0xE0B390), which a slot
    // activation runs, has the client equip the slot's item through ClientExecuteInventoryItem, and the client focuses it
    // on its own quickbar (0xDFC050 -> 0xC5DDB0); Athena's (0x999F30) executes it on the server only. Send it for the
    // harvesting tool now, forced as the warmup pawn is on its way out, before the server's focus changes (an RPC goes
    // out at once, the quickbars replicate at the end of the tick).
    AFortQuickBars* Bars = PlayerController ? static_cast<AFortQuickBars*>(PlayerController->QuickBars) : nullptr;
    if (Bars && Bars->GetCurrentQuickBar() == EFortQuickBars::GetSecondary())
    {
        FQuickBar& PrimaryQuickBar = Bars->PrimaryQuickBar;
        TStructArray<FQuickBarSlot>& Slots = PrimaryQuickBar.Slots;
        const TArray<FGuid>* SlotItems = nullptr;
        if (Slots.Num() > 0)
        {
            const TArray<FGuid>& HarvestingToolSlotItems = Slots[0].Items;
            SlotItems = &HarvestingToolSlotItems;
        }
        if (SlotItems && SlotItems->Num() > 0)
        {
            PlayerController->ClientExecuteInventoryItem((*SlotItems)[0], 0.0f, true);
            UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s boards the aircraft in build mode, its client takes the harvesting tool"), *PlayerController->GetName());
        }
    }

    if (PlayerController)
    {
        PlayerController->RemoveAllInventoryItems();
#if WITH_SERVER_CODE
        // Best guess at the place: 21.40's ValidateGlobalCurrencyTransaction (0x148DAFF80) refuses a change of the bars before the
        // aircraft phase, and what is given earlier goes with the warmup's items.
        UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(PlayerController);
        const UWorld* const World = InventoryService ? PlayerController->GetWorld() : nullptr;
        if (const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr)
        {
            InventoryService->GrantTransientMatchStartBonusCurrency(*GameState);
        }
#endif
    }

    // Nobody has left this match's bus yet (#708). 9.01 (CL-6428087) sets bHasEverSkydivedFromBus at every landing, the
    // warmup spawn's walking included (0x17422A0), and any build's EndSkydiving sets it after a warmup glide, so the bus
    // jump's ServerRestartPlayer reached PlayerCanRestart's respawn check (0x10215C0 -> 0x102AE20), refused without
    // respawns: every 9.01 player stayed in the bus to its drop end. Nothing left in the build clears the flags before the
    // bus, so they are cleared here, as each player boards.
    AFortPlayerStateZone* ZoneState = PlayerController && AFortPlayerStateZone::HasEverSkydivedFromBus()
        ? Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState)))
        : nullptr;
    if (ZoneState && ZoneState->bHasEverSkydivedFromBus)
    {
        ZoneState->bHasEverSkydivedFromBus = false;
        if (AFortPlayerStateZone::HasEverSkydivedFromBusAndLanded())
        {
            ZoneState->bHasEverSkydivedFromBusAndLanded = false;
        }
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale: %s boards the aircraft with bHasEverSkydivedFromBus set from the warmup, it is cleared so the jump isn't a respawn"), *ZoneState->GetName());
    }

    // Where the call was ActivateSlot's (2.2), the harvesting tool's slot is still activated, once the warmup items are gone.
    if (Natives::AFortPlayerController_ActivateSlot)
    {
        // bForceExecution false, as 7.20's StartAircraftPhase passes it (0xD1C7B8).
        Natives::AFortPlayerController_ActivateSlot(reinterpret_cast<AFortPlayerController*>(Controller), InQuickBar, Slot, ActivateDelay, bUpdatePreviousFocusedSlot, false);
    }
}

// The build's ScoreBuildingConstruction, which ScoreBuildingConstructionHK calls after Core's part (Core's hook data).
static void (*ScoreBuildingConstructionOG)(AFortGameModeAthena* This, AController* Builder, ABuildingSMActor* Building) = nullptr;

void AFortGameModeAthena::HookBuildingVTables()
{
    UClass* AthenaClass = StaticClass();
    UObject* AthenaDefault = AthenaClass && Finder::ResolveScoreBuildingConstructionLive() ? AthenaClass->GetDefaultObject(false) : nullptr;
    void** AthenaVTable = AthenaDefault ? *reinterpret_cast<void***>(AthenaDefault) : nullptr;
    if (!AthenaVTable)
    {
        return;
    }

    // Each Battle Royale game mode class whose slot is the Athena game mode's own (AFortGameMode's, 1.7.2 0x589F50).
    const int32_t Index = Natives::AFortGameMode_ScoreBuildingConstructionIndex;
    void* const Score = AthenaVTable[Index];
    ScoreBuildingConstructionOG = reinterpret_cast<decltype(ScoreBuildingConstructionOG)>(Score);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(AthenaClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Score)
        {
            Hooks::SwapVTable(L"AFortGameModeAthena::ScoreBuildingConstruction", VTable, Index, reinterpret_cast<void*>(&ScoreBuildingConstructionHK));
        }
    }
}

void AFortGameModeAthena::ScoreBuildingConstructionHK(AFortGameModeAthena* This, AController* Builder, ABuildingSMActor* Building)
{
#if WITH_SERVER_CODE
    // A built piece takes its builder's team through the builder's WorldPlayerId: ServerCreateBuildingActor (1.7.2
    // 0x825810, 1.8 0x845D70) initializes the piece with it (0x80DAD0, slot 0xF7), and a piece still on its constructor's
    // Spectator takes the team of the player state with that id (0x4333B0, 1.8 0x47B730: WorldPlayerId +0x540, then
    // SetTeam, slot 0x117). The id was -1 for every Battle Royale player until Athena's own Login reached Core's
    // AFortGameModeZone::Login (CoreV2 #443), and still is where that isn't hooked, so every piece stayed Spectator,
    // and CanBePlayerEdited (0x461EF0, 1.8 0x4646F0) only compares the editor's team with a piece's that isn't: anyone could edit anyone's walls (#120). The game mode scores the piece right after (0x825E72, 1.8
    // 0x8463D2) with its builder, whose team is the one CanBePlayerEdited reads for the editor (the controller's team is
    // its player state's, 0x80CE10, Athena's is TeamIndex, 0x42FE70). An edit's new piece copies the old one's team
    // (ReplaceBuildingActor, 0x47D5D0). Save the World's game modes keep their slot. 7.40 (CL-5046157) reads a building's
    // team from its new replicated TeamIndex, which writing Team alone left at 0, so CanBePlayerEdited (0xE8EF90) skipped
    // its team check and anyone could edit anyone's walls again (#536): ABuildingActor::SetTeam writes both there.
    AFortPlayerStateAthena* PlayerState = Builder ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Builder->PlayerState))) : nullptr;
    if (Building && Building->Role == ROLE_Authority && Building->Team == EFortTeam::GetSpectator())
    {
        if (PlayerState)
        {
            Building->SetTeam(PlayerState->TeamIndex);
        }
        else
        {
            UE_LOG(LogFortGameModeAthena, Warning, TEXT("Battle Royale: %s built by %s has no team, anyone can edit it"), *Building->GetName(), Builder ? *Builder->GetName() : L"nobody");
        }
    }
#endif
    ScoreBuildingConstructionOG(This, Builder, Building);
}

void AFortGameModeAthena::OverrideAISettings(UObject& NewAISettings)
{
#if WITH_SERVER_CODE
    // 5.21's (0xBD80F0): the game mode keeps them, and hands them to the world's navigation system when it is a
    // UAthenaNavSystem (0xA25260, a timer of its own; Core's Battle Royale navigation is its own, AthenaNavSystem.cpp).
    // 21.40's (0x148FD3430) applies their NavigationSystemConfig there. Left out: in 14.00's paks only Mash's and DADBRO's
    // settings have one, with nothing set in it, and 9.30's Mash takes its level's AthenaNavSystemConfigOverride.
    if (!HasAISettings())
    {
        return;
    }
    AISettings = &NewAISettings;
    // 6.x's Battle Royale AI hears the players' footsteps through the world's UAthenaAISystem, whose StartPlay (6.20
    // CL-4497486 0xAABEA0) hands the game mode's AISettings to its perception manager as the world begins play. Here
    // they come later (the match's playlist, after the map loaded), so the perception manager takes them now, as 21.40's
    // does (the only caller of its UAthenaAISystem::OnAISettingsUpdated, 0x15332BC90). Without them it makes no footstep
    // noise, and the Cube Monsters only went for a player who hit them or bumped into them (#428).
    if (UAthenaAISystem* AthenaAISystem = UAthenaAISystem::Get(GetWorld()))
    {
        AthenaAISystem->OnAISettingsUpdated(&NewAISettings);
    }
    // 6.20's (CL-4497486) Battle Royale AI is the match's own: AFortGameModeAthena::CreateAIDirector (0xC67A90, slot
    // 0x180) makes the zone's AI director (AFortGameModeZone::CreateAIDirector, the AIDirectors entry the constructor
    // picks, OverrideAIDirectorIndex 2: Deimos_AIDirector) only when AISettings' bAllowAIDirector is set, and
    // CreateAIGoalManager (0xC67B20, slot 0x181) the goal manager only with bAllowAIGoalManager (UAthenaAISettings' own
    // defaults, 0xA7FB60: a director, no goal manager). AFortGameModeZone::PostInitializeComponents (0xEE5DA0) is the
    // build's only caller of the two, before any playlist, so the game mode has no AISettings then and neither is made.
    // 🟡 Inferred: that Epic's 6.20 makes them here, once the playlist's settings arrive, the way PostInitializeComponents
    // does (each only while the game mode has none). The function that did it is stripped with OnGivenMatchAssignment's
    // playlist part; the settings' two flags and the director's "initial MaxActiveAlive override" are read nowhere else.
    // 21.40 doesn't show it either: PostInitializeComponents (0x149E31450) makes the two, and neither this function, nor its
    // caller, nor OnPlaylistDataLoaded (0x148FD1A70) does.
    // A director made now still gets its WorldReady: the world manager's Tick hands it to every actor that registered
    // since, while it runs (AFortWorldManager, 0xFD5970 case WMS_Running -> 0xFEB580).
    const int32_t DirectorIndex = Natives::AFortGameModeZone_CreateAIDirectorIndex;
    const int32_t GoalManagerIndex = Natives::AFortGameModeZone_CreateAIGoalManagerIndex;
    void** VTable = *reinterpret_cast<void***>(this);
    using FCreate = void (*)(AFortGameModeAthena*);
    if (DirectorIndex >= 0 && !static_cast<AFortAIDirector*>(AIDirector))
    {
        reinterpret_cast<FCreate>(VTable[DirectorIndex])(this);
    }
    if (GoalManagerIndex >= 0 && !static_cast<AFortAIGoalManager*>(AIGoalManager))
    {
        reinterpret_cast<FCreate>(VTable[GoalManagerIndex])(this);
    }
    AFortAIDirector* Director = AIDirector;
    AFortAIGoalManager* GoalManager = AIGoalManager;
    UE_LOG(LogFortGameModeAthena, Log, TEXT("Battle Royale AI: the match's AI settings are %s: AI director %s, goal manager %s"), *NewAISettings.GetName(),
        Director ? *reinterpret_cast<UObject*>(Director)->GetFullName() : DirectorIndex >= 0 ? L"none (the settings allow none)" : L"none (CreateAIDirector's slot wasn't found)",
        GoalManager ? *reinterpret_cast<UObject*>(GoalManager)->GetName() : L"none");
#endif
}

void AFortGameModeAthena::OnGivenMatchAssignment(bool bSuccess, const void* MatchOptions)
{
#if WITH_SERVER_CODE
    // 5.21's (0xBD59E0) takes the matchmaking service's assignment from the game session's delegate (5.30 binds it at
    // 0xBE7BF4; the game session broadcasts it once the service has closed its socket, 0x101E8E0). 5.30 strips it to the
    // shared empty function, so the game state never got the match's playlist: nothing loaded it
    // (LoadCurrentPlaylistData), the game mode's OnPlaylistDataLoaded never ran, the match stayed in its Setup phase and
    // its players on their loading screen (#367).
    if (!bSuccess)
    {
        return;
    }
    // 5.21 first sends the "MatchStarted" analytics event (0xBE1B40), which Core doesn't.
    if (Natives::AFortGameMode_OnGivenMatchAssignment)
    {
        Natives::AFortGameMode_OnGivenMatchAssignment(this, bSuccess, MatchOptions);
    }

    // 5.21's game session gave the game mode the assignment's playlist before this (CurrentPlaylistId, or its name when
    // the id is 0; 0xFF7C90). 5.30's assignment names the playlist (HandleAssignMatchMessage, 0x6F2350, reads the sixth
    // of its bucket's ":" fields as an FName, "PlaylistName: %s") and its game session sets only CurrentBucketId and
    // MatchmakingRegionId from it (0x101DC90), so the name is read from that bucket the same way and set with the game's
    // own SetCurrentPlaylistName (0xE40340).
    // The bucket's ":" fields, empty ones dropped (FString::ParseIntoArray with InCullEmpty).
    const FString& Bucket = static_cast<FString&>(CurrentBucketId);
    TArray<FString> Fields;
    for (int32_t Begin = 0; Begin <= Bucket.Len();)
    {
        int32_t End = Begin;
        while (End < Bucket.Len() && (*Bucket)[End] != L':')
        {
            ++End;
        }
        if (End > Begin)
        {
            Fields.Add(Bucket.Mid(Begin, End - Begin));
        }
        Begin = End + 1;
    }
    if (Fields.Num() >= 6 && Natives::AFortGameMode_SetCurrentPlaylistName)
    {
        Natives::AFortGameMode_SetCurrentPlaylistName(this, FName(*Fields[5]));
    }
    const FName PlaylistName = CurrentPlaylistName;
    const FString PlaylistText = PlaylistName.IsNone() ? FString::FromInt(static_cast<int32_t>(CurrentPlaylistId)) : PlaylistName.ToString();
    UE_LOG(LogFortGameModeAthena, Log, TEXT("PLAYLIST: Assignment Received in AFortGameModeAthena::OnGivenMatchAssignment() PlaylistName is %s (Server-Only)"), *PlaylistText);
    // Epic's server kept the assignment's average MMR for the bots mutator's InitializeMMRInfos, which runs as the
    // playlist's modifiers come in (below). From 8.30 MatchOptions is AssignMatch's matchOptionsV2, a
    // TSharedPtr<FJsonObject> (12.10 0x...F506130 calls TryGetStringField on it; the parser 0x...E602990 keeps it at +0x48);
    // ApplyMatchAverageMMR reads it only where the Phoebe cvars exist (11.00 on).
    AFortAthenaMutator_Bots::ApplyMatchAverageMMR(MatchOptions ? static_cast<const TSharedPtr<FJsonObject, ESPMode::Fast>*>(MatchOptions)->Get() : nullptr);

    CreateServerBotManagerForPlaylist();

    // The game state's playlist (5.21's AFortGameStateAthena::SetCurrentPlaylistId, inlined there): the playlist of that
    // name, else of the game mode's id, unless the game state has it already, loaded or loading.
    if (AFortGameStateAthena* GameState = AthenaGameStateOf(this))
    {
        if (!PlaylistName.IsNone())
        {
            GameState->SetCurrentPlaylistId(PlaylistName);
        }
        else
        {
            GameState->SetCurrentPlaylistId(static_cast<int32_t>(CurrentPlaylistId));
        }
    }
    // Core's choice, not Epic's call site (owner, 2026-11-23): Creative servers take friends again after the assignment.
    AFortGameSession* FortSession = Cast<AFortGameSession>(reinterpret_cast<UObject*>(static_cast<AGameSession*>(GameSession)));
    if (FortSession && AFortPlayerControllerAthena::IsCreativeMatch(this))
    {
        FortSession->AllowFriendsToJoin();
    }
    // Best guess (Core-Backend #597): Epic's server resumes its beacon somewhere between the assignment and the players'
    // arrival, as their clients ask it before they join; that call isn't in the client builds.
    else if (FortSession && AFortGameSession::ClientsWaitForContentBeacon())
    {
        FortSession->PauseBeaconRequests(false);
    }

    // The match is the players the assignment reserved (configuring the beacon left the game session's MaxPlayers at
    // them), and its warmup waits for a tenth of them. Not with -nomcp (nor in the editor).
    AGameSession* Session = static_cast<AGameSession*>(GameSession);
    if (Session && AGameSession::HasMaxPlayers() && HasMaxPlayerCount() && !FParse::Param(FCommandLine::Get(), TEXT("nomcp")))
    {
        const uint8_t Teams = static_cast<uint8_t>(Session->MaxPlayers - Session->MaxSpectators);
        NumTeams = Teams;
        MaxPlayerCount = Teams;
        WarmupRequiredPlayerCount = FMath::Max(1, FMath::FloorToInt(static_cast<float>(Teams) * 0.1f + 0.5f));
    }
    // 5.21 then starts the failed assignment timer, whose handler ("FortGameModeAthena: Failed match assignment,
    // restarting session.") 5.30 strips too, names the positional voice channel (confctl-d-%s), which Core's voice chat
    // doesn't use, and keeps the match options' isMatchStatsDisabled, isProgressionDisabled and custom key in flags the
    // build doesn't reflect (AFortGameMode's own took the custom key above).
    // 7.20 (CL-4727874) has no failed assignment timer: its timeout is gone with the member.
    UE_LOG(LogFortGameModeAthena, Log, TEXT("AFortGameModeAthena::OnGivenMatchAssignment: MaxPlayerCount: %d, NumTeams: %d, WarmupRequiredPlayerCount: %d%s"),
        static_cast<int32_t>(MaxPlayerCount), static_cast<int32_t>(static_cast<uint8_t>(NumTeams)), static_cast<int32_t>(WarmupRequiredPlayerCount),
        HasFailedMatchAssignmentTimeout() ? *FString::Printf(TEXT(", Timeout: %.2f"), static_cast<float>(FailedMatchAssignmentTimeout)) : TEXT(""));
    if (const TSharedPtr<FWarmupWatch, ESPMode::ThreadSafe> Watch = WarmupOf(this))
    {
        Watch->bMatchAssigned = true;
        const AFortGameStateAthena* const GameState = AthenaGameStateOf(this);
        LetNextMatchPlayersIn(GameState && AFortGameStateAthena::HasPlaylistDataLoadState() && GameState->bPlaylistDataIsLoaded);
    }
#endif
}

void AFortGameModeAthena::HookMatchAssignmentVTables()
{
    UClass* AthenaClass = StaticClass();
    UObject* GameModeDefault = AthenaClass ? AFortGameMode::StaticClass()->GetDefaultObject(false) : nullptr;
    void** GameModeVTable = GameModeDefault ? *reinterpret_cast<void***>(GameModeDefault) : nullptr;
    if (!GameModeVTable || !Natives::SharedEmptyFunction || !Finder::ResolveMatchAssignmentLive(GameModeVTable))
    {
        return;
    }
    // Only where the Battle Royale game mode's own is stripped (5.30); 5.21's and earlier keep theirs.
    const int32_t Index = Natives::AFortGameMode_OnGivenMatchAssignmentIndex;
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(AthenaClass) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortGameModeAthena::OnGivenMatchAssignment", VTable, Index, reinterpret_cast<void*>(&OnGivenMatchAssignmentHK));
            ++Swapped;
        }
    }
    if (Swapped > 0)
    {
        UE_LOG(LogFortGameModeAthena, Log, TEXT("Finder: AFortGameModeAthena::OnGivenMatchAssignment is stripped, restored in %d game mode classes"), Swapped);
    }
}

void AFortGameModeAthena::OnGivenMatchAssignmentHK(AFortGameModeAthena* This, bool bSuccess, const void* MatchOptions)
{
    This->OnGivenMatchAssignment(bSuccess, MatchOptions);
}
