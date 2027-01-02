#include "pch.h"
#include "FortGameModeZone.h"
#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "Templates/Sorting.h"
#include "Athena/AI/AthenaAIDirector.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/CoreGalileoMeshRoot.h"
#include "Athena/CorePapayaMeshRoot.h"
#include "Athena/CoreSnowMeshRoot.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator_BasicLimitedLives.h"
#include "Athena/Mutators/FortAthenaMutator_AdHocSquads.h"
#include "Athena/Mutators/FortAthenaMutator_ExternalEmote.h"
#include "Athena/Mutators/FortAthenaMutator_PerkSystemMutator.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnAndSpectateSelect.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Athena/Mutators/FortAthenaMutator_Titanium.h"
#include "Athena/FortPoiManager.h"
#include "Athena/FortPoiVolume.h"
#include "FortGameModeOutpost.h"
#include "Player/FortPlayerStateOutpost.h"
#include "AI/FortAIDirector.h"
#include "AI/FortAIGoalManager.h"
#include "AI/FortNavSystem.h"
#include "AI/Navigation/FortNavigationGraph.h"
#include "AI/Navigation/NavigationSystem.h"
#include "AI/Navigation/NavMeshBoundsVolume.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "HAL/ThreadHeartBeat.h"
#include "BlueprintGameplayTagLibrary.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Athena/GameDataBR.h"
#include "STW/GameDataSTW.h"
#include "FortGameState.h"
#include "FortVisibilityManager.h"
#include "FortZoneTheme.h"
#include "DeployableBases/FortDeployableBaseManager.h"
#include "UI/FrontEnd/FortMissionGenerator.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Online/FortGameSession.h"
#include "Online/FortGameSessionDedicated.h"
#include "Online/FortLobbyBeaconHost.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerControllerZone.h"
#include "Player/FortPlayerState.h"
#include "FortPlayerStartupController.h"
#include "Missions/FortNewPlayerHasBegunPlayParams.h"
#include "Missions/FortPlayerReconnectedParams.h"
#include "STW/FortGameModeEndless.h"
#include "STW/FortGameModeStarlight.h"
#include "FortWorldManager.h"
#include "GameThread.h"
#include "Logging/LogMacros.h"
#include "Building/BuildingActor.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Configuration.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/WeakObjectPtr.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "HAL/PlatformTime.h"
#include "Natives.h"
#include "Pawns/FortAIPawn.h"
#include "ObjectLayout.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_ArsenicCore.h"
#include "FortAthenaMutator_Daybreak.h"
#include "FortAthenaMutator_Bodyguard.h"
#include "FortAthenaMutator_Rebirth.h"
#include "FortAthenaMutator_Vendetta.h"
#include "FortAthenaMutator_Nitrogen.h"
#endif

#include <cfloat>

DEFINE_LOG_CATEGORY_STATIC(LogGameMode, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogGameMode)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogFortPlacement, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogNavigation, Log, All);

// AFortGameMode::SpawnDefaultPawnFor_Implementation's rule for a spot someone is standing on (6.02 0xE5CD63, 6.20
// 0xEF1DA3): another player controller's live AFortPawn less than 6 units from it, across the ground (X and Y).
static constexpr float SpawnSpotTakenDistanceSquared = 36.0f;
// How far above the start spot that spawn puts the pawn, over its half height (6.02 0xE5CA21's constant).
static constexpr float SpawnHeightAboveSpot = 24.0f;
// The player sockets of the pad's mesh, SpawnPads' Player1-4, where the pad has no MaximumNumberOfPlayers of its own.
static constexpr int32_t DefaultSpawnPadPlayers = 4;

static bool IsSpawnSpotTaken(const TArray<FVector>& PlayerLocations, const FVector& Spot)
{
    return PlayerLocations.ContainsByPredicate([&Spot](const FVector& Location)
    {
        const float DX = Location.X - Spot.X;
        const float DY = Location.Y - Spot.Y;
        return DX * DX + DY * DY < SpawnSpotTakenDistanceSquared;
    });
}

APawn* AFortGameModeZone::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
#if WITH_SERVER_CODE
    if (!StartSpot || !NewPlayer)
    {
        return nullptr;
    }

    // The client builds strip the zone's override down to its first checks (6.02 0xE5D050: the start spot, the player,
    // GetDefaultPawnClassForController, the AFortPlayerController cast, GetWorld, then return null; the same stub in 7.40
    // 0xFFFF8009E1440390, 10.40 0xFFFF800893F8F1A0, 11.31 0xFFFF800891AA0780, 12.00 0xFFFF80089082F570, 12.61
    // 0xFFFF80099AED1F10 and 21.40 itself, 0x149E43DD0), so Core's detour replaces it whole, with no original. 21.40
    // names what it had for the spawn pad, GetLocationAndRotationForSpawnPad and TrySpawnDefaultPawn, but no build keeps
    // their bodies. Core's reading, for the spawn pad only: the pad's own spot while no other player stands on it, as
    // AFortGameMode's spawn gives; with someone on it, a free player socket of the same pad, before AFortGameMode's spawn
    // turns the pad down and ChoosePlayerStart falls back to the backup spots (on the Canny Valley outpost those are the
    // husk spawners in the canyon, outside the storm shield: #423).
    if (Member_ActiveSpawnPad.IsAvailable() && StartSpot == static_cast<AActor*>(ActiveSpawnPad) && AFortPlayerController::HasSpawnLoc() && AFortPlayerState::CanSetHomeActor())
    {
        FVector Location;
        FRotator Rotation;
        if (GetLocationAndRotationForSpawnPad(NewPlayer, Location, Rotation))
        {
            if (APawn* Pawn = TrySpawnDefaultPawn(NewPlayer, StartSpot, Location, Rotation))
            {
                return Pawn;
            }
            UE_LOG(LogFortPlacement, Warning, TEXT("SpawnDefaultPawnFor: couldn't spawn %s on the spawn pad's free spot, trying the game's spots"), *NewPlayer->GetName());
        }
    }

    return AFortGameMode::SpawnDefaultPawnFor_Implementation(NewPlayer, StartSpot);
#else
    return nullptr;
#endif
}

bool AFortGameModeZone::GetLocationAndRotationForSpawnPad(AController* Player, FVector& OutLocation, FRotator& OutRotation)
{
#if WITH_SERVER_CODE
    // The pad Blueprint's own placement of its players (BP_PlayerSpawnTeleportPad: MaximumNumberOfPlayers 4, and
    // GetPlayerTeleportTransform(PlayerIndex), the world transform of its mesh's "Player<PlayerIndex + 1>" socket, which
    // its TeleportAllPlayers puts each player on at the mission's end). A pad without it keeps the game's spawn.
    AActor* SpawnPad = Member_ActiveSpawnPad.IsAvailable() ? static_cast<AActor*>(ActiveSpawnPad) : nullptr;
    UFunction* GetPlayerTeleportTransform = SpawnPad ? SpawnPad->FindFunction(FName(L"GetPlayerTeleportTransform", FNAME_Find)) : nullptr;
    UWorld* World = GetWorld();
    if (!GetPlayerTeleportTransform || !World)
    {
        return false;
    }

    // Where the other players are, as AFortGameMode's spawn checks them: their controllers' live AFortPawns.
    TArray<FVector> PlayerLocations;
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const Other = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (!Other || Other == Player)
        {
            continue;
        }
        AFortPawn* Pawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Other->Pawn)));
        if (Pawn && !Pawn->IsDead())
        {
            PlayerLocations.Add(Pawn->GetTransform().GetLocation());
        }
    }

    // The pad's own spot is free: AFortGameMode's spawn puts the player there, as it always has.
    const FVector PadSpot = SpawnPad->GetTransform().GetLocation();
    if (!IsSpawnSpotTaken(PlayerLocations, PadSpot))
    {
        return false;
    }

    // bUseAllSocketsInSpawnPad (true only on BP_DeployableBaseGameMode, Challenge the Horde) is left alone: its readers
    // are stripped with the rest, and what Epic did with it false (every other game mode, the outposts too) isn't known.
    const UProperty* MaximumNumberOfPlayers = SpawnPad->GetClass()->FindPropertyByName(FName(L"MaximumNumberOfPlayers", FNAME_Find));
    const bool bHasMaximum = MaximumNumberOfPlayers && MaximumNumberOfPlayers->GetClass()->HasAnyCastFlag(CASTCLASS_UIntProperty) && MaximumNumberOfPlayers->GetSize() == sizeof(int32_t);
    const int32_t NumPlayerSpots = bHasMaximum ? *MaximumNumberOfPlayers->ContainerPtrToValuePtr<int32_t>(SpawnPad) : DefaultSpawnPadPlayers;
    for (int32_t PlayerIndex = 0; PlayerIndex < FMath::Min(NumPlayerSpots, 16); ++PlayerIndex)
    {
        Reflection::FParams Params(GetPlayerTeleportTransform, true);
        Params.Set(L"PlayerIndex", PlayerIndex);
        if (!Params.Call(SpawnPad))
        {
            return false;
        }
        const FTransform TeleportTransform = Params.Take<FTransform>(L"Teleport Transform");
        const FVector Spot = TeleportTransform.GetLocation();
        // A socket the mesh doesn't have is the mesh's own transform (USceneComponent::GetSocketTransform).
        const FVector FromPad = Spot - PadSpot;
        if (FromPad.X * FromPad.X + FromPad.Y * FromPad.Y + FromPad.Z * FromPad.Z < 1.0f || IsSpawnSpotTaken(PlayerLocations, Spot))
        {
            continue;
        }
        OutLocation = Spot;
        OutRotation = FRotator(0.0f, TeleportTransform.Rotation.Rotator().Yaw, 0.0f);
        UE_LOG(LogFortPlacement, Log, TEXT("SpawnDefaultPawnFor: a player stands on %s, %s spawns on its player spot %d"), *SpawnPad->GetName(), Player ? *Player->GetName() : TEXT("None"), PlayerIndex + 1);
        return true;
    }
    UE_LOG(LogFortPlacement, Log, TEXT("SpawnDefaultPawnFor: %s and all %d of its player spots are taken"), *SpawnPad->GetName(), NumPlayerSpots);
#endif
    return false;
}

APawn* AFortGameModeZone::TrySpawnDefaultPawn(AController* NewPlayer, AActor* StartSpot, const FVector& Location, const FRotator& Rotation)
{
#if WITH_SERVER_CODE
    // AFortGameMode::SpawnDefaultPawnFor_Implementation's spawn at one spot (6.02 0xE5C890, 6.20 0xEF18D0), at the given
    // place instead of the start spot's: the controller's SpawnLoc raised by the pawn's default half height and 24 (Core
    // reads that half height as ACharacter::GetDefaultHalfHeight does, from the class default's capsule), the start spot
    // bound as the player's home actor while they have none, the pawn spawned with the game mode's instigator and
    // AdjustIfPossibleButDontSpawnIfColliding, facing the spot's yaw, and bFailedToRespawn set from the result.
    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(NewPlayer));
    UClass* PawnClass = PlayerController ? GetDefaultPawnClassForController(NewPlayer) : nullptr;
    UWorld* World = PawnClass ? GetWorld() : nullptr;
    AFortPlayerState* PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    if (!World || !AFortPlayerController::HasSpawnLoc() || !AFortPlayerState::CanSetHomeActor())
    {
        return nullptr;
    }

    const ACharacter* PawnDefault = Cast<ACharacter>(PawnClass->GetDefaultObject(false));
    const float HalfHeight = PawnDefault ? PawnDefault->GetDefaultHalfHeight() : 0.0f;
    const FVector SpawnLoc(Location.X, Location.Y, Location.Z + HalfHeight + SpawnHeightAboveSpot);
    PlayerController->SpawnLoc = SpawnLoc;

    if (PlayerState && !static_cast<AActor*>(PlayerState->HomeActor))
    {
        PlayerState->SetHomeActor(StartSpot);
    }

    const float HalfYaw = Rotation.Yaw * (3.1415926535897932f / 360.0f);
    FTransform SpawnTransform;
    SpawnTransform.Rotation.Z = FMath::Sin(HalfYaw);
    SpawnTransform.Rotation.W = FMath::Cos(HalfYaw);
    SpawnTransform.SetLocation(SpawnLoc);

    FActorSpawnParameters SpawnInfo;
    SpawnInfo.Instigator = Instigator;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding;
    APawn* Pawn = Cast<APawn>(World->SpawnActor(PawnClass, &SpawnTransform, SpawnInfo));
    PlayerController->bFailedToRespawn = Pawn == nullptr;
    return Pawn;
#else
    return nullptr;
#endif
}

// The spawn pad's placement query is asynchronous: UEnvQueryManager runs it on its tick over the next frames. Epic's
// PlacePlayerSpawnPad ran it as an instant query (21.40's AFortGameModeZone binds no query completion delegate:
// UEnvQueryManager::RunInstantQuery), which the client builds don't link. So the game mode waits for the async
// query's own completion, as the game's blueprints wait for theirs (5.30's Trap_Floor_Defender_Master binds its
// EQS_DefenderPadTeleportIn query's OnQueryFinishedEvent): the wrapper broadcasts OnQueryFinishedEvent once the
// result is in, which calls Core's OnPlayerSpawnPadQueryFinished native. Where that native couldn't be added
// (HookVTables), the game mode looks for the query's end on a timer, SpawnPadQueryCheckInterval seconds apart, for up
// to twenty seconds.
static constexpr float SpawnPadQueryCheckInterval = 0.1f;
static constexpr int32_t SpawnPadQueryChecks = 200;
static constexpr float BuildingCellSizeXY = 512.0f;
static constexpr float BuildingCellSizeZ = 384.0f;
static constexpr float UnitNavBoundsExtent = 1.0f;

static bool HasPlacementTag(const FGameplayTagContainer& Container, FName Tag)
{
    const auto Matches = [Tag](const FGameplayTag& Owned) { return Owned.TagName == Tag; };
    return Container.GameplayTags.ContainsByPredicate(Matches) || Container.ParentTags.ContainsByPredicate(Matches);
}

static double NowMs()
{
    return FPlatformTime::Seconds() * 1000.0;
}

// The fallback without Core's native: the query has ended once its wrapper has left its manager's running wrappers,
// or, where the build has no such list, once it has a result.
static void CheckQueryEnded(FWeakObjectPtr GameMode, FWeakObjectPtr WorldManager, FWeakObjectPtr Query, int32_t ChecksLeft, bool bSeenRunning)
{
    AFortGameModeZone* Zone = static_cast<AFortGameModeZone*>(GameMode.Get());
    UWorld* World = Zone ? Zone->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }

    UEnvQueryInstanceBlueprintWrapper* PlacementQuery = static_cast<UEnvQueryInstanceBlueprintWrapper*>(Query.Get());
    const TOptional<bool> bRunning = UEnvQueryManager::IsQueryRunning(PlacementQuery);
    bSeenRunning = bSeenRunning || bRunning.Get(false);
    const bool bEnded = !PlacementQuery || (bSeenRunning && !bRunning.Get(true)) || PlacementQuery->GetResultsAsActors().Num() > 0;
    if (!bEnded && ChecksLeft > 0)
    {
        FTimerHandle QueryTimerHandle;
        World->GetTimerManager().SetTimer(QueryTimerHandle, FTimerDelegate::CreateLambda([GameMode, WorldManager, Query, ChecksLeft, bSeenRunning]()
        {
            CheckQueryEnded(GameMode, WorldManager, Query, ChecksLeft - 1, bSeenRunning);
        }), SpawnPadQueryCheckInterval, false);
        return;
    }

    Zone->OnPlayerSpawnPadQueryFinished(static_cast<AFortWorldManager*>(WorldManager.Get()), PlacementQuery);
}

// Until the placement query is done: its OnQueryFinishedEvent calls the game mode's OnPlayerSpawnPadQueryFinished,
// bound before UEnvQueryManager first ticks the query. A query RunEQSQuery couldn't start (FEnvQueryRequest::Execute
// gave it no ID, so its wrapper never joined its manager's running wrappers) never broadcasts: it is done now, with
// no result.
static void WaitForQuery(AFortGameModeZone* Zone, AFortWorldManager* WorldManager, UEnvQueryInstanceBlueprintWrapper* Query)
{
    UFunction* QueryFinished = AFortGameModeZone::GetOnPlayerSpawnPadQueryFinishedFunction();
    if (!QueryFinished || !UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent())
    {
        CheckQueryEnded(FWeakObjectPtr(Zone), FWeakObjectPtr(WorldManager), FWeakObjectPtr(Query), SpawnPadQueryChecks, false);
        return;
    }

    if (UEnvQueryManager::IsQueryRunning(Query) == TOptional<bool>(false))
    {
        Zone->OnPlayerSpawnPadQueryFinished(WorldManager, Query);
        return;
    }
    FMulticastScriptDelegate& OnQueryFinishedEvent = Query->OnQueryFinishedEvent;
    OnQueryFinishedEvent.AddUniqueDynamic(Zone, QueryFinished->GetFName());
}

void AFortGameModeZone::FinishWorldInitialization(AFortWorldManager* WorldManager)
{
#if WITH_SERVER_CODE
    // Battle Royale has no spawn pad, missions or husks: only AFortGameMode's part (bWorldIsReady, which 1.7.2's
    // AFortGameSessionDedicated waits for before it creates an Athena session, 0x6C65E5). AFortGameModeAthena's own
    // override is intact (21.40 0x148FBDA80, 12.61 0xFFFF80099A962F50, 12.00 0xFFFF8008903478A0, 10.40
    // 0xFFFF800893B82570, 7.40 0xFFFF8009E1121A40) and runs right after this (SubclassFinishWorldInitializationHK). Its
    // Super:: call is this function, stripped (21.40 a 3-byte stub, 10.40 to 12.61 nullsub_2, 7.40 a residue,
    // 0xFFFF8009E186D000, that never reaches AFortGameMode's), so this is that part's only run. The rest of the
    // override is the game's: it clears RestartTimerHandle, destroys placed AFortMissions and sets MapInfo
    // (SetUpGameStateMapInfoIfNeeded; none: no warmup or aircraft, 7.40 to 12.61 no warmup without a
    // FortPlayerStartWarmup). Don't repeat any of it here. Only 7.40 to 12.61's pre-Super block (a startup analytics
    // event and the WaitAndFork step, which does nothing without that switch) now runs after this instead of before.
    AFortPawn::BindEquipMontages(GetWorld());
    if (AFortGameModeAthena* Athena = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(this)))
    {
        // Before bWorldIsReady, which the session waits for, then builds its matchmaking buckets from them (CoreV2 #809).
        SetPlaylistsToServe();
        AFortGameMode::FinishWorldInitialization(WorldManager);
        Athena->ApplyContainerSpawnPercents();
        // Epic applies the playlist's tables, then updates the BGA spawners and vending machines from them
        // (AFortGameModeAthena::UpdateLootForBuildingContainers, 21.40 0x148FEA890).
        Athena->ApplyPlaylistDataTablesOnce();
        Athena->UpdateLootForBuildingContainers();
        // 3.0's POI volumes: their brush is stripped from the client paks (FortPoiVolume.cpp).
        AFortPoiVolume::RestorePoiVolumes(GetWorld());
        AFortPoiVolume::RestoreLandmarkTags(GetWorld());
        AFortPoiManager::WatchInitialization(GetWorld());
        ABuildingContainer::LogWorldContainers(GetWorld());
        Athena->StartMatchResults();
        Athena->StartWarmupReports();
        Athena->AskEventCalendarRevision();
        // 8.51's Unvaulting: its Blueprint waits for a mesh network node and the root's state (Athena/CoreSnowMeshRoot.h).
        // Epic's session joined the mesh once the world was ready (AFortGameSession::SetMeshNodeType).
        FCoreSnowMeshRoot::SetUp(Athena);
        // 12.50's Party Royale pool is a mesh Edge from before begin play (CoreV2 #1159); its game state exists now.
        AFortGameMode::SetServerMeshNode(GetWorld());
        FCorePapayaMeshRoot::SetUp(Athena);
        // Season X's map (10.00+): Athena_POI_Foundations' BP_CalendarDynamicPOISelect actors (Dusty Depot's lab, 10.00's
        // Tilted Town, 10.10's Retail Row) watch the calendar only once UFortAsyncAction_MeshNetworkReady (10.10
        // 0x116FA80) answers, which waits while the node type is Unknown, and their OnReady goes on only for Root or
        // Inner. Without a node type the default foundations stay. Epic's match servers took theirs from MeshNode=;
        // "leaf" is an Inner node.
        // Not on 14.60: once the event's content is in, BP_Junior_Loader (The Devourer of Worlds, on every Apollo_Terrain)
        // loads the event's map as soon as the node is Root or Inner, whatever the playlist, and BP_Junior_Scripting's
        // BeginPlay then blocks Gameplay.Action.Player.PlaceMapMarkerInWorld for the match (GloballyBlockAbilitiesWithTags),
        // so no player can mark. Epic's match servers were likely no Root or Inner: an event match loads it from the tag
        // Athena.Playlist.SpecialEvent too, the loader's other branch. The POI actors need none for a match's start there: they
        // also read the calendar once the playlist is in (UFortAsyncAction_CurrentPlaylistReady).
        UFortPlaylistManager* const Playlists = Athena->GetPlaylistManager();
        const bool bHasJuniorEvent = Playlists && Playlists->GetPlaylist(FName(L"Playlist_Junior_32", FNAME_Find));
        if (!bHasJuniorEvent && FindObject<UClass>(nullptr, L"/Game/Athena/Prototype/Blueprints/CalendarProps/BP_CalendarDynamicPOISelect.BP_CalendarDynamicPOISelect_C"))
        {
            // 11.30's Star Wars event leaves its match's world an Edge (Athena/CoreGalileoMeshRoot.h).
            FCoreGalileoMeshRoot::ResetMeshNode(Athena);
            if (AFortGameSession* Session = Cast<AFortGameSession>(reinterpret_cast<UObject*>(static_cast<AGameSession*>(Athena->GameSession))))
            {
                Session->SetMeshNodeType(FString(L"leaf"));
            }
        }
        // The llamas, the spawn percents, the warmup's reports and the results from the game state's GamePhaseChanged,
        // the match's playlist from its OnCurrentPlaylistLoaded.
        Athena->BindMatchEvents();
        FCoreAthenaBotManager::Create(Athena);
        return;
    }

    // Before the missions, whose scripts arm the defenders and survivors they spawn.
    AFortAIPawn::BindWeaponEquipped(GetWorld());
    PlacePlayerSpawnPad(WorldManager);
    if (AFortGameModeEndless* Endless = Cast<AFortGameModeEndless>(reinterpret_cast<UObject*>(this)))
    {
        // Frostnite's primary mission starts once it is loaded and a player has begun play, whichever comes second.
        Endless->BindMissionManagerCreated();
    }
    if (WorldManager)
    {
        WorldManager->CreateMissionManager();
    }
    AFortGameMode::FinishWorldInitialization(WorldManager);

    UWorld* World = GetWorld();
    ABuildingContainer::LogWorldContainers(World);
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState && AFortLobbyBeaconState::HasWorldRecordLoaded())
    {
        // 12.x: the client's JoinFromLobby waits for this flag, which OnInitWorldRecordComplete sets on the lobby state the
        // game state has by then (a lobby state made after the world record never gets it).
        AFortLobbyBeaconState* LobbyGameState = GameState->LobbyGameState;
        UE_LOG(LogGameMode, Log, TEXT("FinishWorldInitialization: LobbyGameState:%s MissionGeneratorDetailsRequirement:%d bWorldRecordLoaded:%d"),
            LobbyGameState ? *LobbyGameState->GetName() : TEXT("none"), LobbyGameState ? static_cast<int32_t>(LobbyGameState->MissionGeneratorDetailsRequirement) : -1,
            LobbyGameState && LobbyGameState->bWorldRecordLoaded ? 1 : 0);
    }
    UBuildingStructuralSupportSystem* SupportSystem = GameState ? static_cast<UBuildingStructuralSupportSystem*>(GameState->StructuralSupportSystem) : nullptr;

    // Epic's world-ready step unlocks navigation with UFortNavSystem::ConfigureAndUnlockBuilding (21.40 0x153439C70,
    // static; its caller is server code no client keeps, this function's 21.40 body is a 3-byte stub): the grid's
    // GridBounds, for every agent, in the persistent level, UniqueID 42, to the virtual PrepareBoundsAndUnlock (6.31
    // 0xB433E0, 7.40 slot 0x66, 12.00/12.61 slot 0x7E, 21.40 slot 0x8F), whose GatherNavigationBounds override (6.31
    // 0xB36A20) adds them to the system's bounds when that level is valid. It then does what the steps below restored
    // one by one (the missing navigation data, the octree, the initial building lock, whose release rebuilds the
    // navmeshes inside those bounds) and gives the main navmesh the AI system's hot spot manager, which they didn't.
    // (#469's husks that never projected onto FortNavMesh-Husk, on 6.31 and 7.00 either way, had a navmesh with no
    // geometry to build on: the static meshes' missing navigation collision, UNavCollision::CreateOnServer.) It also runs
    // the graph's OnWorldInitialized (12.10 0x15F1BA0), which lays the graph out itself wherever the build keeps its
    // body: Core then leaves the cells to it (AFortNavigationGraph::IsOnWorldInitializedIntact), and Core's own copy runs
    // only where it is stripped. Battle Royale doesn't come here: 21.40's intact AFortGameModeAthena::
    // FinishWorldInitialization (0x148FBDA80) doesn't call it.
    bool bPreparedBounds = false;
    UFortNavSystem* const FortNavSys = NavSys ? Cast<UFortNavSystem>(reinterpret_cast<UObject*>(NavSys)) : nullptr;
    FBox GridBounds;
    if (FortNavSys && SupportSystem && SupportSystem->GetGridBounds(GridBounds))
    {
        const TArray<ANavigationData*>& NavDataSet = NavSys->NavDataSet;
        const int32_t NumNavData = NavDataSet.Num();
        const double Started = NowMs();
        bPreparedBounds = UFortNavSystem::ConfigureAndUnlockBuilding(*World, false);
        if (bPreparedBounds)
        {
            const double Elapsed = NowMs() - Started;
            FString Names;
            for (ANavigationData* NavData : NavDataSet)
            {
                Names += Names.IsEmpty() ? L"" : L", ";
                Names += NavData ? reinterpret_cast<UObject*>(NavData)->GetName() : FString(L"none");
            }
            ANavigationData* MainNavData = NavSys->GetDefaultNavDataInstance();
            UE_LOG(LogNavigation, Log, TEXT("PrepareBoundsAndUnlock: navigation bounds (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f) from the building grid, %.3fms; navigation data for %d agents: %s (%d spawned); main %s; build lock 0x%X, octree lock %d"),
                GridBounds.Min.X, GridBounds.Min.Y, GridBounds.Min.Z, GridBounds.Max.X, GridBounds.Max.Y, GridBounds.Max.Z, Elapsed, NavSys->SupportedAgents.Num(), *Names,
                NavDataSet.Num() - NumNavData, MainNavData ? *reinterpret_cast<UObject*>(MainNavData)->GetName() : TEXT("none"), static_cast<uint32_t>(NavSys->NavBuildingLockFlags),
                NavSys->IsNavigationOctreeLocked() ? 1 : 0);
        }
    }

    if (NavSys && !bPreparedBounds)
    {
        // Where PrepareBoundsAndUnlock isn't there (1.1's body is stripped), its steps one by one.
        //
        // The supported agents' navigation data: FortNavMesh-Husk and FortNavMesh-Smasher, the husks' navmeshes (their
        // agents' navigation data and the system's main one), and the graph. Up to 4.5 the navigation system spawns them
        // by itself once the zone's unit NavMeshBoundsVolume is in the world (bAutoCreateNavigationData). From 5.0 (UE
        // 4.21) it doesn't: the world settings' UNavigationSystemModuleConfig takes the navigation system class default's
        // flags only when its class is UNavigationSystemV1 itself (PostInitProperties, 6.00 CL-4395664 0x2BF82A0), so a
        // FortNavSystem config keeps bAutoSpawnMissingNavData false and the system is made with bAutoCreateNavigationData
        // off (CreateAndConfigureNavigationSystem, 0x2BCFF10). A zone whose map saves its navmeshes still gets those
        // registered at world init. A generated zone had none (5.30's Zone_Temperate_Suburban logs "Unable to find
        // RecastNavMesh instance" where 4.4's has a FortNavMesh-Husk): the husks' agent had no navmesh, the system had no
        // main navigation data, and every hunt ended without a path (#408).
        //
        // Epic's server spawns them in UFortNavSystem::PrepareBoundsAndUnlock (6.00 0xAF37E0, 4.5 0x93E760), the virtual
        // its stripped world-ready code gives the grid's bounds to: with no navigation data yet,
        // SpawnMissingNavigationData then ProcessRegistrationCandidates; with no graph, SpawnMissingNavigationData; then
        // the octree lock, ConditionalPopulateNavOctree, the graph's OnWorldInitialized and ReleaseInitialBuildingLock.
        // Core's graph is spawned earlier (when the support grid is laid out), so neither test would pass here: Core asks
        // for whatever is missing. SpawnMissingNavigationData spawns only the agents with no data, so an older build's
        // navmeshes, a map's saved ones and the graph stay as they are. It comes before the octree, as in Epic's:
        // ConditionalPopulateNavOctree makes one only when a registered navigation data supports runtime generation (the
        // navmeshes do, the graph doesn't), and the navmeshes build their tiles from it.
        if (UNavigationSystem::CanSpawnMissingNavigationData())
        {
            const TArray<ANavigationData*>& NavDataSet = NavSys->NavDataSet;
            const int32_t NumNavData = NavDataSet.Num();
            NavSys->SpawnMissingNavigationData();
            NavSys->ProcessRegistrationCandidates();
            FString Names;
            for (ANavigationData* NavData : NavDataSet)
            {
                Names += Names.IsEmpty() ? L"" : L", ";
                Names += NavData ? reinterpret_cast<UObject*>(NavData)->GetName() : FString(L"none");
            }
            ANavigationData* MainNavData = NavSys->GetDefaultNavDataInstance();
            UE_LOG(LogNavigation, Log, TEXT("Navigation data for %d agents: %s (%d spawned); main %s"), NavSys->SupportedAgents.Num(), *Names, NavDataSet.Num() - NumNavData,
                MainNavData ? *reinterpret_cast<UObject*>(MainNavData)->GetName() : TEXT("none"));
        }

        NavSys->SetNavigationOctreeLock(false);
        NavSys->ConditionalPopulateNavOctree();

        FVector GridMin(0, 0, 0);
        int32_t GridSize[3] = {};
        const bool bHasGrid = SupportSystem && SupportSystem->GetGrid(GridMin, GridSize);
        const FVector GridMax = GridMin + FVector(GridSize[0] * BuildingCellSizeXY, GridSize[1] * BuildingCellSizeXY, GridSize[2] * BuildingCellSizeZ);

        bool bHasWorldBounds = false;
        FVector WorldMin(0, 0, 0);
        FVector WorldMax(0, 0, 0);
        int32_t NumBuildings = 0;
        int32_t NumOutsideGrid = 0;
        float FarthestOutside = 0.0f;
        ABuildingActor* FarthestBuilding = nullptr;
        FVector FarthestOrigin(0, 0, 0);
        FVector FarthestExtent(0, 0, 0);
        for (TObjectIterator<ABuildingActor> It; It; ++It)
        {
            ABuildingActor* Building = *It;
            if (Building->GetWorld() != World || Building->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
            {
                continue;
            }
            FVector Origin;
            FVector Extent;
            Building->GetActorBounds(true, Origin, Extent);
            if (Extent.X <= 0.0f && Extent.Y <= 0.0f && Extent.Z <= 0.0f)
            {
                continue;
            }
            FVector Min = Origin - Extent;
            FVector Max = Origin + Extent;
            if (bHasGrid)
            {
                const float Outside = FMath::Max(FMath::Max3(GridMin.X - Min.X, GridMin.Y - Min.Y, GridMin.Z - Min.Z), FMath::Max3(Max.X - GridMax.X, Max.Y - GridMax.Y, Max.Z - GridMax.Z));
                if (Outside > 0.0f)
                {
                    ++NumOutsideGrid;
                    if (Outside > FarthestOutside)
                    {
                        FarthestOutside = Outside;
                        FarthestBuilding = Building;
                        FarthestOrigin = Origin;
                        FarthestExtent = Extent;
                    }
                }
                Min = FVector(FMath::Max(Min.X, GridMin.X), FMath::Max(Min.Y, GridMin.Y), FMath::Max(Min.Z, GridMin.Z));
                Max = FVector(FMath::Min(Max.X, GridMax.X), FMath::Min(Max.Y, GridMax.Y), FMath::Min(Max.Z, GridMax.Z));
                if (Min.X > Max.X || Min.Y > Max.Y || Min.Z > Max.Z)
                {
                    continue;
                }
            }
            WorldMin = bHasWorldBounds ? FVector(FMath::Min(WorldMin.X, Min.X), FMath::Min(WorldMin.Y, Min.Y), FMath::Min(WorldMin.Z, Min.Z)) : Min;
            WorldMax = bHasWorldBounds ? FVector(FMath::Max(WorldMax.X, Max.X), FMath::Max(WorldMax.Y, Max.Y), FMath::Max(WorldMax.Z, Max.Z)) : Max;
            bHasWorldBounds = true;
            ++NumBuildings;
        }

        if (FarthestBuilding)
        {
            UE_LOG(LogNavigation, Warning, TEXT("%d building actors extend past the building grid (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f); farthest %s (%s) at (%.0f, %.0f, %.0f) extent (%.0f, %.0f, %.0f), clamped to the grid"),
                NumOutsideGrid, GridMin.X, GridMin.Y, GridMin.Z, GridMax.X, GridMax.Y, GridMax.Z, *FarthestBuilding->GetName(), *FarthestBuilding->GetClass()->GetName(),
                FarthestOrigin.X, FarthestOrigin.Y, FarthestOrigin.Z, FarthestExtent.X, FarthestExtent.Y, FarthestExtent.Z);
        }
        if (bHasWorldBounds)
        {
            UE_LOG(LogNavigation, Log, TEXT("Navigation bounds (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f) from %d building actors"), WorldMin.X, WorldMin.Y, WorldMin.Z, WorldMax.X, WorldMax.Y, WorldMax.Z, NumBuildings);
        }

        int32_t NumBoundsVolumes = 0;
        for (TObjectIterator<ANavMeshBoundsVolume> It; It && bHasWorldBounds; ++It)
        {
            ANavMeshBoundsVolume* NavBounds = *It;
            if (NavBounds->GetWorld() != World || NavBounds->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
            {
                continue;
            }
            FVector Origin;
            FVector Extent;
            NavBounds->GetActorBounds(false, Origin, Extent);
            if (Extent.X > UnitNavBoundsExtent || Extent.Y > UnitNavBoundsExtent || Extent.Z > UnitNavBoundsExtent)
            {
                UE_LOG(LogNavigation, Log, TEXT("Keeping %s's own navigation bounds (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f)"), *NavBounds->GetFullName(),
                    Origin.X - Extent.X, Origin.Y - Extent.Y, Origin.Z - Extent.Z, Origin.X + Extent.X, Origin.Y + Extent.Y, Origin.Z + Extent.Z);
                ++NumBoundsVolumes;
                continue;
            }
            if (USceneComponent* Root = NavBounds->GetRootComponent())
            {
                Root->Mobility = EComponentMobility::Movable;
            }
            NavBounds->SetActorScale3D(WorldMax - WorldMin);
            NavBounds->SetActorLocation((WorldMin + WorldMax) * 0.5f);
            NavSys->OnNavigationBoundsUpdated(NavBounds);
            ++NumBoundsVolumes;
        }
        if (bHasWorldBounds && NumBoundsVolumes == 0)
        {
            // The navmeshes build inside the navigation bounds only. A zone map streams /Game/Maps/NavMeshBounds for its
            // unit volume (Zone_Temperate_Suburban and Zone_Onboarding_Suburban_a prestream it on 5.30 and 6.00), which is
            // what gets the zone's size above; a zone without one shows here.
            UE_LOG(LogNavigation, Warning, TEXT("No NavMeshBoundsVolume in the world: the navmeshes have no bounds to build in"));
        }

        const double Started = NowMs();
        NavSys->ReleaseInitialBuildingLock();
        UE_LOG(LogNavigation, Log, TEXT("Navmesh RebuildAll time:%.3fms"), NowMs() - Started);
    }

    // PrepareBoundsAndUnlock has run the graph's OnWorldInitialized where the build keeps Epic's. Without it, the graph
    // is the one Core spawned at the grid's layout or, where Epic's lays the graph out, the one spawned with the missing
    // navigation data above (FindOrSpawn spawns it if not).
    if (bPreparedBounds && AFortNavigationGraph::IsOnWorldInitializedIntact())
    {
        if (AFortNavigationGraph* NavGraph = AFortNavigationGraph::GetCurrent(World))
        {
            NavGraph->LogWorldInitialized(L"UFortNavSystem::PrepareBoundsAndUnlock's OnWorldInitialized", -1.0);
        }
    }
    else if (AFortNavigationGraph* NavGraph = AFortNavigationGraph::IsOnWorldInitializedIntact() ? AFortNavigationGraph::FindOrSpawn(World) : AFortNavigationGraph::GetCurrent(World))
    {
        NavGraph->OnWorldInitialized();
    }

    // #469 diagnostics, once: whether the husks' navmesh has tiles half a minute after the build was let go, at the
    // grid's centre and at the spawn pad (UFortNavSystem::IsNavmeshInRadiusInitialized, a reflected static), and whether
    // the system is still building.
    if (World && FortNavSys)
    {
        const TWeakObjectPtr<AFortGameModeZone> WeakThis(this);
        const FVector GridCentre = bPreparedBounds ? GridBounds.GetCenter() : FVector(0, 0, 0);
        FTimerHandle NavMeshCheckHandle;
        World->GetTimerManager().SetTimer(NavMeshCheckHandle, FTimerDelegate::CreateLambda([WeakThis, GridCentre]()
        {
            AFortGameModeZone* Zone = WeakThis.Get();
            UWorld* ZoneWorld = Zone ? Zone->GetWorld() : nullptr;
            UClass* NavSysClass = UFortNavSystem::StaticClass();
            UFunction* Initialized = NavSysClass ? NavSysClass->FindFunctionByName(FName(L"IsNavmeshInRadiusInitialized", FNAME_Find)) : nullptr;
            if (!ZoneWorld)
            {
                return;
            }
            const auto IsInitialized = [&](const FVector& Location) -> const wchar_t*
            {
                if (!Initialized)
                {
                    return L"?";
                }
                Reflection::FParams Params(Initialized, true);
                bool* Result = Params.Get<bool>(L"ReturnValue");
                if (!Result || !Params.Set(L"WorldContext", reinterpret_cast<UObject*>(Zone)) || !Params.Set(L"TestLocation", Location) || !Params.Set(L"TestRadius", 2000.0f)
                    || !Params.Call(NavSysClass->GetDefaultObject()))
                {
                    return L"?";
                }
                return *Result ? L"yes" : L"no";
            };
            AActor* SpawnPad = Member_ActiveSpawnPad.IsAvailable() ? static_cast<AActor*>(Zone->ActiveSpawnPad) : nullptr;
            const FVector PadLocation = SpawnPad ? SpawnPad->GetTransform().GetLocation() : FVector(0, 0, 0);
            // Whether the pad's spot projects onto the main navmesh (the husks'), with the agent's own extent and with one
            // 10000 uu tall (#469: on 6.31 the tiles were there but no husk's spot projected). The column is the navmesh's
            // DefaultQueryExtent across (ANavigationData::GetDefaultQueryExtent), 278 where the build has none.
            UNavigationSystem* ZoneNavSys = ZoneWorld->GetNavigationSystem();
            ANavigationData* MainNavData = ZoneNavSys ? ZoneNavSys->GetDefaultNavDataInstance() : nullptr;
            FString PadProjection = L"(no pad or navmesh)";
            if (SpawnPad && MainNavData)
            {
                FVector Projected(0, 0, 0);
                const bool bProjects = UNavigationSystem::K2_ProjectPointToNavigation(Zone, PadLocation, Projected, MainNavData, FVector(0, 0, 0));
                FVector Across = MainNavData->GetDefaultQueryExtent();
                if (Across.X <= 0.0f || Across.Y <= 0.0f)
                {
                    Across = FVector(278.0f, 278.0f, 0.0f);
                }
                FVector Column(0, 0, 0);
                const bool bInColumn = UNavigationSystem::K2_ProjectPointToNavigation(Zone, PadLocation, Column, MainNavData, FVector(Across.X, Across.Y, 10000.0f));
                PadProjection = FString::Printf(L"%s, in its column %s", bProjects ? L"yes" : L"no", *(bInColumn ? FString::Printf(L"at Z %.0f (%+.0f)", Column.Z, Column.Z - PadLocation.Z) : FString(L"none")));
            }
            UE_LOG(LogNavigation, Log, TEXT("Navmesh 30 s on: tiles at the grid's centre (%.0f, %.0f, %.0f) %s, at the spawn pad %s; being built %s; the pad (%.0f, %.0f, %.0f) projects onto %s: %s"), GridCentre.X, GridCentre.Y, GridCentre.Z,
                IsInitialized(GridCentre), SpawnPad ? IsInitialized(PadLocation) : TEXT("(no pad)"), UNavigationSystem::IsNavigationBeingBuilt(Zone) ? TEXT("yes") : TEXT("no"),
                PadLocation.X, PadLocation.Y, PadLocation.Z, MainNavData ? *reinterpret_cast<UObject*>(MainNavData)->GetName() : TEXT("no navmesh"), *PadProjection);
        }), 30.0f, false);
    }

    if (AFortGameModeOutpost* Outpost = Cast<AFortGameModeOutpost>(reinterpret_cast<UObject*>(this)))
    {
        Outpost->KeepStructureLimit();
    }
    // Challenge the Horde and Build the Fort (5.0): their game mode's own FinishWorldInitialization runs next.
    AFortDeployableBaseManager::LogWorldInitialization(this);
#endif
}

TSubclassOf<AFortAIDirector> AFortGameModeZone::DetermineAIDirectorClass() const
{
    // 10.10 (CL-7955722) has one director per sub game, which the game mode's virtual (slot 0x187: AFortGameModeAthena's
    // 0x121CB90 UGameDataBR::AIDirectorBR, AFortGameModePvE's 0x1B16EB0 UGameDataSTW::AIDirectorSTW) gives.
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    UGameDataBR* GameDataBR = AssetManager.GetGameDataBR();
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    UFortGameData* GameData = GameDataBR || GameDataSTW ? nullptr : AssetManager.GetGameData();
    UClass* AIDirectorClass = nullptr;
    if (GameDataBR && IsA(AFortGameModeAthena::StaticClass()))
    {
        AIDirectorClass = GameDataBR->AIDirectorBR.LoadSynchronous();
    }
    else if (GameDataSTW)
    {
        AIDirectorClass = GameDataSTW->AIDirectorSTW.LoadSynchronous();
    }
    else if (GameData)
    {
        const TArray<TAssetSubclassOf<AFortAIDirector>>& AIDirectors = GameData->AIDirectors;
        const int32_t Index = OverrideAIDirectorIndex;
        AIDirectorClass = Index >= 0 && Index < AIDirectors.Num() ? SoftElementAt(AIDirectors, Index).LoadSynchronous() : nullptr;
    }
    return AIDirectorClass && AIDirectorClass->IsChildOf(AFortAIDirector::StaticClass()) ? AIDirectorClass : AFortAIDirector::StaticClass();
}

void AFortGameModeZone::CreateAIDirector()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    // The game data's finders and the stand-in's assets take 2 s of the first map's frame on 14.00, many times that on a
    // busy PC, and no heartbeat is sent meanwhile (see UWorld::OnBeforeBeginPlay in Server/Boot.cpp).
    const FSlowHeartBeatScope SuspendHeartBeat;

    // Every build's DefaultGameData names /Game/AIDirector/AIDirector_Fortnite, so the native class means it didn't load:
    // 1.10's paks don't ship it. The native director then takes the Blueprint's settings before it finishes spawning.
    UClass* AIDirectorClass = DetermineAIDirectorClass();
    if (AIDirectorClass == AFortAIDirector::StaticClass())
    {
        // Battle Royale's, for a playlist's AI (6.20: AFortGameModeAthena's constructor sets OverrideAIDirectorIndex 2,
        // DefaultGameData's /Game/Athena/Deimos/AIDirector/Deimos_AIDirector), is a server asset too: the CL's
        // Core-ServerAssets pak has it.
        AFortGameModeAthena* Athena = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(this));
        if (Athena && AFortGameModeAthena::HasAISettings() && static_cast<UObject*>(Athena->AISettings))
        {
            UFortAssetManager& AssetManager = UFortAssetManager::Get();
            UGameDataBR* GameDataBR = AssetManager.GetGameDataBR();
            UFortGameData* GameData = GameDataBR ? nullptr : AssetManager.GetGameData();
            const TArray<TAssetSubclassOf<AFortAIDirector>>* AIDirectors = GameData ? &static_cast<const TArray<TAssetSubclassOf<AFortAIDirector>>&>(GameData->AIDirectors) : nullptr;
            const int32_t Index = OverrideAIDirectorIndex;
            const FString Wanted = GameDataBR ? GameDataBR->AIDirectorBR.ToStringReference().ToString()
                : AIDirectors && Index >= 0 && Index < AIDirectors->Num() ? SoftElementAt(*AIDirectors, Index).ToStringReference().ToString() : FString(L"none");
            UE_LOG(LogFort, Warning, TEXT("AIDirector: Battle Royale's AI director %s (AIDirectors[%d]) didn't load, so Core's stand-in with Save the World's settings is used (the build's server assets pak has the real one)"),
                *Wanted, Index);

            // Epic's Blueprint is an AAthenaAIDirector. From 13.20 a registered pawn waits on a list that AFortAIDirector's own
            // UpdateAliveAIs (13.30 0x1B1C150) only empties once another pawn is listed, so none ever is and a hooked Loot
            // Shark stays at the lowest detail level. The Athena class's time sliced update always empties it. A build whose
            // view cones aren't found keeps the class it has: no pawn registers there (UFortAthenaAILODComponent::HookCallSites).
            // 13.00 lists a pawn as it registers and 12.x's Athena class finds the bot controllers itself (12.61 0x162E2F0), but
            // UAthenaAISense_Hearing::Update (13.00 0x1BE2880, 12.61 0x17E38A0) only takes the Athena class: without it no
            // henchman hears a shot. 11.x and older, without henchmen, keep the class they have.
            const bool bAthenaDirector = AFortAIDirector::HasPendingAlivePawns() ? AFortAIDirector::CanInitPlayerLODViewConeSettings()
                : FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaNpcPatrollingComponent") != nullptr;
            UClass* const AthenaClass = bAthenaDirector ? AAthenaAIDirector::StaticClass() : nullptr;
            if (AthenaClass)
            {
                AIDirectorClass = AthenaClass;
            }
        }
        const FTransform SpawnTransform;
        AFortAIDirector* NewAIDirector = Cast<AFortAIDirector>(UGameplayStatics::BeginDeferredActorSpawnFromClass(this, AIDirectorClass, SpawnTransform));
        if (NewAIDirector)
        {
            NewAIDirector->ApplyAIDirectorFortniteDefaults();
            // AAthenaAIDirector's constructor picks Distance (13.00 0x1A0A3F0): every AFortAIPawn (a creature, not a henchman
            // or a bot, who are AFortPlayerPawns) with no player within 10000 despawns. Epic's Blueprint leaves it so on
            // 12.61. The stand-in keeps AFortAIDirector's, so no creature goes who stayed before.
            if (AIDirectorClass != AFortAIDirector::StaticClass())
            {
                NewAIDirector->DespawnAIType = GetDefault<AFortAIDirector>()->DespawnAIType;
            }
            NewAIDirector = Cast<AFortAIDirector>(UGameplayStatics::FinishSpawningActor(NewAIDirector, SpawnTransform));
        }
        AIDirector = NewAIDirector;
        return;
    }
    // The real one: the build ships it (to 1.9.1), or a server assets pak (Core-ServerAssets) put it back.
    UE_LOG(LogFort, Log, TEXT("AIDirector: %s loaded, Core's stand-in isn't used"), *AIDirectorClass->GetPathName());
    AIDirector = World->SpawnActor<AFortAIDirector>(AIDirectorClass, FActorSpawnParameters());
#endif
}

void AFortGameModeZone::PostInitializeComponents()
{
    PostInitializeComponentsOG(this);

#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AFortGameState* FortGameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TSubclassOf<AFortVisibilityManager>& ManagerClass = VisibilityManagerClass;
    if (FortGameState && ManagerClass.Get() && !FortGameState->VisibilityManager)
    {
        FortGameState->VisibilityManager = World->SpawnActor<AFortVisibilityManager>(ManagerClass.Get(), FActorSpawnParameters());
    }
#endif
}

APlayerController* AFortGameModeZone::Login(UPlayer* NewPlayer, ENetRole InRemoteRole, const FString& Portal, const FString& Options, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)
{
#if WITH_SERVER_CODE
    // Battle Royale's late joiners: their reservation before PickTeam, and a look the tick after PostLogin.
    if (AFortGameModeAthena* Athena = Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(this)))
    {
        Athena->UpdateLatePlayersOnLogin();
    }
#endif
    APlayerController* NewPlayerController = LoginOG(this, NewPlayer, InRemoteRole, Portal, Options, UniqueId, ErrorMessage);

#if WITH_SERVER_CODE
    AFortPlayerController* FortPlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(NewPlayerController));
    AFortPlayerState* PlayerState = FortPlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(FortPlayerController->PlayerState))) : nullptr;
    if (AFortGameSessionDedicated* const DedicatedSession = FortPlayerController ? Cast<AFortGameSessionDedicated>(reinterpret_cast<UObject*>(static_cast<AGameSession*>(GameSession))) : nullptr)
    {
        DedicatedSession->ClearReservationAbandonedTimer();
    }
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortWorldManager* WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
    // The player's index in the world record's SavedPlayers. Battle Royale has one too: with no world id to query, the
    // world manager makes a fresh record (6.21 0xFD2A80, then WorldQueryComplete). The id is whose building a piece is:
    // InitializeBuildingActor gives it to the piece (OwnerPersistentID, and bPlayerPlaced), and
    // ABuildingActor::GetOwningPlayerState (6.21 0xD24B20) finds the player state with it, which is how the Playground
    // building challenges' guides (AthenaLayoutBuildRequirement's StartProgress) credit the builder (CoreV2 #443).
    if (PlayerState && WorldManager)
    {
        const FString PlayerName = PlayerState->GetPlayerName();
        PlayerState->WorldPlayerId = WorldManager->GetOrAllocatePlayerID(UniqueId.ToString(), PlayerName);
        UE_LOG(LogFort, Log, TEXT("Login: %s is world player %d"), *PlayerName, static_cast<int32_t>(PlayerState->WorldPlayerId));
    }

    // The escape menu's team (UFortPartyContext::GetLocalTeamTeamMemberInfo, UFortUITeamInfo::GetTeamMembers) lists the
    // players by party, and a player state without a PartyOwnerUniqueId is in none: the menu showed an empty slot, with no
    // name, banner, power or stats (CoreV2 #111; a 1.7.2 client listed nobody until its player state had one). PostLogin
    // (1.7.2 0x574580) asks the client for it (ClientRegisterWithParty, 0x7F9A30), which answers ServerSetPartyOwner only
    // when its persistent party has a leader ("Failed to get persistent party leader", 0x80BDE0). A player left without
    // one gets the party owner the client gave the lobby beacon, else leads its own party. Battle Royale keeps the game's.
    if (FortPlayerController && PlayerState && !Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(this)))
    {
        const FUniqueNetIdRepl& PartyOwnerUniqueId = PlayerState->PartyOwnerUniqueId;
        if (!PartyOwnerUniqueId.IsValid() && UniqueId.IsValid())
        {
            const FUniqueNetIdRepl* PartyOwner = &UniqueId;
            for (TObjectIterator<ALobbyBeaconPlayerState> It; It; ++It)
            {
                const FUniqueNetIdRepl& BeaconId = It->UniqueId;
                const FUniqueNetIdRepl& BeaconPartyOwner = It->PartyOwnerUniqueId;
                if (It->GetWorld() == World && BeaconPartyOwner.IsValid() && BeaconId.ToString().Equals(UniqueId.ToString()))
                {
                    PartyOwner = &BeaconPartyOwner;
                    break;
                }
            }
            FortPlayerController->ServerSetPartyOwner(*PartyOwner);
            const FUniqueNetIdRepl& NewPartyOwner = PlayerState->PartyOwnerUniqueId;
            UE_LOG(LogFort, Log, TEXT("Login: %s is in the party of %s"), *UniqueId.ToString(), *NewPartyOwner.ToString());
        }
    }

    if (AFortGameModeAthena* Athena = FortPlayerController && UniqueId.IsValid() ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(this)) : nullptr)
    {
        Athena->NotifyMatchEntered(FortPlayerController, UniqueId.ToString());
    }
    // AFortGameModeAthena::InitNewPlayer's mutator loop (ShouldInitNewPlayer, HandleInitNewPlayer) isn't in the client
    // build; Spy Games' perk mutator makes the joined player's perk component there (12.00+), and an event's emote mutator
    // its emote component (12.41); Joy Ride's and Rags to Riches' mutators their own (13.40), Marvel Standoff's their lives (14.10),
    // Marvel Takeover's respawn choice its component and option (14.20), Midas' Revenge's
    // its status and pickup components (14.40), Mando's Bounty its component and marks (15.30), Bodyguard its component (15.50),
    // Comeback its rarity (16.20), the squads made during a match their component (16.40).
    if (FortPlayerController && Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(this)))
    {
        AFortAthenaMutator_PerkSystemMutator::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_ExternalEmote::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_Nitrogen::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_Titanium::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_ArsenicCore::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_Daybreak::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_AdHocSquads::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_Vendetta::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_Bodyguard::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_Rebirth::HandleInitNewPlayerForAll(FortPlayerController);
        AFortAthenaMutator_RespawnAndSpectateSelect::HandleInitNewPlayerForAll(FortPlayerController);
        if (AFortAthenaMutator_BasicLimitedLives* const LimitedLives = AFortAthenaMutator_BasicLimitedLives::GetCurrent(GetWorld()))
        {
            LimitedLives->HandleInitNewPlayer(reinterpret_cast<AController*>(FortPlayerController));
        }
        // 14.60: AFortGameStateAthena::OnPostLogin (slot 0x170, 0x20AC980) runs every mutator's OnLoggedIn, and nothing in
        // the exe calls it (nor in 21.40, 0x14902AB80; AFortGameModeAthena::PostLogin, 0x148FD4A90, is intact and doesn't),
        // so where Epic's server did is a guess. The special event's is the only override among 14.60's native mutators.
        if (AFortAthenaMutator_SpecialEvent* const SpecialEvent = AFortAthenaMutator_SpecialEvent::GetCurrent(GetWorld()))
        {
            SpecialEvent->FortGameStateAthena_OnLoggedIn(FortPlayerController);
            SpecialEvent->HandleInitNewPlayer(reinterpret_cast<AController*>(FortPlayerController));
        }
    }

    AFortPlayerStateOutpost* OutpostPlayerState = Cast<AFortPlayerStateOutpost>(reinterpret_cast<UObject*>(PlayerState));
    if (OutpostPlayerState && Cast<AFortGameModeOutpost>(reinterpret_cast<UObject*>(this)) && (Natives::AFortPlayerStateOutpost_bIsOutpostOwner > 0 || Finder::ResolveOutpostOwnerLive()))
    {
        bool bHasOwner = false;
        for (TObjectIterator<AFortPlayerStateOutpost> It; It && !bHasOwner; ++It)
        {
            bHasOwner = *It != OutpostPlayerState && It->GetWorld() == World && It->IsOutpostOwner();
        }
        // Not the edit permission: the build's getter (CanEditOutpost, from 9.00 HasPermissionToEditOutpost: 1.7.2 0x847218,
        // 14.40 0x2D427E0) is true for bIsWorldDataOwner or the permission bit, and only the owner gives that bit
        // (14.40 0x2D44650). PostLogin sets the owner bit again from the reservation (14.10 0x2564B00) but leaves the
        // permission, so a friend who loaded in before the owner kept one given here for the whole session.
        if (!bHasOwner)
        {
            OutpostPlayerState->bIsOutpostOwner = true;
        }
    }
#endif
    return NewPlayerController;
}

#if WITH_SERVER_CODE
// AFortGameModeZone::KnownPlayerUniqueNetIds (21.40 TArray<FUniqueNetIdRepl>), which the builds don't reflect: its
// offset, -1 until looked for, 0 where not found. The build's intact RemoveKnownPlayer (12.61 0xFFFF80099AEC9070, from
// ProcessPlayerAbandon, which ServerReturnToMainMenu_Implementation calls) forgets an abandoning player there, so
// AddKnownPlayer fills the same array. The intact CheckForAllPlayersIn (12.61 0xFFFF80099AEB23B0) reads it only while
// the PlayerStartupController weak pointer (array + 0x10) is set, which only the stripped registration did: it returns
// true at once, so Core's controller counting (OnPlayerLoadedIn below) stays the only all-in flow.
static int32_t KnownPlayerUniqueNetIdsOffset = -1;
// Where the offset isn't found (or for an invalid id), the ids are kept here, as strings, for the game mode they were
// filled for; nothing clears them on an abandon.
static TWeakObjectPtr<AFortGameModeZone> KnownPlayersGameMode;
static TArray<FString> KnownPlayerUniqueNetIds;
// The dungeons' players who have loaded in but have no pawn yet (AddKnownPlayer).
static TArray<TWeakObjectPtr<APlayerController>> NewPlayersWithoutPawn;

// RemoveKnownPlayer's "(INVALID!)" log is followed by lea rcx, [this+X] for the array's Contains and the same lea for its
// RemoveAll (11.31, 12.00, 12.61 +0x668; 7.40 +0x708). Elements are the build's FUniqueNetIdRepl (40 bytes from 1.11,
// compared by FUniqueNetId::operator==: 12.61 Contains 0xFFFF80099ABEC510).
static int32_t FindKnownPlayerUniqueNetIdsOffset(int32_t ClassSize)
{
    for (const uintptr_t Ref : Finder::StringRefs(L"AFortGameModeZone::RemoveKnownPlayer() called (INVALID!)..."))
    {
        int32_t Offset = 0;
        int32_t Leas = 0;
        Finder::TraceFind(Ref, 24, [&](uintptr_t Instruction)
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Instruction);
            const bool bLeaRcx = (Code[0] == 0x48 || Code[0] == 0x49) && Code[1] == 0x8D && (Code[2] & 0xF8) == 0x88 && Code[2] != 0x8C;
            if (!bLeaRcx)
            {
                return false;
            }
            const int32_t Displacement = *reinterpret_cast<const int32_t*>(Code + 3);
            if (Leas++ == 0)
            {
                Offset = Displacement;
                return false;
            }
            Leas = Displacement == Offset ? 2 : 0;
            return true;
        });
        if (Leas == 2 && Offset > 0 && (Offset & 7) == 0 && Offset + static_cast<int32_t>(sizeof(FScriptArray)) <= ClassSize)
        {
            return Offset;
        }
    }
    return 0;
}

static TStructArray<FUniqueNetIdRepl>* KnownPlayerUniqueNetIdsOf(AFortGameModeZone* GameMode)
{
    if (KnownPlayerUniqueNetIdsOffset < 0)
    {
        UClass* Class = AFortGameModeZone::StaticClass();
        UScriptStruct* NetIdStruct = FUniqueNetIdRepl::StaticStruct();
        const bool bCanCopy = (Natives::UScriptStruct_CopyScriptStruct && Natives::UStruct_InitializeStructIndex >= 0) || Finder::ResolveScriptStructCopy();
        KnownPlayerUniqueNetIdsOffset = Class && NetIdStruct && bCanCopy ? FindKnownPlayerUniqueNetIdsOffset(Class->GetStructureSize()) : 0;
        if (KnownPlayerUniqueNetIdsOffset > 0)
        {
            UE_LOG(LogGameMode, Log, TEXT("Finder: AFortGameModeZone::KnownPlayerUniqueNetIds +0x%X (%i-byte ids)"), KnownPlayerUniqueNetIdsOffset, NetIdStruct->GetStructureSize());
        }
        else
        {
            UE_LOG(LogGameMode, Log, TEXT("Finder: AFortGameModeZone::KnownPlayerUniqueNetIds not found: known players kept by Core, not cleared on an abandon"));
        }
    }
    return KnownPlayerUniqueNetIdsOffset > 0 ? reinterpret_cast<TStructArray<FUniqueNetIdRepl>*>(reinterpret_cast<uintptr_t>(GameMode) + KnownPlayerUniqueNetIdsOffset) : nullptr;
}
#endif

void AFortGameModeZone::AddKnownPlayer(const FUniqueNetIdRepl& NetId, APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    if (!NewPlayer || Role != ROLE_Authority)
    {
        return;
    }
    // The dungeons' Mission_Starlight answers NewPlayerHasBegunPlay with the starting inventory, and takes the weapons from
    // the class tags of the player's pawn (GiveStartingInventoryToPlayers: GetPlayerPawn, Class.IsNinja, IsCommando,
    // IsOutlander, IsConstructor): without a pawn it gives the ammo and materials only (#1312). So Epic's caller ran with
    // the pawn there. Core's runs as the player finishes loading; the pawn comes after that, with the client's
    // ServerReadyToStartMatch, so the player is added as it is possessed. The other zones' handlers don't ask for it.
    if (!static_cast<APawn*>(NewPlayer->Pawn) && Cast<AFortGameModeStarlight>(reinterpret_cast<UObject*>(this)))
    {
        NewPlayersWithoutPawn.RemoveAll([](const TWeakObjectPtr<APlayerController>& Player) { return !Player.Get(); });
        NewPlayersWithoutPawn.AddUnique(TWeakObjectPtr<APlayerController>(NewPlayer));
        UE_LOG(LogGameMode, Log, TEXT("AFortGameModeZone::AddKnownPlayer() %s has no pawn yet: added once it has"), *NewPlayer->GetName());
        return;
    }
    // Epic's returns at once for an invalid id ("called, but with an invalid or fake player!"). Core's players have one by
    // now; one without counts as a new player by its controller, as every player did before this was restored.
    const bool bValidId = NetId.IsValid();
    const FString Id = bValidId ? NetId.ToString() : NewPlayer->GetName();
    AFortPlayerControllerZone* NewPlayerPC = Cast<AFortPlayerControllerZone>(reinterpret_cast<UObject*>(NewPlayer));
    TStructArray<FUniqueNetIdRepl>* KnownIds = bValidId ? KnownPlayerUniqueNetIdsOf(this) : nullptr;
    bool bKnown = false;
    if (KnownIds)
    {
        for (int32_t Index = 0; Index < KnownIds->Num() && !bKnown; ++Index)
        {
            const FUniqueNetIdRepl& KnownId = (*KnownIds)[Index];
            bKnown = KnownId.IsValid() && KnownId.ToString() == Id;
        }
    }
    else
    {
        if (KnownPlayersGameMode.Get() != this)
        {
            KnownPlayersGameMode = this;
            KnownPlayerUniqueNetIds.Empty();
        }
        bKnown = KnownPlayerUniqueNetIds.Contains(Id);
    }
    if (bKnown)
    {
        UE_LOG(LogGameMode, Log, TEXT("AFortGameModeZone::AddKnownPlayer() %s (%s) is already known: PlayerReconnected"), *Id, *NewPlayer->GetName());
        UFortPlayerReconnectedParams::SendPlayerReconnected(NewPlayerPC);
        return;
    }
    int32_t NumKnownPlayerUniqueNetIds = 0;
    if (KnownIds)
    {
        FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&KnownIds->AddDefaulted(), &NetId);
        NumKnownPlayerUniqueNetIds = KnownIds->Num();
    }
    else
    {
        KnownPlayerUniqueNetIds.Add(Id);
        NumKnownPlayerUniqueNetIds = KnownPlayerUniqueNetIds.Num();
    }

    // Its handlers: 11.20's Mission_PlayerHoldingArea (starts the dungeons' "Waiting for players" timer, whose end sends
    // ActivatePrimary, #935), Mission_Starlight and Frostnite's Mission_Endless (starting inventory, #516),
    // Mission_Outpost and IronCityMission_Tiki.
    UFortNewPlayerHasBegunPlayParams::SendNewPlayerHasBegunPlay(NewPlayerPC);
    // Frostnite (7.10's AFortGameModeEndless) starts its primary mission once a player has begun play (Core's).
    if (AFortGameModeEndless* EndlessGameMode = Cast<AFortGameModeEndless>(reinterpret_cast<UObject*>(this)))
    {
        EndlessGameMode->HandleNewPlayerHasBegunPlay(NewPlayerPC);
    }

    // The holding dome counts the player in (11.20's dungeons): once everyone is, its countdown drops to
    // AllInCountdownTime instead of waiting out DelayAfterFirstInTime (#935). Epic reads the controller from its
    // PlayerStartupController weak pointer, set by the stripped registration; Core finds the placed actor.
    UWorld* World = GetWorld();
    AFortPlayerStartupController* StartupController = NewPlayerPC && AFortPlayerStartupController::IsRestored() ? AFortPlayerStartupController::Find(World) : nullptr;
    if (!StartupController)
    {
        return;
    }
    // Epic skips the controller when more players are known than GetNumParticipatingPlayers (the reservations). Core's
    // count is the logged-in connections, which drops when someone leaves, so that skip would leave a later joiner out:
    // only its warning is kept.
    const int32_t NumParticipatingPlayers = StartupController->GetNumPlayersExpected();
    if (NumKnownPlayerUniqueNetIds > NumParticipatingPlayers)
    {
        UE_LOG(LogGameMode, Warning, TEXT("AFortGameModeZone::AddKnownPlayer() Added a known player (%s, %s) - but KnownPlayerUniqueNetIds now contains %i entries (and NumParticipatingPlayers = %i)!"), *Id, *NewPlayer->GetName(), NumKnownPlayerUniqueNetIds, NumParticipatingPlayers);
    }
    StartupController->SetNumPlayersReady(NumKnownPlayerUniqueNetIds);
    StartupController->OnPlayerLoadedIn(NewPlayerPC);
#endif
}

void AFortGameModeZone::OnNewPlayerPawnPossessed(APlayerController* NewPlayer)
{
#if WITH_SERVER_CODE
    APlayerState* PlayerState = NewPlayer ? static_cast<APlayerState*>(NewPlayer->PlayerState) : nullptr;
    if (PlayerState && NewPlayersWithoutPawn.RemoveSingle(TWeakObjectPtr<APlayerController>(NewPlayer)) > 0)
    {
        const FUniqueNetIdRepl& UniqueId = PlayerState->UniqueId;
        AddKnownPlayer(UniqueId, NewPlayer);
    }
#endif
}

FFortPlayerSpawnPadPlacementData* AFortGameModeZone::GetPlayerSpawnPadPlacementData()
{
    UWorld* World = GetWorld();
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortMissionGenerator* MissionGenerator = GameState ? GameState->GetMissionGenerator() : nullptr;
    if (MissionGenerator && MissionGenerator->bUseOverridePlayerSpawnPadPlacementData)
    {
        return &static_cast<FFortPlayerSpawnPadPlacementData&>(MissionGenerator->OverridePlayerSpawnPadPlacementData);
    }
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    if (UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW())
    {
        return &static_cast<FFortPlayerSpawnPadPlacementData&>(GameDataSTW->DefaultPlayerSpawnPadPlacementData);
    }
    UFortGameData* GameData = AssetManager.GetGameData();
    return GameData ? &static_cast<FFortPlayerSpawnPadPlacementData&>(GameData->DefaultPlayerSpawnPadPlacementData) : nullptr;
}

void AFortGameModeZone::PlacePlayerSpawnPad(AFortWorldManager* WorldManager)
{
#if WITH_SERVER_CODE
    FFortPlayerSpawnPadPlacementData* PlacementData = GetPlayerSpawnPadPlacementData();
    UEnvQuery* PlacementQuery = PlacementData ? static_cast<UEnvQuery*>(PlacementData->PlacementQuery) : nullptr;
    UEnvQueryInstanceBlueprintWrapper* Query = PlacementQuery ? UEnvQueryManager::RunEQSQuery(this, PlacementQuery, this, EEnvQueryRunMode::SingleResult, nullptr) : nullptr;
    if (!Query)
    {
        UE_LOG(LogFortPlacement, Error, TEXT("PlacePlayerSpawnPad: No valid placement actor could be found!  Failed to spawn player spawn pad."));
        return;
    }

    WaitForQuery(this, WorldManager, Query);
#endif
}

void AFortGameModeZone::OnPlayerSpawnPadQueryFinished(AFortWorldManager* WorldManager, UEnvQueryInstanceBlueprintWrapper* PlacementQuery)
{
#if WITH_SERVER_CODE
    const TArray<AActor*> Results = PlacementQuery ? PlacementQuery->GetResultsAsActors() : TArray<AActor*>();
    ABuildingActor* PlacementActor = Results.Num() > 0 ? Cast<ABuildingActor>(Results[0]) : nullptr;
    FFortPlayerSpawnPadPlacementData* PlacementData = GetPlayerSpawnPadPlacementData();
    if (!PlacementActor || !WorldManager || !PlacementData)
    {
        UE_LOG(LogFortPlacement, Error, TEXT("PlacePlayerSpawnPad: No valid placement actor could be found!  Failed to spawn player spawn pad."));
        return;
    }

    UE_LOG(LogFortPlacement, Log, TEXT("PlacePlayerSpawnPad: Found spot %s with initial tags"), *PlacementActor->GetName());

    if (AActor* SpawnPad = WorldManager->SpawnPlayerSpawnPad(*PlacementData, PlacementActor->GetTransform()))
    {
        FGameplayTagContainer& PlacementTags = PlacementActor->StaticGameplayTags;
        UBlueprintGameplayTagLibrary::AppendGameplayTagContainers(PlacementTags, PlacementData->TagsToAddToChosenPlacementActor);
        ActiveSpawnPad = SpawnPad;

        // Epic's instant query had the pad there before AFortGameMode::FinishWorldInitialization gave every player already
        // in a start (14.60 0x263D420: ChoosePlayerStart, which returns the pad first, then AssignStartSpawn 0x2B4EE10).
        // Core's comes frames later, and ShouldSpawnAtStartSpot (14.60 0x2651D70) keeps a player's first spawn on the start
        // assigned before it: in a dungeon any initial spawn spot, outside the holding dome (#1312). Unassigned,
        // FindPlayerStart chooses again at the spawn.
        UWorld* World = AFortPlayerController::HasAssignedStartSpawn() ? GetWorld() : nullptr;
        if (World)
        {
            for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
            {
                AFortPlayerController* PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
                if (PlayerController && !static_cast<APawn*>(PlayerController->Pawn) && PlayerController->bAssignedStartSpawn)
                {
                    PlayerController->bAssignedStartSpawn = false;
                    UE_LOG(LogFortPlacement, Log, TEXT("PlacePlayerSpawnPad: %s was given a start before the spawn pad was there, chosen again at the spawn"), *PlayerController->GetName());
                }
            }
        }
    }
#endif
}

DEFINE_FUNCTION(AFortGameModeZone::execOnPlayerSpawnPadQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, Z_Param_QueryInstance);
    P_GET_PROPERTY(UByteProperty, Z_Param_QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    // Any status but Success leaves the query without a result, which OnPlayerSpawnPadQueryFinished reports. The world
    // manager is the game state's, the one that finished the world's initialization.
    AFortGameModeZone* Zone = static_cast<AFortGameModeZone*>(Context);
    UWorld* World = Zone->GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortWorldManager* WorldManager = GameState ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
    Zone->OnPlayerSpawnPadQueryFinished(WorldManager, Z_Param_QueryInstance);
    P_NATIVE_END;
}

UClass* AFortGameModeZone::GetTeammateReviveGameplayEffectOverride()
{
    UFunction* const Function = FindFunction(FName(L"GetTeammateReviveGameplayEffectOverride", FNAME_Find));
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function, true);
    return Params.Call(this) ? Params.Take<UClass*>(L"ReturnValue") : nullptr;
}

void AFortGameModeZone::GetStartingItems(TStructArray<FItemAndCount>& OutItems, bool bInitialSpawn, AController* Controller)
{
    if (HasGetStartingItems())
    {
        CallVirtual<FScriptArray*>(this, Natives::AFortGameModeZone_GetStartingItemsIndex, static_cast<FScriptArray*>(&OutItems), bInitialSpawn, Controller);
    }
}

void AFortGameModeZone::UpdateVoiceChatChannel(AFortPlayerControllerZone* PlayerController)
{
    if (HasUpdateVoiceChatChannel())
    {
        CallVirtual<void>(this, Natives::AFortGameModeZone_UpdateVoiceChatChannelIndex, PlayerController);
    }
}

void AFortGameModeZone::SetJoinability(bool bMatchJoinable)
{
    UFunction* const Function = FindStaticFunction_SetJoinability();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    if (Params.Set(L"bMatchJoinable", bMatchJoinable))
    {
        Params.Call(this);
    }
}

void AFortGameModeZone::OnZoneEnd()
{
    if (Natives::AFortGameModeZone_OnZoneEndIndex >= 0)
    {
        CallVirtual<void>(this, Natives::AFortGameModeZone_OnZoneEndIndex);
    }
}

ptrdiff_t AFortGameModeZone::EndOfZoneRemainTimeOffset()
{
    return Member_EndOfZoneRemainTime.GetOffsetChecked();
}

ptrdiff_t AFortGameModeZone::StartingItemsOffset()
{
    return Member_StartingItems.IsAvailable() ? Member_StartingItems.GetOffsetChecked() : -1;
}

ptrdiff_t AFortGameModeZone::ActiveSpawnPadOffset()
{
    return Member_ActiveSpawnPad.GetOffsetChecked();
}

void AFortGameModeZone::Hook()
{
    Hooks::Detour(L"AFortGameModeZone::SpawnDefaultPawnFor_Implementation", reinterpret_cast<void*>(Natives::AFortGameModeZone_SpawnDefaultPawnFor), &SpawnDefaultPawnFor_ImplementationHK, nullptr);

    for (uint8_t* Call : Sites::ChoosePlayerStartGoalManagerCalls)
    {
        Hooks::RedirectCall(L"AFortGameModeZone::ChoosePlayerStart AFortAIGoalManager::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIGoalManager::GetCurrent));
    }

    for (uint8_t* Call : Sites::AIDirectorGetCurrentCalls)
    {
        Hooks::RedirectCall(L"AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
    }

    Finder::FPlayerSpawnQuerySites SpawnSites;
    if (Finder::ResolvePlayerSpawnQueriesLive(SpawnSites))
    {
        Natives::AFortGameMode_PickPlayerSpawnActor = reinterpret_cast<decltype(Natives::AFortGameMode_PickPlayerSpawnActor)>(SpawnSites.PickSpawnActor);
        Natives::AFortGameMode_GetFriendlyPlayerPawnsIndex = SpawnSites.FriendlyPawnsIndex;
        for (uint8_t* Call : SpawnSites.FriendlyCalls)
        {
            Hooks::RedirectCall(L"AFortGameModeZone::ChoosePlayerStart friendly player spawn query", Call, reinterpret_cast<void*>(&PickFriendlyPlayerSpawnActorCall));
        }
        Hooks::RedirectCall(L"AFortGameModeZone::ChoosePlayerStart initial spawn query", SpawnSites.InitialCall, reinterpret_cast<void*>(&PickInitialPlayerSpawnActorCall));
        Hooks::RedirectCall(L"AFortGameModeZone::ChoosePlayerStart backup spawn query", SpawnSites.BackupCall, reinterpret_cast<void*>(&PickBackupPlayerSpawnActorCall));
    }
}

void AFortGameModeZone::GatherPlayerSpawnActors(AController* Player, bool bInitialTags, bool bNearFriendlyPlayers, TArray<AActor*>& OutCandidates)
{
#if WITH_SERVER_CODE
    OutCandidates.Reset();
    UWorld* World = GetWorld();
    AFortGameStateZone* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState)
    {
        return;
    }
    AFortWorldManager* WorldManager = static_cast<AFortWorldManager*>(GameState->WorldManager);
    UFortZoneTheme* ZoneTheme = static_cast<UFortZoneTheme*>(GameState->ZoneTheme);

    TArray<FName> RequiredTags;
    const FGameplayTagContainer* SourceTags = ZoneTheme ? &(bInitialTags ? ZoneTheme->InitialPlayerSpawnTags : ZoneTheme->BackupPlayerSpawnTags) : nullptr;
    const FGameplayTagContainer* OverrideTags = WorldManager ? &(bInitialTags ? WorldManager->OverrideInitialPlayerSpawnTags : WorldManager->OverrideBackupPlayerSpawnTags) : nullptr;
    if (OverrideTags && OverrideTags->Num() > 0)
    {
        SourceTags = OverrideTags;
    }
    if (SourceTags)
    {
        for (const FGameplayTag& Tag : SourceTags->GameplayTags)
        {
            RequiredTags.Add(Tag.TagName);
        }
    }
    else if (bInitialTags)
    {
        RequiredTags.Add(FName(L"PlacementActor.PlayerSpawn"));
    }
    else
    {
        RequiredTags.Add(FName(L"Activities.Placement.OnGround"));
        RequiredTags.Add(FName(L"Activities.Placement.Outside"));
    }

    TArray<FVector> FriendlyLocations;
    if (bNearFriendlyPlayers && Natives::AFortGameMode_GetFriendlyPlayerPawnsIndex >= 0)
    {
        TArray<AActor*> FriendlyPawns;
        CallVirtual<void>(this, Natives::AFortGameMode_GetFriendlyPlayerPawnsIndex, Player, &FriendlyPawns);
        for (AActor* Pawn : FriendlyPawns)
        {
            if (Pawn)
            {
                FriendlyLocations.Add(Pawn->GetTransform().GetLocation());
            }
        }
    }
    const FVector FriendlyExtent = WorldManager ? static_cast<FVector>(WorldManager->FriendlyPlayerSpawnExtent) : FVector(0, 0, 0);
    if (bNearFriendlyPlayers && FriendlyLocations.Num() == 0)
    {
        return;
    }

    for (TObjectIterator<AFortPlacementActor> It; It; ++It)
    {
        AFortPlacementActor* PlacementActor = *It;
        if (PlacementActor->GetWorld() != World || PlacementActor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
        {
            continue;
        }
        const FGameplayTagContainer& StaticTags = PlacementActor->StaticGameplayTags;
        const bool bHasDefaultTags = PlacementActor->HasDefaultTags();
        if (RequiredTags.ContainsByPredicate([&](FName Tag) { return !HasPlacementTag(StaticTags, Tag) && !(bHasDefaultTags && HasPlacementTag(PlacementActor->DefaultTags, Tag)); }))
        {
            continue;
        }
        if (bNearFriendlyPlayers)
        {
            const FVector Location = PlacementActor->GetTransform().GetLocation();
            const bool bNearFriendly = FriendlyLocations.ContainsByPredicate([&](const FVector& Friendly)
            {
                return FMath::Abs(Location.X - Friendly.X) <= FriendlyExtent.X && FMath::Abs(Location.Y - Friendly.Y) <= FriendlyExtent.Y && FMath::Abs(Location.Z - Friendly.Z) <= FriendlyExtent.Z;
            });
            if (!bNearFriendly)
            {
                continue;
            }
        }
        OutCandidates.Add(PlacementActor);
    }

    UE_LOG(LogFortPlacement, Log, TEXT("ChoosePlayerStart: %d %s spawn candidates for %s"), OutCandidates.Num(), bNearFriendlyPlayers ? TEXT("friendly player") : bInitialTags ? TEXT("initial") : TEXT("backup"), Player ? *Player->GetName() : TEXT("None"));
#endif
}

AActor* AFortGameModeZone::PickFriendlyPlayerSpawnActorCall(AFortGameModeZone* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius)
{
    if (This && Candidates)
    {
        This->GatherPlayerSpawnActors(Player, false, true, *Candidates);
    }
    return Natives::AFortGameMode_PickPlayerSpawnActor(This, Player, PawnClass, Candidates, DangerExclusionRadius, ObjectiveExclusionRadius);
}

AActor* AFortGameModeZone::PickInitialPlayerSpawnActorCall(AFortGameModeZone* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius)
{
    if (This && Candidates)
    {
        This->GatherPlayerSpawnActors(Player, true, false, *Candidates);
    }
    return Natives::AFortGameMode_PickPlayerSpawnActor(This, Player, PawnClass, Candidates, DangerExclusionRadius, ObjectiveExclusionRadius);
}

AActor* AFortGameModeZone::PickBackupPlayerSpawnActorCall(AFortGameModeZone* This, AController* Player, UClass* PawnClass, TArray<AActor*>* Candidates, float DangerExclusionRadius, float ObjectiveExclusionRadius)
{
    if (!This || !Candidates)
    {
        return Natives::AFortGameMode_PickPlayerSpawnActor(This, Player, PawnClass, Candidates, DangerExclusionRadius, ObjectiveExclusionRadius);
    }
    This->GatherPlayerSpawnActors(Player, false, false, *Candidates);

    // The backup spots are every outside spot on the map and the native picks one at random, so a player whose pad
    // and friendly spot were taken (a friend still standing where they spawned) could land anywhere, on the outpost
    // outside the Storm Shield (#144). The pad and the friends are where the game wants them, so the backup spots are
    // tried nearest to those first, each through the native's own checks; with neither, the random pick stays.
    TArray<FVector> Anchors;
    AActor* SpawnPad = Member_ActiveSpawnPad.IsAvailable() ? static_cast<AActor*>(This->ActiveSpawnPad) : nullptr;
    if (SpawnPad)
    {
        Anchors.Add(SpawnPad->GetTransform().GetLocation());
    }
    if (Natives::AFortGameMode_GetFriendlyPlayerPawnsIndex >= 0)
    {
        TArray<AActor*> FriendlyPawns;
        CallVirtual<void>(This, Natives::AFortGameMode_GetFriendlyPlayerPawnsIndex, Player, &FriendlyPawns);
        for (AActor* Pawn : FriendlyPawns)
        {
            if (Pawn)
            {
                Anchors.Add(Pawn->GetTransform().GetLocation());
            }
        }
    }
    if (Anchors.Num() == 0)
    {
        return Natives::AFortGameMode_PickPlayerSpawnActor(This, Player, PawnClass, Candidates, DangerExclusionRadius, ObjectiveExclusionRadius);
    }

    TArray<TPair<float, AActor*>> ByDistance;
    for (AActor* Candidate : *Candidates)
    {
        if (!Candidate)
        {
            continue;
        }
        const FVector Location = Candidate->GetTransform().GetLocation();
        float Nearest = FLT_MAX;
        for (const FVector& Anchor : Anchors)
        {
            const float DX = Location.X - Anchor.X;
            const float DY = Location.Y - Anchor.Y;
            const float DZ = Location.Z - Anchor.Z;
            Nearest = FMath::Min(Nearest, DX * DX + DY * DY + DZ * DZ);
        }
        ByDistance.Add({ Nearest, Candidate });
    }
    Sort(ByDistance.GetData(), ByDistance.Num(), [](const TPair<float, AActor*>& A, const TPair<float, AActor*>& B) { return A.Key < B.Key; });

    TArray<AActor*> Single;
    for (const TPair<float, AActor*>& Entry : ByDistance)
    {
        const float DistanceSquared = Entry.Key;
        Single.Reset();
        Single.Add(Entry.Value);
        if (AActor* Picked = Natives::AFortGameMode_PickPlayerSpawnActor(This, Player, PawnClass, &Single, DangerExclusionRadius, ObjectiveExclusionRadius))
        {
            UE_LOG(LogFortPlacement, Log, TEXT("ChoosePlayerStart: backup spawn %s for %s, %.0f from the spawn pad or a friendly player"), *Picked->GetName(), Player ? *Player->GetName() : TEXT("None"), FMath::Sqrt(DistanceSquared));
            return Picked;
        }
    }
    return nullptr;
}

namespace
{
    using FFinishWorldInitialization = void (*)(AFortGameModeZone* This, AFortWorldManager* WorldManager);
}

static TMap<void**, FFinishWorldInitialization> SubclassFinishWorldInitialization;
// The subclasses' own Login bodies whose Super::Login call reaches LoginHK (LoginReachesCore).
static TArray<uintptr_t> RedirectedSubclassLogins;

void AFortGameModeZone::HookVTables()
{
#if WITH_SERVER_CODE
    // 16.10's exe ends itself 5 s after a server's code has run, in every mode: AFortPlayerPawn's slot 0x253 (0x1ACE64C, the Save
    // the World pawns' too) with authority and a controller, AFortPlayerPawnAthena's 0xD7 (0x4437548) at its first NPC, and this
    // class's 0x67 (0x4769AB0) without a net mode. Intact code: nothing was stripped there, the timers just must not be set.
    static constexpr uint8_t Return[] = { 0xC3 };
    for (const uintptr_t Timer : Finder::ServerCodeExitTimers())
    {
        Hooks::WriteBytes(L"AFortPlayerPawn and AFortGameModeZone: the timer that ends a server", reinterpret_cast<void*>(Timer), Return);
    }
#endif

    // The spawn pad's placement query's OnQueryFinishedEvent calls this native (FEQSQueryDoneSignature's parameters)
    // on the game mode, through the game mode's class's FuncMap.
    const UFunction* QueryFinishedSignature = Finder::ResolveClassFunctionMap() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    OnPlayerSpawnPadQueryFinishedFunction = QueryFinishedSignature && StaticClass()
        ? StaticClass()->AddNativeFunction(L"OnPlayerSpawnPadQueryFinished", &execOnPlayerSpawnPadQueryFinished, QueryFinishedSignature) : nullptr;

    // What a spawn on the spawn pad's player spots binds the player's home with, as AFortGameMode's spawn does
    // (TrySpawnDefaultPawn). Without it the pad's spawns stay AFortGameMode's.
    if (!Configuration::Get().IsBattleRoyale() && AFortPlayerState::HasHomeActor() && Natives::AFortGameMode_SpawnDefaultPawnFor)
    {
        Finder::ResolveSetHomeActorLive(AFortPlayerState::HomeActorOffset());
    }

    if (!Finder::ResolveGameModeZoneLive())
    {
        return;
    }

    const int32_t FinishIndex = Natives::AFortGameMode_FinishWorldInitializationIndex;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[FinishIndex] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortGameModeZone::FinishWorldInitialization", VTable, FinishIndex, reinterpret_cast<void*>(&FinishWorldInitializationHK));
        }
        else if (VTable && VTable[FinishIndex] != reinterpret_cast<void*>(&FinishWorldInitializationHK) && VTable[FinishIndex] != reinterpret_cast<void*>(&SubclassFinishWorldInitializationHK))
        {
            void* Original = nullptr;
            if (Hooks::SwapVTable(L"AFortGameModeZone subclass FinishWorldInitialization", VTable, FinishIndex, reinterpret_cast<void*>(&SubclassFinishWorldInitializationHK), &Original))
            {
                SubclassFinishWorldInitialization.FindOrAdd(VTable) = reinterpret_cast<FFinishWorldInitialization>(Original);
                if (Class->GetName().Contains(TEXT("DeployableBase"), ESearchCase::CaseSensitive))
                {
                    AFortDeployableBaseManager::ResolveWorldInitialization(Original);
                }
            }
        }
    }

    if (Finder::ResolveLoginLive())
    {
        const int32_t LoginIndex = Natives::AGameModeBase_LoginIndex;
        UObject* ZoneDefault = StaticClass()->GetDefaultObject(false);
        void* const ZoneLogin = ZoneDefault ? (*reinterpret_cast<void***>(ZoneDefault))[LoginIndex] : nullptr;
        LoginOG = reinterpret_cast<decltype(LoginOG)>(ZoneLogin);
        // A subclass's own Login reaches this one through Super::Login, a direct call: 6.21's AFortGameModeAthena::Login
        // (slot 0xE2, 0xC826D0) adds the split-screen options and calls AFortGameModeZone::Login (0xEED620) at 0xC82A19,
        // so the vtable swap alone left Battle Royale's players without the WorldPlayerId the stripped half gives them
        // (CoreV2 #443, below). 1.7.2's (0x3F2450) calls it at 0x3F27B4, 4.1's at
        // 0xA2DF25. A subclass Login that doesn't call it is left alone.
        TArray<uintptr_t> SubclassLogins;
        for (TObjectIterator<UClass> It; ZoneLogin && It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[LoginIndex] == ZoneLogin)
            {
                Hooks::SwapVTable(L"AFortGameModeZone::Login", VTable, LoginIndex, reinterpret_cast<void*>(&LoginHK));
            }
            else if (VTable && VTable[LoginIndex] != reinterpret_cast<void*>(&LoginHK)
                && !SubclassLogins.Contains(reinterpret_cast<uintptr_t>(VTable[LoginIndex])))
            {
                SubclassLogins.Add(reinterpret_cast<uintptr_t>(VTable[LoginIndex]));
            }
        }
        for (const uintptr_t SubclassLogin : SubclassLogins)
        {
            const uintptr_t SubclassLoginEnd = Finder::FunctionEnd(SubclassLogin);
            if (SubclassLoginEnd <= SubclassLogin || SubclassLoginEnd - SubclassLogin > 0x2000)
            {
                continue;
            }
            for (const auto& [Call, Target] : Finder::DecodedDirectCalls(SubclassLogin))
            {
                if (Target == reinterpret_cast<uintptr_t>(ZoneLogin)
                    && Hooks::RedirectCall(L"AFortGameModeZone subclass Login -> Super::Login", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&LoginHK)))
                {
                    RedirectedSubclassLogins.AddUnique(SubclassLogin);
                }
            }
        }
    }

    if (!HookCreateAIDirector())
    {
        return;
    }

    const int32_t DirectorIndex = Natives::AFortGameModeZone_CreateAIDirectorIndex;
    UObject* ZoneDefault = StaticClass()->GetDefaultObject(false);
    void** ZoneVTable = ZoneDefault ? *reinterpret_cast<void***>(ZoneDefault) : nullptr;
    int32_t PostInitializeIndex = -1;
    for (int32_t Index = 0; ZoneVTable && Index < 0x400 && PostInitializeIndex < 0; ++Index)
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(ZoneVTable[Index]);
        if (Function < Finder::TextBegin() || Function >= Finder::TextEnd())
        {
            break;
        }
        const uintptr_t FunctionEnd = Finder::FunctionEnd(Function);
        for (uintptr_t Site = Function; FunctionEnd > Function && FunctionEnd - Function < 0x100 && Site + 6 <= FunctionEnd; ++Site)
        {
            const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Site);
            if (Bytes[0] == 0xFF && Bytes[1] == 0x90 && *reinterpret_cast<const int32_t*>(Bytes + 2) == DirectorIndex * static_cast<int32_t>(sizeof(void*)))
            {
                PostInitializeIndex = Index;
                break;
            }
        }
    }

    if (PostInitializeIndex < 0 && Finder::HasColdPieces() && ZoneVTable)
    {
        // 16.00 (CL-15685441, 0x468B838, slot 0x92) has the director's half out of line (call 0x4683F08) and keeps the goal
        // manager's call: call qword ptr [rax+0CA0h], slot 0x194.
        const int32_t Displacement = Natives::AFortGameModeZone_CreateAIGoalManagerIndex * static_cast<int32_t>(sizeof(void*));
        for (int32_t Index = 0; Displacement > 0 && Index < 0x400 && PostInitializeIndex < 0; ++Index)
        {
            const uintptr_t Function = reinterpret_cast<uintptr_t>(ZoneVTable[Index]);
            if (Function < Finder::TextBegin() || Function >= Finder::TextEnd())
            {
                break;
            }
            const uintptr_t FunctionEnd = Finder::FunctionEnd(Function);
            if (FunctionEnd <= Function || FunctionEnd - Function >= 0x100)
            {
                continue;
            }
            for (uintptr_t Site = Function; Site + 6 <= FunctionEnd; ++Site)
            {
                const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Site);
                if (Bytes[0] == 0xFF && Bytes[1] == 0x90 && *reinterpret_cast<const int32_t*>(Bytes + 2) == Displacement)
                {
                    PostInitializeIndex = Index;
                    break;
                }
            }
        }
    }

    void* const ZonePostInitialize = PostInitializeIndex >= 0 ? ZoneVTable[PostInitializeIndex] : nullptr;
    if (!ZonePostInitialize)
    {
        UE_LOG(LogGameMode, Error, TEXT("Finder: AFortGameModeZone::PostInitializeComponents slot not found"));
        return;
    }
    PostInitializeComponentsOG = reinterpret_cast<decltype(PostInitializeComponentsOG)>(ZonePostInitialize);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[PostInitializeIndex] == ZonePostInitialize)
        {
            Hooks::SwapVTable(L"AFortGameModeZone::PostInitializeComponents", VTable, PostInitializeIndex, reinterpret_cast<void*>(&PostInitializeComponentsHK));
        }
    }
}

bool AFortGameModeZone::HookCreateAIDirector()
{
    static bool bTried = false;
    static bool bHooked = false;
    if (bTried)
    {
        return bHooked;
    }
    bTried = true;
    if (!Finder::ResolveAIDirectorLive())
    {
        return false;
    }
    bHooked = true;

    const int32_t DirectorIndex = Natives::AFortGameModeZone_CreateAIDirectorIndex;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[DirectorIndex] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortGameModeZone::CreateAIDirector", VTable, DirectorIndex, reinterpret_cast<void*>(&CreateAIDirectorHK));
        }
    }
    // From 6.20 (the Fortnitemares Cube Monsters' playlists): Battle Royale's own CreateAIDirector, once the match's AI
    // settings allow one, calls this function as its Super:: (a direct call, which the swap above doesn't reach).
    if (uint8_t* AthenaSuperCall = Finder::AthenaCreateAIDirectorSuperCall(AFortGameModeAthena::AISettingsOffset()))
    {
        Hooks::RedirectCall(L"AFortGameModeAthena::CreateAIDirector -> AFortGameModeZone::CreateAIDirector", AthenaSuperCall, reinterpret_cast<void*>(&CreateAIDirectorHK));
    }
    else if (Natives::UAthenaAISettings_bAllowAIDirectorOffset >= 0)
    {
        UObject* const AthenaDefault = AFortGameModeAthena::StaticClass()->GetDefaultObject(false);
        void* const AthenaCreate = AthenaDefault ? (*reinterpret_cast<void***>(AthenaDefault))[DirectorIndex] : nullptr;
        for (TObjectIterator<UClass> It; AthenaCreate && It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(AFortGameModeAthena::StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[DirectorIndex] == AthenaCreate)
            {
                AthenaCreateAIDirectorOG = reinterpret_cast<decltype(AthenaCreateAIDirectorOG)>(AthenaCreate);
                Hooks::SwapVTable(L"AFortGameModeAthena::CreateAIDirector", VTable, DirectorIndex, reinterpret_cast<void*>(&AthenaCreateAIDirectorHK));
            }
        }
    }
    return true;
}

void AFortGameModeZone::CreateAIDirectorHK(AFortGameModeZone* This)
{
    This->CreateAIDirector();
}

void AFortGameModeZone::AthenaCreateAIDirectorHK(AFortGameModeZone* This)
{
    AFortGameModeAthena* const Athena = static_cast<AFortGameModeAthena*>(This);
    const uint8_t* const Settings = AFortGameModeAthena::HasAISettings() ? reinterpret_cast<const uint8_t*>(static_cast<UObject*>(Athena->AISettings)) : nullptr;
    if (Settings && (Settings[Natives::UAthenaAISettings_bAllowAIDirectorOffset] & 1))
    {
        This->CreateAIDirector();
    }
    // The rest the build keeps: the director's MaxActiveAlive from the game mode's MaxActiveAIActors.
    AthenaCreateAIDirectorOG(This);
}

void AFortGameModeZone::PostInitializeComponentsHK(AFortGameModeZone* This)
{
    This->PostInitializeComponents();
}

APlayerController* AFortGameModeZone::LoginHK(AFortGameModeZone* This, UPlayer* NewPlayer, ENetRole InRemoteRole, const FString& Portal, const FString& Options, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)
{
    return This->Login(NewPlayer, InRemoteRole, Portal, Options, UniqueId, ErrorMessage);
}

bool AFortGameModeZone::LoginReachesCore(const AFortGameModeZone* GameMode)
{
    const int32_t LoginIndex = Natives::AGameModeBase_LoginIndex;
    if (!GameMode || !LoginOG || LoginIndex < 0)
    {
        return false;
    }
    void* const Login = (*reinterpret_cast<void* const* const*>(GameMode))[LoginIndex];
    return Login == reinterpret_cast<void*>(&LoginHK) || RedirectedSubclassLogins.Contains(reinterpret_cast<uintptr_t>(Login));
}

APawn* AFortGameModeZone::SpawnDefaultPawnFor_ImplementationHK(AFortGameModeZone* This, AController* NewPlayer, AActor* StartSpot)
{
    return This->SpawnDefaultPawnFor_Implementation(NewPlayer, StartSpot);
}

void AFortGameModeZone::FinishWorldInitializationHK(AFortGameModeZone* This, AFortWorldManager* WorldManager)
{
    This->FinishWorldInitialization(WorldManager);
}

// A subclass's own FinishWorldInitialization calls AFortGameModeZone's (stripped) first, as Super::: Core's restored part
// runs, then the subclass's own once (the outpost's goes first, below). A redirect of that Super:: call would be Epic's
// exact place, but it is a call to the shared nullsub (10.40 to 12.61) or a stub (21.40), and only the 7.40 to 12.61
// Athena pre-Super block (no gameplay effect) would move.
void AFortGameModeZone::SubclassFinishWorldInitializationHK(AFortGameModeZone* This, AFortWorldManager* WorldManager)
{
    const FFinishWorldInitialization Original = SubclassFinishWorldInitialization.FindRef(*reinterpret_cast<void***>(This));
    const bool bHasOriginal = Original != nullptr;
    // The outpost loads the core's placed buildings before the missions activate (Mission_Outpost.InitMission reads them back)
    const bool bOriginalFirst = Cast<AFortGameModeOutpost>(reinterpret_cast<UObject*>(This)) != nullptr;
    if (bHasOriginal && bOriginalFirst)
    {
        Original(This, WorldManager);
    }
    This->FinishWorldInitialization(WorldManager);
    // AFortGameModeDeployableBase's (5.0) hands over to the deployable base manager, whose plot spawn 5.0 strips: Core runs
    // the manager's part with the plots restored (CoreV2 #353).
    if (bHasOriginal && !bOriginalFirst && !AFortDeployableBaseManager::FinishWorldInitialization(This, reinterpret_cast<void*>(Original)))
    {
        Original(This, WorldManager);
    }
}
