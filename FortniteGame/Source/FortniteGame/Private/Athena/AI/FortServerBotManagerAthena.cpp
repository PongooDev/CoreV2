#include "pch.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "AI/Navigation/NavigationData.h"
#include "AI/Navigation/NavigationSystem.h"
#include "AIController.h"
#include "Athena/AI/CoreAthenaBotController.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortAthenaAIBotNameData.h"
#include "Athena/AI/AthenaAISystem.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/Systems/AthenaAIServiceLoot.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutator_BasicLimitedLives.h"
#include "Athena/Mutators/FortAthenaMutator_Bots.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingFoundation.h"
#include "FortTeamInfo.h"
#include "Items/FortPickup.h"
#include "Engine/World.h"
#include "UObject/UObjectIterator.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/CollisionProfile.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Actor.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"
#if WITH_SERVER_CODE
#include "Athena/Mutators/FortAthenaMutator_Cobalt.h"
#include "FortAthenaMutator_Hydrogen.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAthenaBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaBots)

static void CacheBusDropFoundations(UFortServerBotManagerAthena* Manager);
static void MakePOIListsFromManagerData(UFortServerBotManagerAthena* Manager);
static void MakeClassDefaultsFromManagerData(UFortServerBotManagerAthena* Manager);
static void CacheBusDropPOIs(UFortServerBotManagerAthena* Manager);
static void CacheOnGroundPOIs(UFortServerBotManagerAthena* Manager);
static void PopulateLootOctree(UFortServerBotManagerAthena* Manager);
static void BindLootActorSpawned(UFortServerBotManagerAthena* Manager, UWorld* World);
static void BindGamePhaseStepChanged(UFortServerBotManagerAthena* Manager);
static void UpdateLastNewPickupLootTime(UFortServerBotManagerAthena* Manager);
static void StartSupplyDropStatusUpdates(UFortServerBotManagerAthena* Manager);
static void AddCachedSupplyDrop(UFortServerBotManagerAthena* Manager, AActor* SupplyDrop);
static void RemoveCachedSupplyDrop(UFortServerBotManagerAthena* Manager, AActor* SupplyDrop);

void UFortServerBotManagerAthena::SetBotMutator(AFortAthenaMutator_Bots* InBotMutator)
{
#if WITH_SERVER_CODE
    CachedBotMutator = InBotMutator;
    if (InBotMutator && FCoreAthenaBotManager::HasNativePlayerBots())
    {
        MakeClassDefaultsFromManagerData(this);
    }
    if (InBotMutator && HasBusDropCaches() && FCoreAthenaBotManager::HasNativePlayerBots())
    {
        CacheBusDropFoundations(this);
        MakePOIListsFromManagerData(this);
        CacheBusDropPOIs(this);
        CacheOnGroundPOIs(this);
        // The build's own SetBotMutator (12.10 0x192B6D0, intact) refuses once CachedBotMutator is set, so its bus drop
        // setup runs here, on the cache it reads: the lists' POI weights and sums, which the drop pick's weighted branch
        // reads (12.10 0x1919B80: once no entry is left under CurrentHigherTeamOccupancyAmongAllPOI), and
        // RemainingSquadsToUseAllPOIs, how many squads may also drop at the secondary list. Core's CacheBusDropPOIs left
        // the weights 0, so that branch took no entry.
        if (Finder::ResolveBusDropPOILocationsLive() && GetMember_CachedValidPOIVolumeLocations().Num() > 0)
        {
            Natives::UFortServerBotManagerAthena_CacheBusDropPOILocations(this);
            int32_t Sampling = 0;
            for (const FCachedPOIVolumeLocations& Entry : GetMember_CachedValidPOIVolumeLocations())
            {
                Sampling += Entry.bEQSQueryPending ? 1 : 0;
            }
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s ran the build's bus drop POI setup over %d cached POI volumes (%d volumes wait for the build's FindLocationsAroundPOIQuery)"),
                *GetName(), GetMember_CachedValidPOIVolumeLocations().Num(), Sampling);
        }
    }
    if (InBotMutator)
    {
        StartBotMutatorServices();
    }
#endif
}

void UFortServerBotManagerAthena::InitRemainingSquadsToUseAllPOIs()
{
#if WITH_SERVER_CODE
    if (!HasBusDropPOIs() || !Finder::ResolveRemainingSquadsToUseAllPOIsLive())
    {
        return;
    }
    const int32_t& Remaining = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(this) + Natives::UFortServerBotManagerAthena_RemainingSquadsToUseAllPOIsOffset);
    const int32_t Before = Remaining;
    Natives::UFortServerBotManagerAthena_InitRemainingSquadsToUseAllPOIs(this);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d squads may drop at all %d bus POIs (%d before they boarded), the rest at the %d primary ones"), Remaining,
        GetMember_BattleBusTagQueryPOIList().Num() + GetMember_SecondaryBattleBusTagQueryPOIList().Num(), Before, GetMember_BattleBusTagQueryPOIList().Num());
#endif
}

void UFortServerBotManagerAthena::ResetPointsOnNavMesh()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    if (World && Natives::UFortServerBotManagerAthena_CachePointsOnNavMeshTimerOffset > 0)
    {
        World->GetTimerManager().ClearTimer(*reinterpret_cast<FTimerHandle*>(reinterpret_cast<uint8_t*>(this) + Natives::UFortServerBotManagerAthena_CachePointsOnNavMeshTimerOffset));
    }
    if (HasBusDropCaches())
    {
        GetMember_CachedValidPOIVolumeLocations().Reset();
        GetMember_CachedBuildingFoundations().Reset();
    }
#endif
}

void UFortServerBotManagerAthena::StartBotMutatorServices()
{
#if WITH_SERVER_CODE
    if (FCoreAthenaBotManager::HasNativePlayerBots())
    {
        // Where the build's own SetBotMutator ran instead of Core's (StartBotMutatorServicesNextTick); else a no-op.
        MakeClassDefaultsFromManagerData(this);
        BuildSupportedItemList();
        if (UAthenaAIServiceLoot::IsAvailable())
        {
            // 13.40+: the service has the loot octree, the game phase step's time and the supply drops.
            AFortGameModeAthena* const GameMode = CachedGameMode;
            UAthenaAIServiceLoot::StartTrackingSpawnedLoot(GameMode ? GameMode->GetWorld() : nullptr);
        }
        else
        {
            PopulateLootOctree(this);
            BindGamePhaseStepChanged(this);
            StartSupplyDropStatusUpdates(this);
        }
        PickNextBotTeam();
    }
#endif
}

void UFortServerBotManagerAthena::StartBotMutatorServicesNextTick()
{
#if WITH_SERVER_CODE
    // AFortAthenaMutator_Bots::BeginPlay (11.30 0x163A270) calls the build's SetBotMutator right after the manager comes
    // back from CreateServerBotManager; PickNextBotTeam needs its CachedBotMutator, and a set one makes it refuse ("Bot
    // Mutator already present!"), so they wait a tick.
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UFortServerBotManagerAthena::StartBotMutatorServices));
#endif
}

bool UFortServerBotManagerAthena::CanActivateBotsBrain() const
{
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    return Offset > 0 && *(reinterpret_cast<const uint8_t*>(this) + Offset) != 0;
}

template <typename T>
static const T* MemberOf(const UObject* Object, const wchar_t* Name)
{
    UProperty* const Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property ? Property->ContainerPtrToValuePtr<T>(const_cast<UObject*>(Object)) : nullptr;
}

// On the system's main navigation data, what Epic's bots move on (UAthenaNavSystem::ProjectPointToNavigation asks Core's own bots').
static bool ProjectToBotNavMesh(UWorld* World, const FVector& Point, FVector& OutLocation)
{
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    ANavigationData* const NavData = NavSys ? NavSys->GetDefaultNavDataInstance() : nullptr;
    return NavData && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(World), Point, OutLocation, NavData, FVector(50.0f, 50.0f, 250.0f));
}

// Epic's henchmen and bosses: what decides whether one walks its path. A live log can't be asked afterwards, so each says it
// once, as its brain starts.
static FString DescribeNpc(AController* Controller, UActorComponent* Patrolling)
{
    APawn* const Pawn = Controller->Pawn;
    UWorld* const World = Pawn->GetWorld();
    const FVector Location = Pawn->GetTransform().GetLocation();
    UObject* const* const Movement = MemberOf<UObject*>(reinterpret_cast<UObject*>(Pawn), L"CharacterMovement");
    const uint8_t* const Mode = Movement ? MemberOf<uint8_t>(*Movement, L"MovementMode") : nullptr;
    FVector OnMesh;
    const bool bOnMesh = ProjectToBotNavMesh(World, Location, OnMesh);
    UObject* const* const Path = MemberOf<UObject*>(reinterpret_cast<UObject*>(Patrolling), L"PatrolPath");
    const TArray<AActor*>* const Points = Path ? MemberOf<TArray<AActor*>>(*Path, L"PatrolPoints") : nullptr;
    int32_t PointsOnMesh = 0;
    for (int32_t Index = 0; Points && Index < Points->Num(); ++Index)
    {
        FVector Projected;
        PointsOnMesh += (*Points)[Index] && ProjectToBotNavMesh(World, (*Points)[Index]->GetTransform().GetLocation(), Projected) ? 1 : 0;
    }
    return FString::Printf(L"%s at (%.0f, %.0f, %.0f), movement mode %d, %s, patrol path %s (%d of %d points on the navmesh)", *reinterpret_cast<UObject*>(Pawn)->GetName(), Location.X, Location.Y, Location.Z,
        Mode ? static_cast<int32_t>(*Mode) : -1, bOnMesh ? *FString::Printf(L"on the navmesh (%.0f below)", Location.Z - OnMesh.Z) : L"off the navmesh",
        Path && *Path ? *(*Path)->GetName() : L"none", PointsOnMesh, Points ? Points->Num() : 0);
}

static UObject* BrainOf(AFortAthenaAIBotController* BotController)
{
    static UProperty* const BrainProperty = AAIController::StaticClass() ? AAIController::StaticClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find)) : nullptr;
    return BrainProperty ? *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(BotController) + BrainProperty->GetOffset_ForInternal()) : nullptr;
}

// 13.00+: a failed patrol move ends the patrol for good. UFortAthenaNpcEvaluator_Patrolling's OnPathNotFound,
// OnMovementPartialSuccess, OnGoalOffNavMesh, OnAgentOffNavMesh, OnAgentBlocked and OnIsolatedIsland (13.00 slots 0x56,
// 0x5A-0x5E) all end in 0x1CC15F0, which clears the patrolling component's enabled byte (+0xED) when the evaluator's
// bCanDisablePatrolling is set, and only the component's constructor sets that byte. 12.61 does the same on the navmesh its
// levels ship. On navigation data generated in the match (SpawnMissingPlayerBotNavigationData) the first moves can come before
// the tiles, or aim past them, so the evaluators may not disable the patrol there: the next evaluation tries again. Epic's
// server had the whole navmesh; 21.40 turns the patrol back on by a timer (SetPatrollingEnable's TimerToReenablePatrolling).
// The evaluator is made at the tree's first use of it, so it is asked for here, before that. Whether it was changed.
// Not before the brain is there: GetOrCreateAIEvaluator (14.20 0x1F18C00) initializes a new evaluator with the controller's
// behavior tree component and leaves it bare without one. It then never patrols, and the tree's first way out of the patrol reads
// its null CachedBotController (0x1F374C0). StartBotBrain asks again.
bool UFortServerBotManagerAthena::KeepNpcPatrolling(AFortAthenaAIBotController* Controller)
{
#if WITH_SERVER_CODE
    static UClass* const EvaluatorClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaNpcEvaluator_Patrolling");
    static UBoolProperty* const CanDisablePatrolling = EvaluatorClass ? Cast<UBoolProperty>(EvaluatorClass->FindPropertyByName(FName(L"bCanDisablePatrolling", FNAME_Find))) : nullptr;
    UObject* const Evaluator = CanDisablePatrolling && BrainOf(Controller) && UAthenaNavSystem::HasGeneratedPlayerBotNavigationData(Controller->GetWorld()) ? Controller->GetOrCreateAIEvaluator(EvaluatorClass) : nullptr;
    if (!Evaluator)
    {
        return false;
    }
    CanDisablePatrolling->SetPropertyValue_InContainer(Evaluator, false);
    return true;
#else
    return false;
#endif
}

// 21.40's UAthenaAIServicePlayerBots::CheckBotReadyTimerHandle; no build Core runs on has the member.
static FTimerHandle CheckBotReadyTimerHandle;

// A henchman or boss whose brain waits for the navmesh around it.
struct FWaitingNpc
{
    TWeakObjectPtr<AFortAthenaAIBotController> Controller;
    // How many of its patrol path's points got tiles of their own.
    int32_t FarPoints = 0;
};
static TArray<FWaitingNpc> WaitingNpcs;

// Phoebe_Evaluator_Healing allows no heal under a Gameplay.Status.Sand tag (UFortAthenaAIBotEvaluator_Heal's
// RequiredTagQuery, read in its evaluation, 15.10 CL-15014719 0x1FD7EA0). That is meant for sinking and burrowing, but the
// parent also takes Gameplay.Status.Sand.EnableApplication, which 15.10's desert gives every pawn in it, on sand or not: no
// bot healed in the middle third of the map (51 of 99 bots were there, half of all the time a bot had a heal it wanted).
// The query asks for Gameplay.Status.Sand.Surface instead: every bot on sand has it, sinking and burrowed ones too. 🟡 Not
// Epic's: a correction of the asset on its class default object, before the first bot's tree makes its evaluators.
static void LetBotsHealInTheDesert()
{
    static TWeakObjectPtr<UClass> Done;
    const FGameplayTag Sand{ FName(L"Gameplay.Status.Sand", FNAME_Find) };
    const FGameplayTag Surface{ FName(L"Gameplay.Status.Sand.Surface", FNAME_Find) };
    if (Done.IsValid() || Sand.TagName.IsNone() || Surface.TagName.IsNone() || FName(L"Gameplay.Status.Sand.EnableApplication", FNAME_Find).IsNone())
    {
        return;
    }
    UClass* const HealClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotEvaluator_Heal");
    UProperty* const QueryProperty = HealClass ? HealClass->FindPropertyByName(FName(L"RequiredTagQuery", FNAME_Find)) : nullptr;
    if (!QueryProperty || QueryProperty->GetSize() != sizeof(FGameplayTagQuery))
    {
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* const Class = *It;
        UObject* const Default = Class != HealClass && Class->IsChildOf(HealClass) ? Class->GetDefaultObject(false) : nullptr;
        if (!Default)
        {
            continue;
        }
        for (FGameplayTag& Tag : QueryProperty->ContainerPtrToValuePtr<FGameplayTagQuery>(Default)->TagDictionary)
        {
            if (Tag == Sand)
            {
                Tag = Surface;
                UE_LOG(LogAthenaBots, Log, TEXT("Phoebe: %s lets bots heal in the desert, off its sand"), *Class->GetName());
            }
        }
        Done = Class;
    }
}

static bool StartBotBrain(AFortAthenaAIBotController* BotController, UActorComponent* Patrolling, int32_t FarPoints)
{
    if (!Patrolling)
    {
        LetBotsHealInTheDesert();
    }
    AController* const Controller = reinterpret_cast<AController*>(BotController);
    BotController->RunBehaviorTree(nullptr);
    UObject* const Brain = BrainOf(BotController);
    UFunction* const IsRunning = Brain ? Brain->FindFunction(FName(L"IsRunning")) : nullptr;
    Reflection::FParams Params(IsRunning, true);
    const bool bRunning = IsRunning && Params.Call(Brain) && Params.Take<bool>(L"ReturnValue");
    if (Patrolling)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's brain starts: %s, %d of them with tiles of their own%s"), *reinterpret_cast<UObject*>(BotController)->GetName(), *DescribeNpc(Controller, Patrolling), FarPoints,
            UFortServerBotManagerAthena::KeepNpcPatrolling(BotController) ? L", patrols on after a failed move" : L"");
    }
    return bRunning;
}

// Whether a henchman's brain may start. Off the navmesh every move fails, and the build's stuck behaviour (BT_MANG2's
// BT_Phoebe_PatrolAround -> BT_Phoebe_UnstuckNew; 13.00 0x1C8C260) takes the building under the bot as its undermine target: it
// digs through its own floor. One that stands where no navmesh is coming doesn't wait. The player bots do nothing that needs
// the navmesh in the warmup.
static bool IsNpcReady(AController* Controller)
{
    UWorld* const World = Controller->Pawn->GetWorld();
    const FVector Location = Controller->Pawn->GetTransform().GetLocation();
    FVector OnMesh;
    return !UAthenaNavSystem::HasGeneratedPlayerBotNavigationData(World) || ProjectToBotNavMesh(World, Location, OnMesh) || !UAthenaNavSystem::IsBuildingPlayerBotTilesAt(World, Location);
}

void UFortServerBotManagerAthena::StartWaitingBotBrains()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (!GameState)
    {
        return;
    }
    const bool bWarmup = GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
    for (int32_t Index = WaitingNpcs.Num() - 1; Index >= 0; --Index)
    {
        AFortAthenaAIBotController* const BotController = WaitingNpcs[Index].Controller.Get();
        AController* const Controller = reinterpret_cast<AController*>(BotController);
        const bool bGone = !BotController || !Controller->Pawn;
        if (!bGone && bWarmup && !IsNpcReady(Controller))
        {
            continue;
        }
        if (!bGone)
        {
            StartBotBrain(BotController, BotController->GetNpcPatrollingComponent(), WaitingNpcs[Index].FarPoints);
        }
        WaitingNpcs.RemoveAt(Index);
    }
    if (WaitingNpcs.Num() == 0)
    {
        World->GetTimerManager().ClearTimer(CheckBotReadyTimerHandle);
    }
#endif
}

void UFortServerBotManagerAthena::CheckForBotBrainActivation()
{
#if WITH_SERVER_CODE
    // 21.40 (0x1536A5E80) runs it every second from OnStart (CheckBotReadyTimerHandle) until each streaming level that should be
    // is loaded and visible, and only then sets the flag, stops the timer and starts the trees: its navmesh is in those levels.
    // 11.00 has no trace of its trigger, so Core runs it where Phoebe's warmup goes on (OnAllBotsSpawned, UnpauseWarmupFailSafe)
    // and, at the latest, as the bots board the aircraft. On navigation data made in the match the henchmen's brains wait for
    // their tiles on Epic's timer, no longer than the warmup.
    if (WaitingNpcs.Num() > 0 && CanActivateBotsBrain())
    {
        StartWaitingBotBrains();
        return;
    }
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_CanActivateBotsBrainOffset;
    if (!BotControllerClass || !Natives::AFortAthenaAIBotController_StartBehaviorTree || Offset <= 0 || CanActivateBotsBrain() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    *(reinterpret_cast<uint8_t*>(this) + Offset) = 1;
    WaitingNpcs.Empty();
    int32_t Bots = 0;
    int32_t Running = 0;
    AFortGameModeAthena* const GameMode = CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const bool bWarmup = GameState && GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(this), BotControllerClass))
    {
        AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(Actor));
        if (!Controller || !Controller->Pawn)
        {
            continue;
        }
        ++Bots;
        AFortAthenaAIBotController* const BotController = reinterpret_cast<AFortAthenaAIBotController*>(Actor);
        UActorComponent* const Patrolling = BotController->GetNpcPatrollingComponent();
        int32_t FarPoints = 0;
        if (Patrolling)
        {
            UObject* const* const Path = MemberOf<UObject*>(reinterpret_cast<UObject*>(Patrolling), L"PatrolPath");
            const TArray<AActor*>* const Points = Path ? MemberOf<TArray<AActor*>>(*Path, L"PatrolPoints") : nullptr;
            FarPoints = Points ? UAthenaNavSystem::RegisterPatrolPathNavigationInvokers(*Points) : 0;
        }
        if (Patrolling && bWarmup && !IsNpcReady(Controller))
        {
            FWaitingNpc Npc;
            Npc.Controller = BotController;
            Npc.FarPoints = FarPoints;
            WaitingNpcs.Add(Npc);
            continue;
        }
        Running += StartBotBrain(BotController, Patrolling, FarPoints) ? 1 : 0;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s activates its bots' brains: %d of %d behavior trees running, %d henchmen wait for the navmesh around them"), *GetName(), Running, Bots, WaitingNpcs.Num());
    if (WaitingNpcs.Num() > 0)
    {
        World->GetTimerManager().SetTimer(CheckBotReadyTimerHandle, FTimerDelegate::CreateUObject(this, &UFortServerBotManagerAthena::StartWaitingBotBrains), 1.0f, true);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale navigation: %s"), *UAthenaNavSystem::DescribeNavigationData(World));
#endif
}

void UFortServerBotManagerAthena::CacheAIPopulationTracker(const UWorld* World)
{
#if WITH_SERVER_CODE
    if (!Member_CachedAIPopulationTracker.IsAvailable() || !UAthenaAISystem::HasAIPopulationTracker() || CachedAIPopulationTracker)
    {
        return;
    }
    if (UAthenaAISystem* const AISystem = UAthenaAISystem::Get(World))
    {
        CachedAIPopulationTracker = static_cast<UObject*>(AISystem->AIPopulationTracker);
    }
    if (!CachedAIPopulationTracker)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: the world's AI system has no AIPopulationTracker for %s"), *GetName());
    }
#endif
}

const TStructArray<FFortServerBotInfo>* UFortServerBotManagerAthena::GetPlayerBots() const
{
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_PlayerBotsOffset;
    const UObject* const Owner = Member_CachedAIPopulationTracker.IsAvailable() ? static_cast<UObject*>(CachedAIPopulationTracker) : reinterpret_cast<const UObject*>(this);
    return Offset > 0 && Owner && FFortServerBotInfo::StaticStruct() ? reinterpret_cast<const TStructArray<FFortServerBotInfo>*>(reinterpret_cast<const uint8_t*>(Owner) + Offset) : nullptr;
}

void UFortServerBotManagerAthena::SetPlayerBotsRestartLeft()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Bots* const BotMutator = IsAvailable() ? static_cast<AFortAthenaMutator_Bots*>(CachedBotMutator) : nullptr;
    const TStructArray<FFortServerBotInfo>* const ManagedBots = GetPlayerBots();
    const ptrdiff_t RestartLeftOffset = Natives::UFortServerBotManagerAthena_PlayerBotsRestartLeftOffset;
    if (!BotMutator || !BotMutator->bSpawnInAir || !ManagedBots || RestartLeftOffset <= 0 || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    // The restarted bots' trees must be allowed to run. A bot without a bus spot gets one from its free fall
    // (UFortAthenaAIBotEvaluator_FreeFalling, 11.01 0x1247F80 -> 0x13C10F0): a bus drop POI volume whose actor bounds are
    // within the mutator's MaxAroundBotDistanceToSearchPOIToLand, so the volumes need their bounds.
    CheckForBotBrainActivation();
    RefillBusDropCaches();
    int32_t Volumes = 0;
    if (HasBusDropCaches())
    {
        for (const FCachedPOIVolumeLocations& Entry : GetMember_CachedValidPOIVolumeLocations())
        {
            Volumes += Entry.POIVolume && Entry.POIVolume->RestoreActorBounds() ? 1 : 0;
        }
    }
    const TStructArray<FFortServerBotInfo>& PlayerBots = *ManagedBots;
    TStructArray<FFortServerBotInfo>& PlayerBotsRestartLeft = *reinterpret_cast<TStructArray<FFortServerBotInfo>*>(reinterpret_cast<uint8_t*>(this) + RestartLeftOffset);
    PlayerBotsRestartLeft.Empty();
    TArray<AActor*> Bots;
    for (int32_t Index = 0; Index < PlayerBots.Num(); ++Index)
    {
        AFortAthenaAIBotController* const BotController = PlayerBots[Index].BotController;
        if (BotController && BotController->IsAnAthenaGameParticipant() && BotController->PrepareRestartInAir())
        {
            // The whole entry: plain data, some of it unreflected, which CopyScriptStruct would leave out.
            FMemory::Memcpy(&PlayerBotsRestartLeft.AddDefaulted(), &PlayerBots[Index], TStructArray<FFortServerBotInfo>::ElementSize());
            Bots.Add(reinterpret_cast<AActor*>(BotController));
        }
    }
    AFortGameStateAthena* const GameState = CachedGameState;
    const int32_t SquadMembers = GameState ? GameState->AddBotsToSquads(Bots) : 0;
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s spawns its bots in the air: %d of %d bots wait for the players' restart to leave the warmup island (%d in their squad's map, %d POI volumes to land at)"),
        *reinterpret_cast<UObject*>(BotMutator)->GetName(), PlayerBotsRestartLeft.Num(), PlayerBots.Num(), SquadMembers, Volumes);
#endif
}

void UFortServerBotManagerAthena::RemovePlayerBotRestartLeft(const AFortAthenaAIBotController* BotController)
{
#if WITH_SERVER_CODE
    const ptrdiff_t RestartLeftOffset = Natives::UFortServerBotManagerAthena_PlayerBotsRestartLeftOffset;
    if (RestartLeftOffset <= 0)
    {
        return;
    }
    TStructArray<FFortServerBotInfo>& PlayerBotsRestartLeft = *reinterpret_cast<TStructArray<FFortServerBotInfo>*>(reinterpret_cast<uint8_t*>(this) + RestartLeftOffset);
    for (int32_t Index = PlayerBotsRestartLeft.Num() - 1; Index >= 0; --Index)
    {
        if (PlayerBotsRestartLeft[Index].BotController == BotController)
        {
            PlayerBotsRestartLeft.RemoveAt(Index);
        }
    }
#endif
}

void UFortServerBotManagerAthena::GetBotName(FString& OutName, FString& OutAccountId)
{
#if WITH_SERVER_CODE
    OutName.Reset();
    OutAccountId.Reset();
    if (!FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    // FFortAthenaAIBotNameDataTableRow (11.00: FTableRowBase, then FString Name at +0x8).
    struct FBotNameRow
    {
        uint8_t TableRowBase[0x8];
        FString Name;
    };
    // UFortAthenaAIBotNameDataAsset::DefaultNameDataTable. The region tables (RegionData, by the session's matchmaking
    // region, when UseRegionalNameList is on) need a region this server doesn't have, so the default one is read.
    static UClass* const NameDataClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotNameDataAsset");
    UObject* const NameData = Member_BotNameDataAsset.IsAvailable() ? BotNameDataAsset.LoadSynchronous() : nullptr;
    const UProperty* const DefaultTableProperty = NameData && NameDataClass && NameData->IsA(NameDataClass) ? NameDataClass->FindPropertyByName(FName(L"DefaultNameDataTable", FNAME_Find)) : nullptr;
    TAssetPtr<UObject>* const DefaultTable = DefaultTableProperty ? reinterpret_cast<TAssetPtr<UObject>*>(reinterpret_cast<uint8_t*>(NameData) + DefaultTableProperty->GetOffset_ForInternal()) : nullptr;
    UDataTable* const Table = DefaultTable ? Cast<UDataTable>(DefaultTable->LoadSynchronous()) : nullptr;

    // Names already given this match (the manager lives for one match).
    static TWeakObjectPtr<UFortServerBotManagerAthena> NamesFor;
    static TSet<FString> UsedNames;
    if (NamesFor.Get() != this)
    {
        NamesFor = TWeakObjectPtr<UFortServerBotManagerAthena>(this);
        UsedNames.Empty();
    }
    // 12.21+ rows also carry the account id of the player the name was taken from (UniqueId, the shipped tables'
    // UniqueID column). Read by reflection: older rows have no such member.
    const UScriptStruct* const RowStruct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
    const UProperty* const AccountIdProperty = RowStruct ? RowStruct->FindPropertyByName(FName(L"UniqueId", FNAME_Find)) : nullptr;
    const int32_t AccountIdOffset = AccountIdProperty && AccountIdProperty->GetClass()->HasAnyCastFlag(CASTCLASS_UStrProperty) ? AccountIdProperty->GetOffset_ForInternal() : -1;
    struct FNameEntry
    {
        const FString* Name;
        const FString* AccountId;
    };
    TArray<FNameEntry> Free;
    TArray<FNameEntry> All;
    auto AddName = [&](const FString& Name, const FString* AccountId)
    {
        if (Name.Len() == 0)
        {
            return;
        }
        All.Add({ &Name, AccountId });
        if (!UsedNames.Contains(Name))
        {
            Free.Add({ &Name, AccountId });
        }
    };
    if (Table)
    {
        for (auto& Pair : Table->GetRowMap())
        {
            AddName(reinterpret_cast<const FBotNameRow*>(Pair.Value)->Name, AccountIdOffset > 0 ? reinterpret_cast<const FString*>(Pair.Value + AccountIdOffset) : nullptr);
        }
    }
    // The table is stripped from the PC paks (bStripFromClientBuilds); without Core's server-assets pak it doesn't load,
    // so Core's baked copy of it stands in.
    const bool bBaked = All.Num() == 0;
    if (bBaked)
    {
        for (const FString& Name : FortAthenaAIBotNameData::GetBakedDefaultNameDataTable())
        {
            AddName(Name, nullptr);
        }
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s has no bot names from %s (%s), so the bots take Core's baked PhoebeNames_NA (%d names)"), *GetName(),
                NameData ? *NameData->GetName() : L"no name data", *(Table ? Table->GetName() + L" has no rows" : FString(L"its default table didn't load")),
                All.Num());
        }
    }
    const bool bReused = Free.Num() == 0;
    const TArray<FNameEntry>& Pool = bReused ? All : Free;
    if (Pool.Num() == 0)
    {
        return;
    }
    const FNameEntry& Picked = Pool[FMath::Rand() % Pool.Num()];
    OutName = *Picked.Name;
    // A row given twice (every name taken) keeps its account id to the first bot: the id is the bot's UniqueId, which
    // the game state's team and squad maps key on.
    if (Picked.AccountId && !bReused)
    {
        OutAccountId = *Picked.AccountId;
    }
    UsedNames.Add(OutName);
    if (UsedNames.Num() <= 3)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s names a bot %s (account id %s) from %s (%d names, %d still free)"), *GetName(), *OutName,
            OutAccountId.Len() > 0 ? *OutAccountId : L"none", bBaked ? L"Core's baked PhoebeNames_NA" : *Table->GetName(), All.Num(),
            Free.Num() - 1);
    }
#endif
}

bool UFortServerBotManagerAthena::UsesValidAccountIdForBots() const
{
    return HasBotsUniqueIDUseValidAccountID() && GetMember_BotsUniqueIDUseValidAccountID().GetValueAtLevel(0.0f) > 0.0f;
}

void UFortServerBotManagerAthena::AssignBotUniqueId(AFortAthenaAIBotController* Bot, const FString& Name, const FString& AccountId)
{
#if WITH_SERVER_CODE
    AController* const Controller = Bot ? Cast<AController>(reinterpret_cast<UObject*>(Bot)) : nullptr;
    APlayerState* const State = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    if (!State || State->UniqueId.IsValid() || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    // The name row's account id when the name step uses it (GetBotName gives each row's once a match), else unique per
    // match from the name. FortGameModeAthena.cpp tells bots from players by bIsABot, not by the id.
    static int32_t NextBotId = 0;
    ++NextBotId;
    const FString Id = AccountId.Len() > 0 && UsesValidAccountIdForBots() ? AccountId
        : FString::Printf(L"PhoebeBot%d%s", NextBotId, *(Name.Len() > 0 ? Name : reinterpret_cast<UObject*>(Bot)->GetName()));
    const bool bAssigned = FCoreAthenaBotController::MakeUniqueId(State, Id);
    if (bAssigned)
    {
        FCoreAthenaBotManager::ReportBotAccount(State->UniqueId.ToString(), Name);
    }
    AFortPlayerStateAthena* const AthenaState = bAssigned && AFortPlayerStateAthena::HasBotUniqueId() ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State)) : nullptr;
    if (AthenaState)
    {
        FUniqueNetIdRepl::StaticStruct()->CopyScriptStruct(&AthenaState->GetMember_BotUniqueId(), &State->GetMember_UniqueId());
        AthenaState->ForceNetUpdate();
    }
    static int32_t Logged = 0;
    if (Logged < 2 || !bAssigned)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's player state %s"), *reinterpret_cast<UObject*>(Bot)->GetName(),
            *(bAssigned ? L"has the id " + State->UniqueId.ToString() + (AthenaState ? L" (its BotUniqueId too)" : L"") : FString(L"got no id (no CreateUniquePlayerId): it can't join its squad's map")));
    }
#endif
}

// Whether Core's forced bots fill a match that has no more places than its teams (Team Rumble's 2 teams of 20 for 40
// players, 50v50, Teams of 20), so the players' teams need bots too. Epic's playlists with bots (solo, duos, squads)
// have 100 teams for 100 players. The Knockouts as well (12.20's Operation: Knockout, 14.10's Marvel Knockout), whose teams
// are one squad each (16 teams of 4 for 64 players): their bracket has no place for a 17th team, so a player who filled
// stood alone and the bots they left over sat the match out (#1265). And Marvel
// Takeover, whose 2 teams may each hold all 16 players: the build's team step put every bot on one team.
static bool FillsPlayersTeams(const UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    const AFortAthenaMutator_Bots* const BotMutator = UFortServerBotManagerAthena::IsAvailable() ? static_cast<AFortAthenaMutator_Bots*>(Manager->CachedBotMutator) : nullptr;
    AFortGameStateAthena* const GameState = BotMutator && BotMutator->IsForced() ? static_cast<AFortGameStateAthena*>(Manager->CachedGameState) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist && UFortPlaylistAthena::HasTeamSizes() && AFortPlayerStateAthena::HasSquadId() && AFortTeamInfo::HasTeamMembers() && Playlist->MaxTeamCount > 1
        && (Playlist->MaxTeamSize > Playlist->MaxSquadSize || AFortAthenaMutator_Cobalt::GetCurrent(GameState)) && (Playlist->MaxTeamCount * Playlist->MaxTeamSize <= Playlist->MaxPlayers || AFortAthenaMutator_Hydrogen::GetCurrent(GameState))
        && Finder::ResolveBotTeamLive();
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
// Whether the bots of a playlist whose teams are one squad (duos, trios, squads) take the places players who fill leave open:
// the panel's "Fill players' teams with bots", off by default, on the playlists Epic gave its bots too. In the warmup only.
static bool FillsPlayersSquads(const UFortServerBotManagerAthena* Manager)
{
    const FCoreAthenaBotManager* const CoreBotManager = FCoreAthenaBotManager::Get();
    if (!CoreBotManager || !CoreBotManager->GetSettings().bFillPlayerTeams || !UFortServerBotManagerAthena::IsAvailable())
    {
        return false;
    }
    const AFortAthenaMutator_Bots* const BotMutator = static_cast<AFortAthenaMutator_Bots*>(Manager->CachedBotMutator);
    AFortGameStateAthena* const GameState = Manager->CachedGameState;
    UFortPlaylistAthena* const Playlist = BotMutator && GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist && UFortPlaylistAthena::HasTeamSizes() && AFortPlayerStateAthena::HasSquadId() && AFortTeamInfo::HasTeamMembers() && !BotMutator->bBotHostileToHumanPlayersOnly
        && GameState->GamePhase <= EAthenaGamePhase::GetWarmup() && Playlist->MaxTeamCount > 1 && Playlist->MaxTeamSize > 1 && Playlist->MaxTeamSize <= Playlist->MaxSquadSize
        && Finder::ResolveBotTeamLive();
}

// The bot team and squad the build goes on with once no player's team has room. The team step (12.21 0x...F07D0E0, 15.20
// 0x2202DB0) numbers a new bot squad from the last one's (12.21 0x...F089010), so left on a player's it would give one twice.
struct FInterruptedBotTeam
{
    TWeakObjectPtr<UFortServerBotManagerAthena> Manager;
    TWeakObjectPtr<AFortTeamInfo> Team;
    uint8_t Squad = 0;
    AFortTeamInfo* PlayersTeam = nullptr; // only compared
};
static FInterruptedBotTeam InterruptedBotTeam;

// The next bot's team where FillsPlayersSquads: the lowest team with a player and room whose players all fill, those still
// loading counted. Without one the build's own team step goes on where it was. The spawning policy brings as many bots as
// the players leave places in the match, so these are none on top.
static void PickPlayersSquadForNextBot(UFortServerBotManagerAthena* Manager, AFortGameModeAthena* GameMode)
{
    const bool bFills = FillsPlayersSquads(Manager);
    bool bInterrupted = InterruptedBotTeam.Manager.Get() == Manager;
    if (!bFills && !bInterrupted)
    {
        return;
    }
    AFortTeamInfo*& LastTeam = *reinterpret_cast<AFortTeamInfo**>(reinterpret_cast<uint8_t*>(Manager) + Natives::UFortServerBotManagerAthena_LastBotTeamOffset);
    uint8_t& LastSquad = *(reinterpret_cast<uint8_t*>(Manager) + Natives::UFortServerBotManagerAthena_LastBotSquadOffset);
    // The build has moved on by itself.
    bInterrupted = bInterrupted && LastTeam == InterruptedBotTeam.PlayersTeam;

    AFortTeamInfo* NextTeam = nullptr;
    uint8_t NextSquad = 0;
    int32_t NextRoom = 0;
    if (bFills)
    {
        const FCoreAthenaBotManager* const CoreBotManager = FCoreAthenaBotManager::Get();
        AFortGameStateAthena* const GameState = Manager->CachedGameState;
        UFortPlaylistAthena* const Playlist = GameState->GetCurrentPlaylist();
        const int32_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
        TMap<uint8_t, int32_t> Reserved;
        TSet<uint8_t> KeptTeams;
        for (const auto& [Team, Id] : GameMode->GetTeamReservations())
        {
            ++Reserved.FindOrAdd(Team);
            if (!CoreBotManager->IsFillPlayer(Id))
            {
                KeptTeams.Add(Team);
            }
        }
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), AFortTeamInfo::StaticClass()))
        {
            AFortTeamInfo* const Team = reinterpret_cast<AFortTeamInfo*>(Actor);
            const uint8_t TeamNumber = static_cast<uint8_t>(Team->Team);
            if (TeamNumber < FirstTeam || TeamNumber >= FirstTeam + Playlist->MaxTeamCount || KeptTeams.Contains(TeamNumber)
                || (NextTeam && TeamNumber > static_cast<uint8_t>(NextTeam->Team)))
            {
                continue;
            }
            const TArray<AController*>& Members = Team->TeamMembers;
            int32_t Players = 0;
            uint8_t Squad = 0;
            bool bFill = true;
            for (AController* const Member : Members)
            {
                if (!Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Member)))
                {
                    continue;
                }
                ++Players;
                AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Member->PlayerState)));
                bFill = bFill && State && State->UniqueId.IsValid() && CoreBotManager->IsFillPlayer(State->UniqueId.ToString());
                Squad = State && Squad == 0 ? static_cast<uint8_t>(State->SquadId) : Squad;
            }
            const int32_t* const Places = Reserved.Find(TeamNumber);
            const int32_t Room = Playlist->MaxTeamSize - Members.Num() - FMath::Max((Places ? *Places : 0) - Players, 0);
            if (Players > 0 && bFill && Squad != 0 && Room > 0)
            {
                NextTeam = Team;
                NextSquad = Squad;
                NextRoom = Room;
            }
        }
    }

    if (!NextTeam)
    {
        if (bInterrupted)
        {
            LastTeam = InterruptedBotTeam.Team.Get();
            LastSquad = InterruptedBotTeam.Squad;
        }
        InterruptedBotTeam = FInterruptedBotTeam();
        return;
    }
    if (!bInterrupted)
    {
        InterruptedBotTeam.Manager = TWeakObjectPtr<UFortServerBotManagerAthena>(Manager);
        InterruptedBotTeam.Team = TWeakObjectPtr<AFortTeamInfo>(LastTeam);
        InterruptedBotTeam.Squad = LastSquad;
    }
    if (!bInterrupted || InterruptedBotTeam.PlayersTeam != NextTeam)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: the next bots fill %d place(s) of the players' squad %d on %s"), NextRoom, static_cast<int32_t>(NextSquad),
            *EFortTeam{ static_cast<uint8_t>(NextTeam->Team) }.ToString());
    }
    InterruptedBotTeam.PlayersTeam = NextTeam;
    LastTeam = NextTeam;
    LastSquad = NextSquad;
}
#endif

void UFortServerBotManagerAthena::PickNextBotTeam()
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = IsAvailable() ? static_cast<AFortGameModeAthena*>(CachedGameMode) : nullptr;
    if (!GameMode)
    {
        return;
    }
    if (!FillsPlayersTeams(this))
    {
        PickPlayersSquadForNextBot(this, GameMode);
        return;
    }
    AFortGameStateAthena* const GameState = CachedGameState;
    UFortPlaylistAthena* const Playlist = GameState->GetCurrentPlaylist();
    const bool bSquadTeams = Playlist->MaxTeamSize <= Playlist->MaxSquadSize;
    // Later only respawns come, which keep their team (KeepTeamAfterRespawn).
    if (bSquadTeams && GameState->GamePhase > EAthenaGamePhase::GetWarmup())
    {
        return;
    }
    const int32_t FirstTeam = EFortTeam::GetHumanPvP_Team1();
    // The places kept for the match's players, those still loading in included.
    TMap<uint8_t, int32_t> Reserved;
    // Where a team is one squad, a player without Fill keeps the team to their party.
    const FCoreAthenaBotManager* const FillManager = bSquadTeams ? FCoreAthenaBotManager::Get() : nullptr;
    TSet<uint8_t> KeptTeams;
    for (const auto& [Team, Id] : GameMode->GetTeamReservations())
    {
        ++Reserved.FindOrAdd(Team);
        if (FillManager && !FillManager->IsFillPlayer(Id))
        {
            KeptTeams.Add(Team);
        }
    }
    AFortTeamInfo* NextTeam = nullptr;
    int32_t NextTeamSize = 0;
    int32_t PlayersLoading = 0;
    int32_t TeamsWithRoom = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), AFortTeamInfo::StaticClass()))
    {
        AFortTeamInfo* const Team = reinterpret_cast<AFortTeamInfo*>(Actor);
        const uint8_t TeamNumber = static_cast<uint8_t>(Team->Team);
        const TArray<AController*>& Members = Team->TeamMembers;
        if (TeamNumber < FirstTeam || TeamNumber >= FirstTeam + Playlist->MaxTeamCount || Members.Num() >= Playlist->MaxTeamSize || KeptTeams.Contains(TeamNumber))
        {
            continue;
        }
        ++TeamsWithRoom;
        int32_t Players = 0;
        for (AController* const Member : Members)
        {
            Players += Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Member)) ? 1 : 0;
        }
        const int32_t* const Places = Reserved.Find(TeamNumber);
        const int32_t Loading = FMath::Max((Places ? *Places : 0) - Players, 0);
        const int32_t Size = Members.Num() + Loading;
        // Where a team is one squad, one whose players are still loading comes last: their squad isn't known before they are in.
        const bool bLoadingLast = bSquadTeams && NextTeam && (Loading > 0) != (PlayersLoading > 0);
        if (!NextTeam || (bLoadingLast ? Loading == 0 : Size < NextTeamSize || (Size == NextTeamSize && TeamNumber < static_cast<uint8_t>(NextTeam->Team))))
        {
            NextTeam = Team;
            NextTeamSize = Size;
            PlayersLoading = Loading;
        }
    }
    static TWeakObjectPtr<UFortServerBotManagerAthena> LoggedFor;
    if (LoggedFor.Get() != this)
    {
        LoggedFor = TWeakObjectPtr<UFortServerBotManagerAthena>(this);
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s shares its bots out over %s's %d teams of %d, in squads of %d (%d with room now, the first bot joins %s)"), *reinterpret_cast<UObject*>(this)->GetName(),
            *Playlist->PlaylistNameText(), static_cast<int32_t>(Playlist->MaxTeamCount), static_cast<int32_t>(Playlist->MaxTeamSize), static_cast<int32_t>(Playlist->MaxSquadSize), TeamsWithRoom,
            *(NextTeam ? EFortTeam{ static_cast<uint8_t>(NextTeam->Team) }.ToString() : FString(L"the team the build finds")));
    }
    if (!NextTeam)
    {
        return;
    }

    // The squad: a player's with room whose players all play with Fill (the places matchmaking would have filled with
    // players), else one of the team's bots' with room, else a new one, counting down from 255 as late players' do (the
    // match assignment's count up from 1).
    struct FSquad
    {
        int32_t Members = 0;
        bool bPlayers = false;
        bool bFill = true;
    };
    const FCoreAthenaBotManager* const CoreBotManager = FCoreAthenaBotManager::Get();
    TMap<uint8_t, FSquad> TeamSquads;
    TSet<uint8_t> UsedSquads;
    for (APlayerState* const PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        const uint8_t SquadId = State ? static_cast<uint8_t>(State->SquadId) : 0;
        if (SquadId == 0)
        {
            continue;
        }
        UsedSquads.Add(SquadId);
        if (static_cast<uint8_t>(State->TeamIndex) != static_cast<uint8_t>(NextTeam->Team))
        {
            continue;
        }
        FSquad& Squad = TeamSquads.FindOrAdd(SquadId);
        ++Squad.Members;
        if (Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner())))
        {
            Squad.bPlayers = true;
            Squad.bFill = Squad.bFill && CoreBotManager && State->UniqueId.IsValid() && CoreBotManager->IsFillPlayer(State->UniqueId.ToString());
        }
    }
    uint8_t NextSquad = 0;
    bool bNextSquadHasPlayers = false;
    for (const TPair<uint8_t, FSquad>& Pair : TeamSquads)
    {
        // A player still loading in may belong to any of the team's players' squads.
        const int32_t Members = Pair.Value.Members + (Pair.Value.bPlayers ? PlayersLoading : 0);
        if (Members < Playlist->MaxSquadSize && Pair.Value.bFill && (NextSquad == 0 || (Pair.Value.bPlayers && !bNextSquadHasPlayers)))
        {
            NextSquad = Pair.Key;
            bNextSquadHasPlayers = Pair.Value.bPlayers;
        }
    }
    for (int32_t Candidate = 255; NextSquad == 0 && Candidate > 0; --Candidate)
    {
        NextSquad = UsedSquads.Contains(static_cast<uint8_t>(Candidate)) ? 0 : static_cast<uint8_t>(Candidate);
    }
    *reinterpret_cast<AFortTeamInfo**>(reinterpret_cast<uint8_t*>(this) + Natives::UFortServerBotManagerAthena_LastBotTeamOffset) = NextTeam;
    *(reinterpret_cast<uint8_t*>(this) + Natives::UFortServerBotManagerAthena_LastBotSquadOffset) = NextSquad;
#endif
}

// 12.21: a bot's respawn (AFortAthenaAIBotController::RespawnPlayerAfterDeath 0x...F2FD680) runs ConfigureBot
// (0x...F08FF40) again, and its team step (0x...F07D0E0) takes the manager's last bot team or, when that team is full,
// a new one from the game mode (picker 0x...F089010, 0x...EF9F1B0). The dead bot still counts in its own team, so its
// respawn moved it to a fresh team (Knockout: squads 4 to 19 spread over teams 20 to 36, outside every fight and not
// among the losers, CoreV2 #1075, #1081). 12.61's team step (UAthenaAIServicePlayerBots::AssignTeamAndSquad in 21.40,
// +0x1A28320, picker +0x1A348A0) takes, with the last bot team full, the first team of the game mode's list under
// MaxTeamSize: any team when the playlist has bAllowBotsInHumanTeams and bIsLargeTeamGame, else through PickTeam
// (+0x19474D0) the first one without a human (12.61 Fritter: team 5, past the playlist's MaxTeamCount 2). Best guess
// at Epic's behaviour: a respawned bot keeps its team and squad, as a
// player does. The team step runs after this call returns, so its placement is undone on the next tick through the
// build's own PlaceBotOnTeam.
// The counts follow both moves: a bot the playlist brings back never left AliveBots or its team's count (its death's
// OnAgentDied skips OnAgentGameOver while RespawnAfterDeathTimerHandle runs, see AFortAthenaAIBotController::
// OnPossesedPawnDied), and 12.61's PlaceBotOnTeam goes through AFortGameModeZone::ChangeTeam (+0x1E6F680), whose
// PreTeamChange (+0x1949820: RemoveFromAliveBots(.., bIsTeamSwitching true), +0x194D860) and PostTeamChange (+0x19491D0:
// AddToAliveBots, +0x1922F70) move the bot's count between the teams. So the build's step to a fresh team counts that
// team in TeamsLeft for the tick it holds the bot, and the move back here takes it off again: no team is left over.
// On 15.10 a respawn runs no SetStartupInventory, and its team step (0x21ED1B0) is over by the next tick, so the team is
// read before the new pawn is spawned (FCoreAthenaBotManager::NotifyNativeBotRestarted).
void UFortServerBotManagerAthena::KeepTeamAfterRespawn(AFortPlayerStateAthena* State)
{
    AFortGameModeAthena* const GameMode = State && IsAvailable() ? static_cast<AFortGameModeAthena*>(CachedGameMode) : nullptr;
    if (!GameMode)
    {
        return;
    }
    AFortGameStateAthena* const GameState = CachedGameState;
    AFortTeamInfo* const Team = State->PlayerTeam;
    UWorld* const World = GameMode->GetWorld();
    if (!Team || !World || !AFortPlayerStateAthena::HasSquadId() || static_cast<uint8_t>(State->SquadId) == 0 || !Finder::ResolvePlaceBotOnTeamLive())
    {
        return;
    }
    const uint8_t SquadId = State->SquadId;
    const TWeakObjectPtr<AFortGameModeAthena> WeakGameMode(GameMode);
    const TWeakObjectPtr<AFortGameStateAthena> WeakGameState(GameState);
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakState(State);
    const TWeakObjectPtr<AFortTeamInfo> WeakTeam(Team);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakGameMode, WeakGameState, WeakState, WeakTeam, SquadId]
    {
        AFortGameModeAthena* const DeferredGameMode = WeakGameMode.Get();
        AFortPlayerStateAthena* const DeferredState = WeakState.Get();
        AFortTeamInfo* const OldTeam = WeakTeam.Get();
        if (!DeferredGameMode || !DeferredState || !OldTeam || (DeferredState->PlayerTeam == OldTeam && static_cast<uint8_t>(DeferredState->SquadId) == SquadId))
        {
            return;
        }
        AFortTeamInfo* const NewTeam = DeferredState->PlayerTeam;
        if (!DeferredGameMode->PlaceBotOnTeam(DeferredState, OldTeam, SquadId))
        {
            return;
        }
        if (AFortGameStateAthena* const DeferredGameState = WeakGameState.Get())
        {
            DeferredGameState->AddPlayerStateToGameMemberInfo(DeferredState);
        }
        static int32_t Logged = 0;
        if (Logged++ < 8)
        {
            // A fresh team from the game mode's picker can be past EFortTeam's named values (12.61 Playlist_Fritter_40 and
            // 12.21 Playlist_Rumble_Op logged an empty name), so the team's number goes with its name.
            const auto TeamText = [](const AFortTeamInfo* Team)
            {
                if (!Team)
                {
                    return FString(TEXT("no team"));
                }
                const uint8_t TeamValue = static_cast<uint8_t>(Team->Team);
                const FString Name = EFortTeam{ TeamValue }.ToString();
                return Name.IsEmpty() ? FString::Printf(TEXT("team %d"), static_cast<int32_t>(TeamValue)) : FString::Printf(TEXT("%s (team %d)"), *Name, static_cast<int32_t>(TeamValue));
            };
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s respawned and stays on %s, squad %d (the respawn's team step gave it %s)"), *DeferredState->GetPlayerName(),
                *TeamText(OldTeam), static_cast<int32_t>(SquadId), *TeamText(NewTeam));
        }
    }));
}

#if WITH_SERVER_CODE
// The squad of the players on a team: 0 with none, or with more than one (Team Rumble's teams hold many).
static uint8_t GetPlayersOnlySquad(const AFortGameStateAthena* GameState, uint8_t TeamIndex)
{
    uint8_t Squad = 0;
    for (APlayerState* const PlayerState : static_cast<const TArray<APlayerState*>&>(GameState->PlayerArray))
    {
        AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(PlayerState));
        if (!State || static_cast<uint8_t>(State->TeamIndex) != TeamIndex || static_cast<uint8_t>(State->SquadId) == 0
            || !Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner())))
        {
            continue;
        }
        if (Squad != 0 && Squad != static_cast<uint8_t>(State->SquadId))
        {
            return 0;
        }
        Squad = static_cast<uint8_t>(State->SquadId);
    }
    return Squad;
}

// A Decoy Grenade's copy of its thrower (12.x: B_Athena_DangerGrape's BeginPlay, SpawnBot then JoinTeam) and its marker
// (CoreV2 #1063, #1169). The copy isn't a participant: BP_Pawn_DangerGrape's AIControllerClass is
// BP_PhoebeController_NonParticipant (13.00's data; 12.41 spawns the same controller), so it gets no squad (12.40
// 0x19C0080) and JoinTeam (0x19D1EE0) changes only its team.
// The clients' marker goes to each player state of the PlayerArray with the local player's team and SquadId (12.40
// 0x191E060, UAthenaIndicatorPlayersCache 0x259E7E0), whatever the squad map holds, but that list is only built again when
// a game member is added or removed, or the local player's own state changes. So the copy takes its team's SquadId, and
// an item for the clients alone has them look at it. It must not be in the server's team map: the check whether a
// player's team is out (0x19D1D50) counts everyone there who stands, so a solo player would be knocked down while the
// copy is up. Epic's own writer isn't in the build. AI on no player's team (henchmen, bosses) is left alone.
static void MarkDecoyForTeam(AFortGameStateAthena* GameState, AFortPlayerStateAthena* State)
{
    UWorld* const World = GameState->GetWorld();
    if (!World || !AFortPlayerStateAthena::HasSquadId() || !AFortGameStateAthena::HasGameMemberInfoArray())
    {
        return;
    }
    // The Blueprint's JoinTeam comes right after SpawnBot returns.
    const TWeakObjectPtr<AFortGameStateAthena> WeakGameState(GameState);
    const TWeakObjectPtr<AFortPlayerStateAthena> WeakState(State);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakGameState, WeakState]
    {
        AFortGameStateAthena* const DeferredGameState = WeakGameState.Get();
        AFortPlayerStateAthena* const DeferredState = WeakState.Get();
        UWorld* const DeferredWorld = DeferredGameState ? DeferredGameState->GetWorld() : nullptr;
        // A Marauder has its squad from its mutator.
        if (!DeferredWorld || !DeferredState || static_cast<uint8_t>(DeferredState->SquadId) != 0)
        {
            return;
        }
        const uint8_t Squad = GetPlayersOnlySquad(DeferredGameState, static_cast<uint8_t>(DeferredState->TeamIndex));
        if (Squad == 0)
        {
            return;
        }
        DeferredState->SquadId = Squad;
        DeferredState->ForceNetUpdate();
        // The item after the SquadId: a client that has the item first builds its list without the marker, and nothing
        // has it build it again.
        FTimerHandle Handle;
        DeferredWorld->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakGameState, WeakState]
        {
            AFortGameStateAthena* const MarkedGameState = WeakGameState.Get();
            AFortPlayerStateAthena* const MarkedState = WeakState.Get();
            if (MarkedGameState && MarkedState)
            {
                MarkedGameState->AddPlayerStateIndicatorToGameMemberInfo(MarkedState);
                UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s is marked for squad %d"), *MarkedState->GetPlayerName(), static_cast<int32_t>(static_cast<uint8_t>(MarkedState->SquadId)));
            }
        }), 0.5f, false);
    }));
}
#endif

bool UFortServerBotManagerAthena::IsNonParticipant(const UObject* Controller)
{
    UClass* const BotClass = AFortAthenaAIBotController::StaticClass();
    return Controller && BotClass && Controller->IsA(BotClass) && !reinterpret_cast<const AFortAthenaAIBotController*>(Controller)->IsAnAthenaGameParticipant();
}

#if WITH_SERVER_CODE
static bool HasPlayer(AFortTeamInfo* Team)
{
    for (AController* const Member : static_cast<const TArray<AController*>&>(Team->TeamMembers))
    {
        if (Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Member)))
        {
            return true;
        }
    }
    return false;
}

// A bot of a match whose bots fill the players' teams, once it is on its team.
static void ShowBotToTeam(AFortGameModeAthena* GameMode, AFortGameStateAthena* GameState, AFortPlayerStateAthena* State)
{
    AFortTeamInfo* const Team = State->PlayerTeam;
    // The team's AddToTeam (0x17AF4C0) leaves a bot out of its AFortTeamPrivateInfo (bIsABot), where the clients read
    // their squadmates' health.
    if (AFortTeamPrivateInfo* const TeamPrivate = AFortPlayerState::HasPlayerTeamPrivate() ? static_cast<AFortTeamPrivateInfo*>(State->PlayerTeamPrivate) : nullptr)
    {
        TeamPrivate->AddPlayerState(State);
    }
    // The clients' squad list, in the warmup already (a respawn's death leaves the bot in it, so the add finds it there).
    GameState->AddPlayerStateToGameMemberInfo(State);
    static int32_t Logged = 0;
    if (Logged < 4 || !Team)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s %s (squad %d)%s"), *State->GetPlayerName(), *(Team ? L"joins " + EFortTeam{ static_cast<uint8_t>(Team->Team) }.ToString() : FString(L"has no team")),
            static_cast<int32_t>(static_cast<uint8_t>(State->SquadId)), *GameMode->DescribeTeamXPlayersLeft());
    }
}

// The tick after, for a bot whose team step is still to come. Where FillsPlayersSquads, only one on a player's team.
static void ShowBotToTeamNextTick(UFortServerBotManagerAthena* Manager, UWorld* World, AFortAthenaAIBotController* Bot)
{
    const TWeakObjectPtr<UFortServerBotManagerAthena> WeakManager(Manager);
    const TWeakObjectPtr<AFortAthenaAIBotController> WeakBot(Bot);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakManager, WeakBot]()
    {
        UFortServerBotManagerAthena* const BotManager = WeakManager.Get();
        AController* const Controller = reinterpret_cast<AController*>(WeakBot.Get());
        AFortPlayerStateAthena* const State = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
        AFortGameModeAthena* const GameMode = BotManager ? static_cast<AFortGameModeAthena*>(BotManager->CachedGameMode) : nullptr;
        AFortGameStateAthena* const TeamGameState = BotManager ? static_cast<AFortGameStateAthena*>(BotManager->CachedGameState) : nullptr;
        if (State && GameMode && TeamGameState && (FillsPlayersTeams(BotManager) || (State->PlayerTeam && HasPlayer(State->PlayerTeam))))
        {
            ShowBotToTeam(GameMode, TeamGameState, State);
        }
    }));
}
#endif

void UFortServerBotManagerAthena::OnBotConfigured(AFortAthenaAIBotController* Bot)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Bot && IsAvailable() && FCoreAthenaBotManager::HasNativePlayerBots() ? static_cast<AFortGameModeAthena*>(CachedGameMode) : nullptr;
    if (!GameMode)
    {
        return;
    }
    GameMode->UpdateTeamXPlayersLeft();
    AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Bot)->PlayerState)));
    if (!State)
    {
        return;
    }
    // The name step is over, and the player state hasn't replicated since the spawn.
    State->SetBotUniqueIdToUniqueId();
    KeepTeamAfterRespawn(State);
    if (!FillsPlayersTeams(this))
    {
        PickNextBotTeam();
        // A bot spawned once the match is on (a Bot Grenade's; a respawn) never boards, so Core's PlaceBotsInAircraft
        // never makes it a game member.
        // The clients' team and squad maps come only from GameMemberInfoArray (12.10 NotifyGameMemberAdded 0x1879840,
        // whose +0x1668 broadcast the HUD's player indicator layer binds at 0x49F99D0 to rebuild its teammates'
        // markers), so a bot PlaceBotOnTeam (0x18305C0) put on a player's team had no marker above its head. Best guess
        // at Epic's site: the bot's placement, as Core's players get theirs when placed.
        // AI that isn't one of the match's players (bIsAnAthenaGameParticipant false in its controller's defaults:
        // BP_PhoebeController_NonParticipant, 12.x's henchmen, bosses and Decoy Grenade copies; 11.30's stormtroopers)
        // isn't a member: it doesn't board (AFortGameStateAthena::PlaceBotsInAircraft).
        AFortGameStateAthena* const GameState = static_cast<AFortGameStateAthena*>(CachedGameState);
        if (!GameState || GameState->GamePhase <= EAthenaGamePhase::GetWarmup())
        {
            if (UWorld* const WarmupWorld = GameState && FillsPlayersSquads(this) ? GameState->GetWorld() : nullptr)
            {
                ShowBotToTeamNextTick(this, WarmupWorld, Bot);
            }
            return;
        }
        if (!Bot->IsAnAthenaGameParticipant())
        {
            MarkDecoyForTeam(GameState, State);
            return;
        }
        UWorld* const World = AFortPlayerStateAthena::HasSquadId() && static_cast<uint8_t>(State->SquadId) == 0 ? GameState->GetWorld() : nullptr;
        if (!World)
        {
            GameState->AddPlayerStateToGameMemberInfo(State);
            return;
        }
        // 12.21 SpawnBot (0x...F09FE40) configures the bot (this call) before its PlaceBotOnTeam (sub 0x...F07D0E0 ->
        // AFortGameModeAthena::PlaceBotOnTeam 0x...EF9FB10: ChangeTeam, then SquadId = the bot data's CustomSquadId or
        // the manager's), and a Bot Grenade's BP JoinTeam()s its bots to the thrower's team right after SpawnBot returns.
        // So the squad is still 0 here and the add skipped every grenade bot (CoreV2 #1073: no friendly marker). Without
        // the squad map AFortAthenaAIBotController::GetSquadLeader (0x...ECEF250) finds no leader, so
        // UFortAthenaAIBotEvaluator_SelectNextPOI clears the bot's NextPOI and PatrolAround sends it to the safe zone
        // phase's location (GetRandomLocationSafeToReach 0x...F08B7D0), the map's centre before the storm (#1070).
        // Epic's own writer isn't in the build; add once the spawn's placement and the BP's JoinTeam are done.
        const TWeakObjectPtr<AFortGameStateAthena> WeakGameState(GameState);
        const TWeakObjectPtr<AFortPlayerStateAthena> WeakState(State);
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakGameState, WeakState]
        {
            AFortGameStateAthena* const DeferredGameState = WeakGameState.Get();
            AFortPlayerStateAthena* const DeferredState = WeakState.Get();
            if (DeferredGameState && DeferredState && DeferredGameState->GamePhase > EAthenaGamePhase::GetWarmup())
            {
                DeferredGameState->AddPlayerStateToGameMemberInfo(DeferredState);
            }
        }));
        return;
    }
    UWorld* const World = GameMode->GetWorld();
    if (World && (!State->PlayerTeam || static_cast<uint8_t>(State->SquadId) == 0))
    {
        // 12.21 configures a bot (0x...F08FF40) right before its team step, so it is on no team yet.
        ShowBotToTeamNextTick(this, World, Bot);
    }
    else
    {
        ShowBotToTeam(GameMode, static_cast<AFortGameStateAthena*>(CachedGameState), State);
    }
    PickNextBotTeam();
#endif
}

// The bot whose name step ran last, until its affiliation step (GetServerBotManagerForAffiliation).
static TWeakObjectPtr<AFortAthenaAIBotController> NamedBot;

static void NameBot(UFortServerBotManagerAthena* This, FString& OutName, FString& OutAccountId)
{
    This->GetBotName(OutName, OutAccountId);
    // The name step passes the bot's own BotPlayerName (lea rdx, [controller+BotPlayerName]; Finder::BotPlayerNameCall).
    static UClass* const BotControllerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotController");
    UObject* const Bot = BotControllerClass && AFortAthenaAIBotController::HasBotPlayerName()
        ? reinterpret_cast<UObject*>(reinterpret_cast<uint8_t*>(&OutName) - AFortAthenaAIBotController::BotPlayerNameOffset()) : nullptr;
    if (Bot && Bot->IsA(BotControllerClass))
    {
        This->AssignBotUniqueId(reinterpret_cast<AFortAthenaAIBotController*>(Bot), OutName, OutAccountId);
        NamedBot = TWeakObjectPtr<AFortAthenaAIBotController>(reinterpret_cast<AFortAthenaAIBotController*>(Bot));
    }
}

void UFortServerBotManagerAthena::GetBotNameCall(UFortServerBotManagerAthena* This, FString& OutName)
{
    FString AccountId;
    NameBot(This, OutName, AccountId);
}

void UFortServerBotManagerAthena::GetBotNameAndAccountIdCall(UFortServerBotManagerAthena* This, FString& OutName, FString& OutAccountId)
{
    NameBot(This, OutName, OutAccountId);
}

void UFortServerBotManagerAthena::HookGetBotNameCall(uint8_t* Call, bool bTakesAccountId)
{
    Hooks::RedirectCall(L"UFortServerBotManagerAthena::GetBotName", Call, bTakesAccountId ? reinterpret_cast<void*>(&GetBotNameAndAccountIdCall) : reinterpret_cast<void*>(&GetBotNameCall));
}

void UFortServerBotManagerAthena::HookInlinedGetBotName(uint8_t* Site, const uint8_t (&Arguments)[15], uint8_t* Return)
{
    Hooks::InsertCall(L"UFortServerBotManagerAthena::GetBotName (inlined away)", Site, Arguments, sizeof(Arguments), reinterpret_cast<void*>(&GetBotNameAndAccountIdCall), Return);
}

// The storm circle the drop keeps to on a playlist with bAircraftDropOnlyWithinSafeZone, or with limited lives and a storm
// that starts with the bus (Core's name); false on any other, or before the circle is set. Both picks above keep to it when
// it has places inside.
static bool GetBusDropZone(const UFortServerBotManagerAthena* Manager, FVector& OutCenter, float& OutRadius)
{
#if WITH_SERVER_CODE
    // The playlist's bAircraftDropOnlyWithinSafeZone (9.00 on; Arsenal's): its players' drop is inside the storm circle,
    // which these playlists show from the warmup or the bus. Core's backstop pick keeps to it the same way; 11.00's
    // evaluator pick without POI places (0x13C35A0) is a random foundation of the whole island.
    AFortGameStateAthena* const GameState = UFortServerBotManagerAthena::HasCachedGameState() ? static_cast<AFortGameStateAthena*>(Manager->CachedGameState) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    // Marvel Standoff (14.10) has limited lives and its storm starts with the bus (ESafeZoneStartUp::StartsWithAirCraft, 2):
    // the first circle is 1000 m as the bots board and closes to 500 m at about a bot's running speed, so bots that dropped
    // further out died in it and lost a life each. Epic had no player bots there (its Default.Phoebe.Enable is 0): Core's
    // drop keeps to the circle the first one closes to.
    const bool bStormWithBus = Playlist && UFortPlaylistAthena::HasSafeZoneStartUp() && Playlist->SafeZoneStartUp == 2
        && AFortSafeZoneIndicator::HasNextCenter() && AFortAthenaMutator_BasicLimitedLives::GetCurrent(GameState->GetWorld());
    AFortSafeZoneIndicator* const Zone = Playlist && (Playlist->bAircraftDropOnlyWithinSafeZone || bStormWithBus) && AFortGameStateAthena::HasSafeZoneIndicator()
        ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    if (!Zone || Zone->Radius <= 0.0f)
    {
        return false;
    }
    if (bStormWithBus && !Playlist->bAircraftDropOnlyWithinSafeZone && Zone->NextRadius > 0.0f)
    {
        OutCenter = Zone->NextCenter;
        OutRadius = Zone->NextRadius;
        return true;
    }
    OutCenter = Zone->GetSafeZoneCenter();
    OutRadius = Zone->Radius;
    return true;
#else
    return false;
#endif
}

// The drop pick's branch without POI places (CL-9562734 0x13C35A0, Core's name; 21.40's
// FindRandomClosestBuildingFoundation picks near a location instead): a random CachedBuildingFoundations entry's
// location, the entry removed (RemoveAtSwap) so no two bots get the same one. False when none is left.
static bool PickBusDropFoundation(UFortServerBotManagerAthena* Manager, FVector& OutLocation)
{
#if WITH_SERVER_CODE
    if (!UFortServerBotManagerAthena::HasBusDropCaches())
    {
        return false;
    }
    TArray<ABuildingFoundation*>& Foundations = Manager->CachedBuildingFoundations;
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    if (GetBusDropZone(Manager, ZoneCenter, ZoneRadius))
    {
        TArray<int32_t> Inside;
        for (int32_t Index = 0; Index < Foundations.Num(); ++Index)
        {
            AActor* const Foundation = reinterpret_cast<AActor*>(Foundations[Index]);
            const FVector Location = Foundation && !reinterpret_cast<UObject*>(Foundation)->IsPendingKill() ? Foundation->GetTransform().GetLocation() : ZoneCenter;
            const float DX = Location.X - ZoneCenter.X;
            const float DY = Location.Y - ZoneCenter.Y;
            if (Foundation && DX * DX + DY * DY <= ZoneRadius * ZoneRadius)
            {
                Inside.Add(Index);
            }
        }
        if (Inside.Num() > 0)
        {
            const int32_t Index = Inside[FMath::Min(static_cast<int32_t>(FMath::FRand() * Inside.Num()), Inside.Num() - 1)];
            OutLocation = reinterpret_cast<AActor*>(Foundations[Index])->GetTransform().GetLocation();
            Foundations.RemoveAtSwap(Index);
            return true;
        }
    }
    while (Foundations.Num() > 0)
    {
        const int32_t Index = FMath::Min(static_cast<int32_t>(FMath::FRand() * Foundations.Num()), Foundations.Num() - 1);
        AActor* const Foundation = reinterpret_cast<AActor*>(Foundations[Index]);
        Foundations.RemoveAtSwap(Index);
        if (Foundation && !reinterpret_cast<UObject*>(Foundation)->IsPendingKill())
        {
            OutLocation = Foundation->GetTransform().GetLocation();
            return true;
        }
    }
#endif
    return false;
}

static void CacheBusDropFoundations(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    // 12.41's SetBotMutator (0x19E65F0) works out the bus drop POIs here: each BattleBusTagQueryPOIList entry's
    // ValidPOIVolumeList from CachedValidPOIVolumeLocations by its POIFilterQuery, weighted by distance to the first
    // flight path (0x19C9080 -> 0x19CB690). 11.00 has none of it (the call was CreateServerBotManager's, stripped), and
    // nothing in 11.00 fills either cache, so UFortAthenaAIBotEvaluator_JumpOffBus never got a destination
    // (0x13C35A0 returned false every tick) and no bot left the bus. Epic's own pick without POI places is a random
    // foundation (0x13C35A0's else branch), so the caches get the world's static foundations here, where Epic set up the
    // drop places. CacheBusDropPOIs then gives the POI caches the places among them.
    TArray<ABuildingFoundation*>& Foundations = Manager->GetMember_CachedBuildingFoundations();
    AFortGameModeAthena* const GameMode = Manager->CachedGameMode;
    UClass* const FoundationClass = ABuildingFoundation::StaticClass();
    if (Foundations.Num() > 0 || !GameMode || !FoundationClass)
    {
        return;
    }
    int32_t Skipped = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), FoundationClass))
    {
        ABuildingFoundation* const Foundation = reinterpret_cast<ABuildingFoundation*>(Actor);
        // Dynamic plots (event islands, plots that start disabled) aren't where the map's places are.
        if (!Foundation || Actor->bHidden || Foundation->DynamicFoundationType != static_cast<uint8_t>(EDynamicFoundationType::Static))
        {
            ++Skipped;
            continue;
        }
        Foundations.Add(Foundation);
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s drops its bots at %d of the world's foundations (%d dynamic or hidden left out)"), *Manager->GetName(), Foundations.Num(), Skipped);
#endif
}

#if WITH_SERVER_CODE
static bool IsInsideBox(const FBox& Box, const FVector& Point)
{
    return Point.X >= Box.Min.X && Point.X <= Box.Max.X && Point.Y >= Box.Min.Y && Point.Y <= Box.Max.Y && Point.Z >= Box.Min.Z && Point.Z <= Box.Max.Z;
}
#endif

// The world's POI volumes Core could shape (AFortPoiVolume::GetFallbackBox).
static void GetShapedPOIVolumes(const UFortServerBotManagerAthena* Manager, TArray<AFortPoiVolume*>& OutVolumes)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Manager->CachedGameMode;
    UClass* const VolumeClass = AFortPoiVolume::StaticClass();
    if (!GameMode || !VolumeClass)
    {
        return;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), VolumeClass))
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        if (Volume && Volume->GetShapeBox().IsValid)
        {
            OutVolumes.Add(Volume);
        }
    }
#endif
}

// Whether the build's bus drop setup (Finder::ResolveBusDropPOILocationsLive, 12.00+) will run Entry's
// FindLocationsAroundPOIQuery over Volume: the query is loaded (loaded here) and the volume is placed by its own root
// component (Epic's brush, from the server-assets pak).
static bool CanSampleLocationsAroundPOI(UFortServerBotManagerAthena* Manager, FBattleBusPOI& Entry, AFortPoiVolume* Volume)
{
#if WITH_SERVER_CODE
    // The query's context (UFortQueryContext_BotPOIVolume, 12.10 0x17ABF30) and OnEQSFinished's fallback place are the
    // volume's actor location, the world origin without a root component: the client cook strips it (FortPoiVolume.cpp),
    // the server-assets pak (Apollo_LocationVolumes) keeps Epic's brush as the root.
    if (!Volume || !reinterpret_cast<AActor*>(Volume)->RootComponent || (!FBattleBusPOI::HasFindLocationsAroundPOIQuery() && !UFortServerBotManagerAthena::HasFindLocationsAroundPOIQuery())
        || !Finder::ResolveBusDropPOILocationsLive())
    {
        return false;
    }
    // The build's setup only Gets the soft pointer (12.10 0x1911230). Epic's load of it wasn't found; it most likely went
    // with the manager's volume registration, which is missing too (no write to CachedValidPOIVolumeLocations in 12.10's
    // bot code but the destructor 0x1906620 and EndPlay's reset 0x190FEA0).
    // Loaded here, before the setup runs.
    return (FBattleBusPOI::HasFindLocationsAroundPOIQuery() ? Entry.GetMember_FindLocationsAroundPOIQuery() : Manager->GetMember_FindLocationsAroundPOIQuery()).LoadSynchronous() != nullptr;
#else
    return false;
#endif
}

// The top of what stands at X, Y in Box, where a bot gliding there lands. False with nothing there, or under water: a water
// body doesn't block the trace, which goes on to its bed.
static bool FindDropGround(UFortServerBotManagerAthena* Manager, const FBox& Box, float X, float Y, uint8_t WaterTraceType, FVector& OutGround)
{
#if WITH_SERVER_CODE
    UObject* const World = reinterpret_cast<UObject*>(static_cast<AFortGameModeAthena*>(Manager->CachedGameMode));
    const FVector Top(X, Y, Box.Max.Z);
    const FVector Bottom(X, Y, Box.Min.Z);
    FVector Ground;
    FVector Surface;
    if (!UKismetSystemLibrary::LineTraceSingle(World, Top, Bottom, 0, false, false, Ground)
        || (WaterTraceType != UCollisionProfile::TraceTypeQuery_MAX && UKismetSystemLibrary::LineTraceSingle(World, Top, Bottom, WaterTraceType, false, false, Surface)
            && Surface.Z > Ground.Z + 1.0f))
    {
        return false;
    }
    // Not the hit's own X and Y: its rounding puts a point on Box's edge outside it.
    OutGround = FVector(X, Y, Ground.Z);
    return true;
#else
    return false;
#endif
}

// The places EQS_Phoebe_FindLocationInPOI (every BP_PhoebeManager bus entry's FindLocationsAroundPOIQuery) looks at in
// Box: its SimpleGrid around the volume, kept inside it by its volume test. 13.00+ only, whose manager is the native class
// with the lists Core makes. The query itself can't run there: Epic's server has the island's navmesh as the lists are set
// up (13.00 CachePointsOnNavMesh 0x1E33910 waits for it), Core's isn't there yet, not even a saved one, so the ground under
// each point comes from a trace instead of the query's navmesh projection. All of it takes 70 to 90 ms, once, as the bots
// mutator begins play (13.00, 26 POIs): before the first bot spawns. Where a level brought Epic's own mesh (14.40 with the
// server assets' Apollo_Nav_Gameplay) it is there by now, and only the points on it are kept, as the query's projection
// does: the trace also finds the crowns of Weeping Woods' giant trees, 15 to 19 m up, where Epic's mesh has nothing.
static void AddPOIQueryGridLocations(UFortServerBotManagerAthena* Manager, const FBox& Box, uint8_t WaterTraceType, TArray<FVector>& OutLocations)
{
#if WITH_SERVER_CODE
    if (reinterpret_cast<UObject*>(Manager)->GetClass() != UFortServerBotManagerAthena::StaticClass() || !UEnvQueryGenerator_SimpleGrid::IsAvailable())
    {
        return;
    }
    UEnvQuery* const Query = LoadObject<UEnvQuery>(nullptr, L"/Game/Athena/AI/Phoebe/EQS/EQS_Phoebe_FindLocationInPOI.EQS_Phoebe_FindLocationInPOI", nullptr, LOAD_NoWarn | LOAD_Quiet);
    const TArray<UObject*> Options = Query ? Query->Options : TArray<UObject*>();
    UEnvQueryOption* const Option = Options.Num() > 0 ? Cast<UEnvQueryOption>(Options[0]) : nullptr;
    UEnvQueryGenerator_SimpleGrid* const Grid = Option ? Cast<UEnvQueryGenerator_SimpleGrid>(static_cast<UObject*>(Option->Generator)) : nullptr;
    const float GridSize = Grid ? static_cast<float>(Grid->GridSize.DefaultValue) : 0.0f;
    const float SpaceBetween = Grid ? static_cast<float>(Grid->SpaceBetween.DefaultValue) : 0.0f;
    if (GridSize <= 0.0f || SpaceBetween <= 0.0f)
    {
        return;
    }
    // UEnvQueryGenerator_SimpleGrid::GenerateItems (UE 4.26).
    const int32_t ItemCount = static_cast<int32_t>(GridSize * 2.0f / SpaceBetween) + 1;
    const FVector Center((Box.Min.X + Box.Max.X) * 0.5f, (Box.Min.Y + Box.Max.Y) * 0.5f, 0.0f);
    AFortGameModeAthena* const GameMode = Manager->CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    TArray<FVector> OnGround;
    TArray<FVector> OnNavMesh;
    for (int32_t X = 0; X < ItemCount; ++X)
    {
        for (int32_t Y = 0; Y < ItemCount; ++Y)
        {
            const FVector Point(Center.X - SpaceBetween * (X - ItemCount / 2), Center.Y - SpaceBetween * (Y - ItemCount / 2), 0.0f);
            FVector Ground;
            if (Point.X > Box.Min.X && Point.X < Box.Max.X && Point.Y > Box.Min.Y && Point.Y < Box.Max.Y
                && FindDropGround(Manager, Box, Point.X, Point.Y, WaterTraceType, Ground))
            {
                OnGround.Add(Ground);
                FVector Projected;
                if (ProjectToBotNavMesh(World, Ground, Projected))
                {
                    OnNavMesh.Add(Projected);
                }
            }
        }
    }
    // None on it: no navmesh yet (Core's own is made after the lists), or none in this volume.
    OutLocations.Append(OnNavMesh.Num() > 0 ? OnNavMesh : OnGround);
#endif
}

// The places CacheBusDropPOIs gives a POI volume (its query's grid on 13.00+, else its foundations; at least MinPlaces) as a
// CachedValidPOIVolumeLocations entry. True when the volume has one, already or now. bLeaveToQuery adds the volume
// without places, for the build's own FindLocationsAroundPOIQuery.
static bool CachePOIVolumeLocations(UFortServerBotManagerAthena* Manager, AFortPoiVolume* Volume, bool bLeaveToQuery = false)
{
#if WITH_SERVER_CODE
    // Epic's places come from EQS_Phoebe_FindLocationInPOI (FindLocationsAroundPOIQuery), run when the lists are set up
    // (12.10 0x190EBB0 -> 0x1911230 -> 0x192ED40, only for an entry with no places yet). Where that runs
    // (bLeaveToQuery: CanSampleLocationsAroundPOI) the volume is added without places for it. Elsewhere (11.00-11.50,
    // whose setup is gone or inlined, or a volume without Epic's root) Core takes the world's static foundations inside
    // each volume (CacheBusDropFoundations): ground the island was built on, found in the running world. The pick
    // (0x13BF280) cycles through a volume's places and falls back to the volume's own location once they're used up,
    // which is the world origin for a volume the client cook left without its root, so every volume keeps at least
    // MinPlaces places (its foundations again, a little apart).
    constexpr int32_t MinPlaces = 24;
    TArray<FCachedPOIVolumeLocations>& Cached = Manager->GetMember_CachedValidPOIVolumeLocations();
    for (const FCachedPOIVolumeLocations& Existing : Cached)
    {
        if (Existing.POIVolume == Volume)
        {
            return true;
        }
    }
    // A running query's OnEQSFinished writes through a raw pointer to its entry, so the array must not grow under it.
    for (const FCachedPOIVolumeLocations& Existing : Cached)
    {
        if (Existing.bEQSQueryPending)
        {
            return false;
        }
    }
    const FBox Box = Volume ? Volume->GetShapeBox() : FBox();
    if (!Box.IsValid)
    {
        return false;
    }
    if (bLeaveToQuery)
    {
        FCachedPOIVolumeLocations& Added = Cached[Cached.AddZeroed()];
        Added.POIVolume = Volume;
        return true;
    }
    TArray<FVector> Inside;
    const bool bNativeManager = reinterpret_cast<UObject*>(Manager)->GetClass() == UFortServerBotManagerAthena::StaticClass();
    const uint8_t WaterTraceType = bNativeManager ? AFortAthenaMapInfo::GetWaterTraceType() : UCollisionProfile::TraceTypeQuery_MAX;
    AddPOIQueryGridLocations(Manager, Box, WaterTraceType, Inside);
    const int32_t FromGrid = Inside.Num();
    for (ABuildingFoundation* Foundation : FromGrid >= MinPlaces ? TArray<ABuildingFoundation*>() : Manager->GetMember_CachedBuildingFoundations())
    {
        const FVector Location = Foundation ? reinterpret_cast<AActor*>(Foundation)->GetTransform().GetLocation() : FVector(0.0f, 0.0f, 0.0f);
        FVector Place = Location;
        if (Foundation && IsInsideBox(Box, Location) && (FromGrid == 0 || FindDropGround(Manager, Box, Location.X, Location.Y, WaterTraceType, Place)))
        {
            Inside.Add(Place);
        }
    }
    if (Inside.Num() == 0)
    {
        return false;
    }
    const int32_t Own = Inside.Num();
    for (int32_t Index = 0; Inside.Num() < MinPlaces; ++Index)
    {
        // Kept inside the box: a squad's followers find their leader's volume by the place (0x13BEE80).
        const FVector From = Inside[Index % Own];
        FVector Near(FMath::Clamp(From.X + (FMath::FRand() - 0.5f) * 3000.0f, Box.Min.X, Box.Max.X),
            FMath::Clamp(From.Y + (FMath::FRand() - 0.5f) * 3000.0f, Box.Min.Y, Box.Max.Y), From.Z);
        FVector Ground;
        if (bNativeManager)
        {
            const bool bGround = FindDropGround(Manager, Box, Near.X, Near.Y, WaterTraceType, Ground);
            if (!bGround && Index < MinPlaces * 8)
            {
                continue;
            }
            Near = bGround ? Ground : From;
        }
        Inside.Add(Near);
    }
    // Shuffled: the pick hands out a volume's places in order, and the EQS's came in no particular one.
    for (int32_t Index = Inside.Num() - 1; Index > 0; --Index)
    {
        const int32_t Other = FMath::Min(static_cast<int32_t>(FMath::FRand() * (Index + 1)), Index);
        const FVector Swap = Inside[Index];
        Inside[Index] = Inside[Other];
        Inside[Other] = Swap;
    }
    FCachedPOIVolumeLocations& Added = Cached[Cached.AddZeroed()];
    Added.POIVolume = Volume;
    Added.Locations = Inside;
    Added.NextLocationIndex = 0;
    return true;
#else
    return false;
#endif
}

// Core's own, for a manager without Epic's POI lists. 10.40-12.61 cook BP_PhoebeManager into the client paks and
// ServerBotManagerClass names it; 13.00 (CL-13649278) cooks it server-only: no package in the client paks, and
// Athena_GameMode's ServerBotManagerClass is cooked as null, so the manager is the native class with empty
// BattleBusTagQueryPOIList / SecondaryBattleBusTagQueryPOIList / OnGroundTagQueryPOIList, every bot's evaluator falls
// back to a random foundation and, through the squad's drop marker, every bot of a squad to the first bot's (live 13.00
// Solo 2026-12-21: all 99 at one foundation). Epic's lists aren't in the build, but their data is: each 12.61 entry is
// IsEnabled = 1 x Phoebe_ManagerData row Phoebe.POI.<Name>.IsEnabled with POIFilterQuery ANY(the POI's location tag)
// (Athena.Location.POI.<Name> in the primary list, Athena.Location.UnnamedPOI.<Name> in the secondary one, the on-ground
// list as the primary one), and 13.00 still ships that curve table with its own rows (more POIs, the flooded ones 0).
// So the lists are made from the world's POI volumes whose location tag has a row there, enabled now. The Blueprint paired
// tag and row by hand, so a few names differ: such a tag takes the row its volume is named after, if no tag has that row
// (13.00, 13.20: DurrrBurgerTruck for UnnamedPOI.DurrrBurger, ObstacleCourse for UnnamedPOI.SpyObstacleCourse), and
// HayHillbilly the misspelled row 12.61's own entry pairs it with. The asset paths are BP_PhoebeManager's own references
// (12.61), the only place they were kept.
static void MakePOIListsFromManagerData(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    if (!UFortServerBotManagerAthena::HasBusDropPOIs() || !UFortServerBotManagerAthena::HasOnGroundPOIs() || !UFortServerBotManagerAthena::HasEnabledBusDropPOIs() || !FNavigationPOI::HasIsEnabled()
        || reinterpret_cast<UObject*>(Manager)->GetClass() != UFortServerBotManagerAthena::StaticClass() || !Manager->CachedGameMode)
    {
        return;
    }
    TStructArray<FBattleBusPOI>& Primary = Manager->GetMember_BattleBusTagQueryPOIList();
    TStructArray<FBattleBusPOI>& Secondary = Manager->GetMember_SecondaryBattleBusTagQueryPOIList();
    TStructArray<FNavigationPOI>& OnGround = Manager->GetMember_OnGroundTagQueryPOIList();
    if (Primary.Num() > 0 || Secondary.Num() > 0 || OnGround.Num() > 0)
    {
        return;
    }
    UCurveTable* const ManagerData = LoadObject<UCurveTable>(nullptr, L"/Game/Athena/AI/Phoebe/ManagerData/Phoebe_ManagerData.Phoebe_ManagerData");
    if (!ManagerData)
    {
        UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s has no POI lists (its class ships none) and no Phoebe_ManagerData to make them from, so its bots drop at random foundations"), *Manager->GetName());
        return;
    }
    if (UFortServerBotManagerAthena::HasUseAllBattleBusPOIsSquadRatio() && !static_cast<UCurveTable*>(Manager->GetMember_UseAllBattleBusPOIsSquadRatio().GetMember_Curve().CurveTable))
    {
        FScalableFloat& Ratio = Manager->GetMember_UseAllBattleBusPOIsSquadRatio();
        const FName RatioRow(L"Phoebe.UseAllBattleBusPOIsSquadRatio", FNAME_Find);
        if (!RatioRow.IsNone())
        {
            Ratio.Value = 1.0f;
            Ratio.GetMember_Curve().CurveTable = ManagerData;
            Ratio.GetMember_Curve().RowName = RatioRow;
        }
    }
    UObject* const WeightChance = LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/FloatTables/Phoebe_SelectPOIToJumpChanceByDistance.Phoebe_SelectPOIToJumpChanceByDistance");
    if (UFortServerBotManagerAthena::HasTagQueryWeightChance() && !static_cast<UObject*>(Manager->TagQueryWeightChance))
    {
        Manager->TagQueryWeightChance = WeightChance;
    }
    const FString PrimaryPrefix(L"Athena.Location.POI.");
    const FString SecondaryPrefix(L"Athena.Location.UnnamedPOI.");
    TArray<AFortPoiVolume*> Volumes;
    GetShapedPOIVolumes(Manager, Volumes);
    TArray<FName> UsedRows;
    int32_t Disabled = 0;
    // Whether the table has the row Phoebe.POI.<Name>.IsEnabled; adds the tag's entries where it is enabled.
    // bUnusedRow: only a row no tag has yet.
    const auto AddEntry = [&](const FGameplayTag& Tag, bool bPrimary, const FString& Name, bool bUnusedRow)
    {
        // Only a row the loaded table registered has its name in the name table.
        const FName RowName(*(FString(L"Phoebe.POI.") + Name + L".IsEnabled"), FNAME_Find);
        if (RowName.IsNone() || (bUnusedRow && UsedRows.Contains(RowName)))
        {
            return false;
        }
        TStructArray<FBattleBusPOI>& List = bPrimary ? Primary : Secondary;
        FBattleBusPOI& Entry = List.AddDefaulted();
        FScalableFloat& IsEnabled = Entry.GetMember_IsEnabled();
        IsEnabled.Value = 1.0f;
        IsEnabled.GetMember_Curve().CurveTable = ManagerData;
        IsEnabled.GetMember_Curve().RowName = RowName;
        float Enabled = 0.0f;
        const bool bHasRow = IsEnabled.GetMember_Curve().Eval(0.0f, &Enabled, L"MakePOIListsFromManagerData");
        if (bHasRow)
        {
            UsedRows.Add(RowName);
        }
        if (!bHasRow || Enabled <= 0.0f)
        {
            // A disabled entry is skipped by the build's pick but not by Core's caches (CacheBusDropPOIs), so it is
            // left out.
            List.RemoveAt(List.Num() - 1);
            Disabled += bHasRow ? 1 : 0;
            return bHasRow;
        }
        FGameplayTagContainer Tags{};
        Tags.GameplayTags.Add(Tag);
        Entry.GetMember_POIFilterQuery() = FGameplayTagQuery::MakeQuery_MatchAnyTags(Tags);
        if (FBattleBusPOI::HasTagQueryWeightChance())
        {
            Entry.TagQueryWeightChance = WeightChance;
        }
        if (bPrimary)
        {
            FNavigationPOI& Place = OnGround.AddDefaulted();
            Place.GetMember_IsEnabled().Value = 1.0f;
            Place.GetMember_IsEnabled().GetMember_Curve().CurveTable = ManagerData;
            Place.GetMember_IsEnabled().GetMember_Curve().RowName = RowName;
            Place.GetMember_POIFilterQuery() = FGameplayTagQuery::MakeQuery_MatchAnyTags(Tags);
        }
        return true;
    };
    struct FTagWithoutRow
    {
        FGameplayTag Tag;
        AFortPoiVolume* Volume;
        bool bPrimary;
        FString Leaf;
    };
    TArray<FTagWithoutRow> TagsWithoutRow;
    TArray<FGameplayTag> Seen;
    for (AFortPoiVolume* Volume : Volumes)
    {
        for (const FGameplayTag& Tag : Volume->GetMember_LocationTags().GameplayTags)
        {
            if (Seen.Contains(Tag))
            {
                continue;
            }
            Seen.Add(Tag);
            const FString TagName = Tag.TagName.ToString();
            const bool bPrimary = TagName.Find(*PrimaryPrefix) == 0;
            if (!bPrimary && TagName.Find(*SecondaryPrefix) != 0)
            {
                continue;
            }
            // Athena.Location.POI.SpyBase.HQ -> Phoebe.POI.SpyBaseHQ.IsEnabled (12.61's row for that tag).
            const FString Leaf = TagName.RightChop((bPrimary ? PrimaryPrefix : SecondaryPrefix).Len());
            FString Name;
            for (int32_t Index = 0; Index < Leaf.Len(); ++Index)
            {
                if ((*Leaf)[Index] != L'.')
                {
                    Name.AppendChar((*Leaf)[Index]);
                }
            }
            if (!AddEntry(Tag, bPrimary, Name, false))
            {
                TagsWithoutRow.Add({ Tag, Volume, bPrimary, Name });
            }
        }
    }
    int32_t WithoutRow = 0;
    const FString VolumeNamePrefix(L"Named_");
    for (const FTagWithoutRow& Left : TagsWithoutRow)
    {
        // FortPoiVolume_7_UnNamed_DurrrBurgerTruck.
        const FString VolumeName = Left.Volume->GetName();
        const int32_t NameAt = VolumeName.Find(*VolumeNamePrefix);
        const bool bAdded = (NameAt >= 0 && AddEntry(Left.Tag, Left.bPrimary, VolumeName.RightChop(NameAt + VolumeNamePrefix.Len()), true))
            || (Left.Leaf == L"HayHillbilly" && AddEntry(Left.Tag, Left.bPrimary, FString(L"HayHillibilly"), true));
        WithoutRow += bAdded ? 0 : 1;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's class ships no POI lists (the build cooks BP_PhoebeManager server-only), so they are made from Phoebe_ManagerData's Phoebe.POI rows and the world's POI volumes: %d bus POI entries, %d secondary, %d on-ground (%d POI tags disabled now, %d without a row; jump chance curve %s)"),
        *Manager->GetName(), Primary.Num(), Secondary.Num(), OnGround.Num(), Disabled, WithoutRow, WeightChance ? L"loaded" : L"missing");
#endif
}

// The rest of BP_PhoebeManager's class defaults (12.61 export) that 13.00's native manager lacks and whose data the
// build still ships: the Phoebe_ManagerData rows (Value as the Blueprint set it: 1 where it overrode the native
// default, else the native Value), PhoebeNameDataAsset and Parent_Tree_C (the Blueprint's own references). Same gate as
// MakePOIListsFromManagerData: only the native class (10.40-12.61 make BP_PhoebeManager_C) and only empty members.
// Left out: rows whose native default already gives the Blueprint's value (SupplyDropStatusUpdateRate 5,
// RemoveInvalidChestFromOctreeProbability 0, MovingLoot* 1/1/150, UseRegionalNameList 1, 13.00 ctor 0x1E27720);
// BotItemDataTable (PhoebeItemData isn't in 13.00's paks), and with it UseCustomSupportedItemList, which on without a
// table would make every item unsupported; ConstructionBuildingInfo (13.00 moved it to BP_AISpawnerComp_Construction_Phoebe,
// whose OnSpawned 0x1C969F0 hands it to the bot); the special actor icons (the manager isn't replicated).
static void MakeClassDefaultsFromManagerData(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    UObject* const Object = reinterpret_cast<UObject*>(Manager);
    if (!Manager || Object->GetClass() != UFortServerBotManagerAthena::StaticClass())
    {
        return;
    }
    static TWeakObjectPtr<UFortServerBotManagerAthena> FilledFor;
    if (FilledFor.Get() == Manager)
    {
        return;
    }
    FilledFor = TWeakObjectPtr<UFortServerBotManagerAthena>(Manager);

    struct FManagerDataRow
    {
        FScalableFloat* Member;
        const wchar_t* MemberName;
        const wchar_t* RowName;
        bool bValueOne;
    };
    TArray<FManagerDataRow> Rows;
    if (UFortServerBotManagerAthena::HasThankBusDriverRows())
    {
        Rows.Add({ &Manager->GetMember_ThankBusDriverProbability(), L"ThankBusDriverProbability", L"Phoebe.ThankBusDriverProbability", false });
        Rows.Add({ &Manager->GetMember_ThankBusDriverMinTime(), L"ThankBusDriverMinTime", L"Phoebe.ThankBusDriverMinTime", false });
        Rows.Add({ &Manager->GetMember_ThankBusDriverMaxTime(), L"ThankBusDriverMaxTime", L"Phoebe.ThankBusDriverMaxTime", false });
    }
    if (UFortServerBotManagerAthena::HasMaxNumberOfBotsToSpawnAroundPlayer())
    {
        Rows.Add({ &Manager->GetMember_MaxNumberOfBotsToSpawnAroundPlayer(), L"MaxNumberOfBotsToSpawnAroundPlayer", L"Phoebe.MaxBotsSpawnAroundPlayer", true });
    }
    if (UFortServerBotManagerAthena::HasBotsUniqueIDUseValidAccountID())
    {
        Rows.Add({ &Manager->GetMember_BotsUniqueIDUseValidAccountID(), L"BotsUniqueIDUseValidAccountID", L"Phoebe.BotsUniqueIDUseValidAccountID", true });
    }
    UCurveTable* const ManagerData = Rows.Num() > 0 ? LoadObject<UCurveTable>(nullptr, L"/Game/Athena/AI/Phoebe/ManagerData/Phoebe_ManagerData.Phoebe_ManagerData") : nullptr;
    for (const FManagerDataRow& Row : Rows)
    {
        FScalableFloat& Member = *Row.Member;
        if (static_cast<UCurveTable*>(Member.GetMember_Curve().CurveTable))
        {
            continue;
        }
        // Only a row the loaded table registered has its name in the name table.
        const FName RowName = ManagerData ? FName(Row.RowName, FNAME_Find) : FName();
        const float NativeValue = Member.Value;
        float RowValue = 0.0f;
        if (!RowName.IsNone())
        {
            Member.GetMember_Curve().CurveTable = ManagerData;
            Member.GetMember_Curve().RowName = RowName;
        }
        if (RowName.IsNone() || !Member.GetMember_Curve().Eval(0.0f, &RowValue, L"MakeClassDefaultsFromManagerData"))
        {
            Member.GetMember_Curve().CurveTable = nullptr;
            Member.GetMember_Curve().RowName = FName();
            UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s's class ships no %s (the build cooks BP_PhoebeManager server-only) and %s has no row %s, so it stays %g"),
                *Manager->GetName(), Row.MemberName, ManagerData ? *ManagerData->GetName() : L"no Phoebe_ManagerData", Row.RowName, NativeValue);
            continue;
        }
        if (Row.bValueOne)
        {
            Member.Value = 1.0f;
        }
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's class ships no %s (the build cooks BP_PhoebeManager server-only), so it is %g x %s's row %s = %g (native %g)"),
            *Manager->GetName(), Row.MemberName, Member.Value, *ManagerData->GetName(), Row.RowName, Member.GetValueAtLevel(0.0f), NativeValue);
    }

    if (UFortServerBotManagerAthena::HasBotNameDataAsset() && Manager->BotNameDataAsset.ToStringReference().IsNull())
    {
        static UClass* const NameDataClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAthenaAIBotNameDataAsset");
        UObject* const NameData = LoadObject<UObject>(nullptr, L"/Game/Athena/AI/Phoebe/Names/PhoebeNameDataAsset.PhoebeNameDataAsset");
        if (NameData && NameDataClass && NameData->IsA(NameDataClass))
        {
            Manager->BotNameDataAsset.SetPath(NameData->GetPathName());
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's class ships no BotNameDataAsset (the build cooks BP_PhoebeManager server-only), so it is %s (1 asset, the Blueprint's reference)"),
                *Manager->GetName(), *NameData->GetPathName());
        }
        else
        {
            UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s's class ships no BotNameDataAsset and the build has no PhoebeNameDataAsset to give it, so its bots take Core's baked names"),
                *Manager->GetName());
        }
    }

    if (UFortServerBotManagerAthena::HasHarvestableActorClassList() && Manager->GetMember_HarvestableActorClassList().Num() == 0)
    {
        UClass* const Tree = LoadObject<UClass>(nullptr, L"/Game/Building/ActorBlueprints/Prop/Parent_Tree.Parent_Tree_C");
        if (Tree)
        {
            Manager->GetMember_HarvestableActorClassList().Add(Tree);
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's class ships no HarvestableActorClassList (the build cooks BP_PhoebeManager server-only), so it is the Blueprint's %s (%d class)"),
                *Manager->GetName(), *Tree->GetName(), Manager->GetMember_HarvestableActorClassList().Num());
        }
        else
        {
            UE_LOG(LogAthenaBots, Error, TEXT("Battle Royale bots: %s's class ships no HarvestableActorClassList and the build has no Parent_Tree_C to give it"), *Manager->GetName());
        }
    }
#endif
}

// 12.41's SetBotMutator (CL-12905909 0x19E65F0 -> 0x19C9080/0x19C9230) fills each BattleBusTagQueryPOIList /
// SecondaryBattleBusTagQueryPOIList entry's ValidPOIVolumeList with the world's AFortPoiVolumes its POIFilterQuery
// matches, and CachedValidPOIVolumeLocations with those volumes and the places its FindLocationsAroundPOIQuery EQS
// finds in them. 11.00 lost the call with CreateServerBotManager. Without them the bot's own drop marker
// (0x10A7F00, placed by the first pick) sends every later pick, and the free fall's, through the leader's marker
// (0x109AD20 -> 0x13BEE80), which finds no cached volume and leaves the destination at FLT_MAX.
static void CacheBusDropPOIs(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    TArray<FCachedPOIVolumeLocations>& Cached = Manager->GetMember_CachedValidPOIVolumeLocations();
    if (!UFortServerBotManagerAthena::HasBusDropPOIs() || Cached.Num() > 0 || !Manager->CachedGameMode)
    {
        return;
    }
    TArray<AFortPoiVolume*> Volumes;
    GetShapedPOIVolumes(Manager, Volumes);
    int32_t Entries = 0;
    int32_t EntriesWithVolumes = 0;
    TStructArray<FBattleBusPOI>* const Lists[] = { &Manager->GetMember_BattleBusTagQueryPOIList(), &Manager->GetMember_SecondaryBattleBusTagQueryPOIList() };
    for (TStructArray<FBattleBusPOI>* List : Lists)
    {
        for (int32_t EntryIndex = 0; EntryIndex < List->Num(); ++EntryIndex)
        {
            FBattleBusPOI& Entry = (*List)[EntryIndex];
            TArray<AFortPoiVolume*>& Valid = Entry.GetMember_ValidPOIVolumeList();
            const FGameplayTagQuery& Query = Entry.GetMember_POIFilterQuery();
            ++Entries;
            Valid.Reset();
            for (AFortPoiVolume* Volume : Volumes)
            {
                if (!Query.Matches(Volume->GetMember_LocationTags()))
                {
                    continue;
                }
                const bool bLeaveToQuery = CanSampleLocationsAroundPOI(Manager, Entry, Volume);
                if (CachePOIVolumeLocations(Manager, Volume, bLeaveToQuery))
                {
                    Valid.Add(Volume);
                }
            }
            EntriesWithVolumes += Valid.Num() > 0 ? 1 : 0;
        }
    }
    int32_t Places = 0;
    int32_t Unplaced = 0;
    for (const FCachedPOIVolumeLocations& Entry : Cached)
    {
        Places += Entry.Locations.Num();
        Unplaced += Entry.Locations.Num() == 0 ? 1 : 0;
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s drops its bots at %d of %d bus POI entries (%d POI volumes, %d places from their query grid or foundations, %d volumes left to the build's FindLocationsAroundPOIQuery)"),
        *Manager->GetName(), EntriesWithVolumes, Entries, Cached.Num(), Places, Unplaced);
#endif
}

// OnGroundTagQueryPOIList's ValidPOIVolumeList (Core's name and best guess; 21.40's CacheValidPOIVolumes and
// CacheMovingOnGroundPOILocations split the job differently. No 11.00 code fills it, and its setup most likely went
// with CreateServerBotManager, as the bus lists' did, CacheBusDropPOIs). Each entry's empty list gets the shaped
// volumes its POIFilterQuery matches, given their box as actor bounds (AFortPoiVolume::RestoreActorBounds, the
// pick's distance) and cached places (the pick's destination, 0x13BF280). Run before any bot's SelectNextPOI
// evaluator copies the list (SetBotMutator, RefillBusDropCaches). Without it the pick found no volume (0x1234840,
// POINavigation Failed): bots never left their landing spot for another named location.
static void CacheOnGroundPOIs(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    if (!UFortServerBotManagerAthena::HasOnGroundPOIs() || !Manager->CachedGameMode)
    {
        return;
    }
    // AFortAthenaMutator_Bots::EndPlay (0x13BB9A0) empties CachedValidPOIVolumeLocations but not this list, so a refill
    // gives the volumes already listed their places again.
    TStructArray<FNavigationPOI>& List = Manager->GetMember_OnGroundTagQueryPOIList();
    TArray<AFortPoiVolume*> Volumes;
    int32_t EntriesWithVolumes = 0;
    int32_t Filled = 0;
    int32_t Unplaced = 0;
    for (int32_t EntryIndex = 0; EntryIndex < List.Num(); ++EntryIndex)
    {
        FNavigationPOI& Entry = List[EntryIndex];
        TArray<AFortPoiVolume*>& Valid = Entry.GetMember_ValidPOIVolumeList();
        if (Valid.Num() > 0)
        {
            for (AFortPoiVolume* Volume : Valid)
            {
                CachePOIVolumeLocations(Manager, Volume);
            }
            ++EntriesWithVolumes;
            continue;
        }
        if (Volumes.Num() == 0)
        {
            GetShapedPOIVolumes(Manager, Volumes);
        }
        // The pick tests each entry's IsEnabled itself, so disabled entries are filled too. A volume whose actor bounds
        // stay at the origin is left out: every bot would pick the same one, whatever its distance.
        const FGameplayTagQuery& Query = Entry.GetMember_POIFilterQuery();
        for (AFortPoiVolume* Volume : Volumes)
        {
            if (!Query.Matches(Volume->GetMember_LocationTags()))
            {
                continue;
            }
            if (Volume->RestoreActorBounds() && CachePOIVolumeLocations(Manager, Volume))
            {
                Valid.Add(Volume);
            }
            else
            {
                ++Unplaced;
            }
        }
        Filled += Valid.Num() > 0 ? 1 : 0;
        EntriesWithVolumes += Valid.Num() > 0 ? 1 : 0;
    }
    if (Filled > 0 || Unplaced > 0 || List.Num() == 0)
    {
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s: %d of %d on-ground POI entries have volumes (%d filled now; %d matching volumes left out without actor bounds or foundations; %d POI volumes cached)"),
            *Manager->GetName(), EntriesWithVolumes, List.Num(), Filled, Unplaced, Manager->GetMember_CachedValidPOIVolumeLocations().Num());
    }
#endif
}

void UFortServerBotManagerAthena::RefillBusDropCaches()
{
#if WITH_SERVER_CODE
    if (HasBusDropCaches() && FCoreAthenaBotManager::HasNativePlayerBots())
    {
        CacheBusDropFoundations(this);
        MakePOIListsFromManagerData(this);
        CacheBusDropPOIs(this);
        CacheOnGroundPOIs(this);
    }
#endif
}

void UFortServerBotManagerAthena::KeepBusDropCachesInSafeZone()
{
#if WITH_SERVER_CODE
    // Core's own, no Epic counterpart: Epic's bots never flew a bAircraftDropOnlyWithinSafeZone playlist (Arsenal had no
    // Phoebe). 12.00's only reader of the flag (UFortPlaylistAthena +0x60B) is the aircraft's flight path setup
    // (0x...902F5DA0, cmp at 0x...902F65C2); no bot code reads it, and 12.41's SetBotMutator only weights its bus POIs by
    // the flight path. The JumpOffBus evaluator's pick (CL-11556442
    // 0x...9043FBF0) takes a ValidPOIVolumeList volume's next cached place (0x...90439BC0; the volume's own location once
    // the places are used up), else a random CachedBuildingFoundations entry while no volume is cached. The caches are
    // filled before the circle is set (SetBotMutator), so on Arsenal they held the whole island: bots dove up to 1900 m
    // outside the 150 m circle, and after each respawn glided back towards that spot through the storm (#1026). Run as
    // the bots board, once the circle is there: places outside it are dropped, a volume with none inside leaves the bus
    // lists, and the places left are padded inside the circle so the volume's own location is never handed out.
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    if (!HasBusDropCaches() || !GetBusDropZone(this, ZoneCenter, ZoneRadius))
    {
        return;
    }
    const auto IsInside = [&ZoneCenter, ZoneRadius](const FVector& Location)
    {
        const float DX = Location.X - ZoneCenter.X;
        const float DY = Location.Y - ZoneCenter.Y;
        return DX * DX + DY * DY <= ZoneRadius * ZoneRadius;
    };

    TArray<ABuildingFoundation*>& Foundations = GetMember_CachedBuildingFoundations();
    TArray<ABuildingFoundation*> FoundationsInside;
    for (ABuildingFoundation* Foundation : Foundations)
    {
        if (Foundation && IsInside(reinterpret_cast<AActor*>(Foundation)->GetTransform().GetLocation()))
        {
            FoundationsInside.Add(Foundation);
        }
    }
    const int32_t FoundationsBefore = Foundations.Num();
    if (FoundationsInside.Num() > 0)
    {
        Foundations = FoundationsInside;
    }

    constexpr int32_t MinPlaces = 24;
    TArray<FCachedPOIVolumeLocations>& Cached = GetMember_CachedValidPOIVolumeLocations();
    TArray<AFortPoiVolume*> Outside;
    int32_t VolumesInside = 0;
    for (FCachedPOIVolumeLocations& Entry : Cached)
    {
        TArray<FVector> Inside;
        for (const FVector& Location : Entry.Locations)
        {
            if (IsInside(Location))
            {
                Inside.Add(Location);
            }
        }
        if (Inside.Num() == 0)
        {
            Outside.Add(Entry.POIVolume);
            continue;
        }
        ++VolumesInside;
        const int32_t Own = Inside.Num();
        for (int32_t Index = 0; Inside.Num() < MinPlaces; ++Index)
        {
            const FVector From = Inside[Index % Own];
            FVector Place(From.X + (FMath::FRand() - 0.5f) * 3000.0f, From.Y + (FMath::FRand() - 0.5f) * 3000.0f, From.Z);
            Inside.Add(IsInside(Place) ? Place : From);
        }
        Entry.Locations = Inside;
        Entry.NextLocationIndex = 0;
    }

    int32_t EntriesWithVolumes = 0;
    if (HasBusDropPOIs())
    {
        TStructArray<FBattleBusPOI>* const Lists[] = { &GetMember_BattleBusTagQueryPOIList(), &GetMember_SecondaryBattleBusTagQueryPOIList() };
        for (TStructArray<FBattleBusPOI>* List : Lists)
        {
            for (int32_t EntryIndex = 0; EntryIndex < List->Num(); ++EntryIndex)
            {
                TArray<AFortPoiVolume*>& Valid = (*List)[EntryIndex].GetMember_ValidPOIVolumeList();
                Valid.RemoveAll([&Outside](AFortPoiVolume* Volume) { return Outside.Contains(Volume); });
                EntriesWithVolumes += Valid.Num() > 0 ? 1 : 0;
            }
        }
    }
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s keeps the bus drop inside the safe zone (center (%.0f, %.0f), radius %.0f): %d of %d POI volumes have places in it, %d bus POI entries keep volumes, %d of %d foundations%s"),
        *GetName(), ZoneCenter.X, ZoneCenter.Y, ZoneRadius, VolumesInside, Cached.Num(), EntriesWithVolumes, FoundationsInside.Num(), FoundationsBefore,
        FoundationsInside.Num() > 0 ? L"" : L" (none inside: all kept)");
#endif
}

bool UFortServerBotManagerAthena::PickBusDropSpot(FVector& OutLocation, FString& OutSource)
{
#if WITH_SERVER_CODE
    if (!HasBusDropCaches())
    {
        OutSource = L"no bus drop caches in this build";
        return false;
    }
    TArray<FCachedPOIVolumeLocations>& Cached = GetMember_CachedValidPOIVolumeLocations();
    if (Cached.Num() == 0 && GetMember_CachedBuildingFoundations().Num() == 0)
    {
        RefillBusDropCaches();
    }
    FVector ZoneCenter;
    float ZoneRadius = 0.0f;
    const bool bInZone = GetBusDropZone(this, ZoneCenter, ZoneRadius);
    if (Cached.Num() > 0 && bInZone)
    {
        // Only a place inside the circle; else the foundations' pick below, which keeps to it too.
        TArray<FVector> Inside;
        for (int32_t Index = 0; Index < Cached.Num(); ++Index)
        {
            for (int32_t Place = 0; Cached[Index].POIVolume && Place < Cached[Index].Locations.Num(); ++Place)
            {
                const FVector& Location = Cached[Index].Locations[Place];
                const float DX = Location.X - ZoneCenter.X;
                const float DY = Location.Y - ZoneCenter.Y;
                if (DX * DX + DY * DY <= ZoneRadius * ZoneRadius)
                {
                    Inside.Add(Location);
                }
            }
        }
        if (Inside.Num() > 0)
        {
            OutLocation = Inside[FMath::Min(static_cast<int32_t>(FMath::FRand() * Inside.Num()), Inside.Num() - 1)];
            OutSource = L"a POI place inside the safe zone";
            return true;
        }
    }
    else if (Cached.Num() > 0)
    {
        FCachedPOIVolumeLocations& Entry = Cached[FMath::Min(static_cast<int32_t>(FMath::FRand() * Cached.Num()), Cached.Num() - 1)];
        if (Entry.POIVolume && Entry.Locations.Num() > 0)
        {
            OutLocation = Entry.Locations[FMath::Min(static_cast<int32_t>(FMath::FRand() * Entry.Locations.Num()), Entry.Locations.Num() - 1)];
            OutSource = L"a place in " + reinterpret_cast<UObject*>(Entry.POIVolume)->GetName();
            return true;
        }
    }
    if (PickBusDropFoundation(this, OutLocation))
    {
        OutSource = bInZone ? L"a foundation (the playlist drops inside the safe zone)" : L"a foundation";
        return true;
    }
    OutSource = L"no cached POI place and no foundation left";
#endif
    return false;
}

FString UFortServerBotManagerAthena::DescribeBusDropCaches()
{
#if WITH_SERVER_CODE
    if (!HasBusDropCaches())
    {
        return L"no bus drop caches";
    }
    int32_t Entries = 0;
    if (HasBusDropPOIs())
    {
        TStructArray<FBattleBusPOI>& List = GetMember_BattleBusTagQueryPOIList();
        for (int32_t Index = 0; Index < List.Num(); ++Index)
        {
            Entries += List[Index].GetMember_ValidPOIVolumeList().Num() > 0 ? 1 : 0;
        }
    }
    return FString::Printf(L"%d POI volumes cached, %d bus POI entries with volumes, %d foundations left", GetMember_CachedValidPOIVolumeLocations().Num(), Entries,
        GetMember_CachedBuildingFoundations().Num());
#else
    return FString();
#endif
}

bool UFortServerBotManagerAthena::AddLootActor(AActor* LootActor, uint8_t EntryType)
{
#if WITH_SERVER_CODE
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_LootOctreeOffset;
    if (!Natives::FAILootOctree_AddLootActor || Offset <= 0 || !LootActor)
    {
        return false;
    }
    Natives::FAILootOctree_AddLootActor(reinterpret_cast<uint8_t*>(this) + Offset, LootActor, EntryType, 0);
    return true;
#else
    return false;
#endif
}

bool UFortServerBotManagerAthena::RemoveLootActor(AActor* LootActor)
{
#if WITH_SERVER_CODE
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_LootOctreeOffset;
    if (!Natives::FAILootOctree_RemoveLootActor || Offset <= 0 || !LootActor || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return false;
    }
    Natives::FAILootOctree_RemoveLootActor(reinterpret_cast<uint8_t*>(this) + Offset, LootActor);
    static int32_t Logged = 0;
    if (Logged < 3)
    {
        ++Logged;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s leaves %s's loot octree (%s)"), *reinterpret_cast<UObject*>(LootActor)->GetName(), *GetName(),
            reinterpret_cast<UObject*>(LootActor)->IsA(ABuildingContainer::StaticClass()) ? L"searched, killed or gone" : L"destroyed or moved");
    }
    return true;
#else
    return false;
#endif
}

// Core's OnLootActorDestroyed native (execOnLootActorDestroyed) once added to the manager's class: Core's hook data, not a
// member of Epic's class.
static UFunction* LootActorDestroyedFunction = nullptr;

static void BindLootActorDestroyed(UFortServerBotManagerAthena* Manager, AActor* LootActor)
{
#if WITH_SERVER_CODE
    if (!Natives::FAILootOctree_RemoveLootActor || !AActor::HasOnDestroyed() || !LootActor)
    {
        return;
    }
    if (!LootActorDestroyedFunction)
    {
        static bool bTried = false;
        if (bTried)
        {
            return;
        }
        bTried = true;
        // The broadcast calls each bound UFunction through ProcessEvent: Core's native goes on the manager's class, bound
        // with the manager, with OnDestroyed's signature.
        const UFunction* Signature = AActor::StaticClass()->FindDelegateSignature(L"OnDestroyed");
        LootActorDestroyedFunction = Signature ? UFortServerBotManagerAthena::StaticClass()->AddNativeFunction(L"OnLootActorDestroyed", &UFortServerBotManagerAthena::execOnLootActorDestroyed, Signature) : nullptr;
        if (!LootActorDestroyedFunction)
        {
            UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: the loot octree can't hear its pickups' OnDestroyed, so taken pickups stay in it"));
            return;
        }
    }
    LootActor->OnDestroyed.AddUniqueDynamic(reinterpret_cast<UObject*>(Manager), LootActorDestroyedFunction->GetFName());
#endif
}

DEFINE_FUNCTION(UFortServerBotManagerAthena::execOnLootActorDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortServerBotManagerAthena* const Manager = static_cast<UFortServerBotManagerAthena*>(Context);
    RemoveCachedSupplyDrop(Manager, DestroyedActor);
    Manager->RemoveLootActor(DestroyedActor);
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
// ELootElementType (11.00): Pickup 0, Chest 1, SupplyDrop 2.
static constexpr uint8_t LootElementPickup = 0;
static constexpr uint8_t LootElementChest = 1;

// The manager whose octree new pickups go in (one per match) and the world its handler is bound to.
static TWeakObjectPtr<UFortServerBotManagerAthena> LootOctreeManager;
static TWeakObjectPtr<UWorld> LootOctreeWorld;

// A container a player searches for loot: a chest, an ammo box or a llama, by its tier group (the floor loot's
// containers spawn pickups and are never searched).
static bool IsSearchedForLoot(ABuildingContainer* Container)
{
    if (!Container || Container->IsPendingKill() || Container->bDestroyed)
    {
        return false;
    }
    const FString Group = static_cast<FName>(Container->SearchLootTierGroup).ToString();
    return !Group.Contains(TEXT("FloorLoot"), ESearchCase::CaseSensitive)
        && (Group.Contains(TEXT("Treasure"), ESearchCase::CaseSensitive) || Group.Contains(TEXT("Ammo"), ESearchCase::CaseSensitive) || Group.Contains(TEXT("Llama"), ESearchCase::CaseSensitive));
}
#endif

// 11.00 adds only supply drops to the octree (UpdateSupplyDropStatus, CL-9562734 0x13D3E60, is AddLootActor's only
// caller in 11.00 and 12.41), so UFortAthenaAIBotEvaluator_Loot's gather (0x123C800, the octree alone) found no chest,
// ammo box or pickup and no bot ever looted. Epic's registration is compiled out (21.40 does it in
// UAthenaAIServiceLoot, whose OnStart and MovingLoots track the world's loot). Core's name and best guess at Epic's
// site: as the manager takes its bot mutator (SetBotMutator, where 12.41 sets up the bots' map data) or starts without
// one (AFortGameModeAthena's MakeServerBotManager), the world's
// searchable containers (a Treasure, Ammo or Llama SearchLootTierGroup, not floor loot) and pickups, and every pickup
// spawned after (UWorld::OnActorSpawned: floor loot, chest loot, drops).
static void PopulateLootOctree(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Manager->CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    if (!World || !Natives::FAILootOctree_AddLootActor || Natives::UFortServerBotManagerAthena_LootOctreeOffset <= 0)
    {
        return;
    }
    int32_t Containers = 0;
    int32_t Pickups = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), ABuildingContainer::StaticClass()))
    {
        if (IsSearchedForLoot(reinterpret_cast<ABuildingContainer*>(Actor)) && Manager->AddLootActor(Actor, LootElementChest))
        {
            ++Containers;
        }
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), AFortPickup::StaticClass()))
    {
        if (Actor && !Actor->IsPendingKill() && Manager->AddLootActor(Actor, LootElementPickup))
        {
            BindLootActorDestroyed(Manager, Actor);
            ++Pickups;
        }
    }
    BindLootActorSpawned(Manager, World);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s's loot octree has the world's %d chests, ammo boxes and llamas and %d pickups; new pickups join it as they spawn"), *Manager->GetName(), Containers, Pickups);
#endif
}

// Binds OnLootActorSpawned to the world's actor spawns once per world, for this manager.
static void BindLootActorSpawned(UFortServerBotManagerAthena* Manager, UWorld* World)
{
#if WITH_SERVER_CODE
    LootOctreeManager = TWeakObjectPtr<UFortServerBotManagerAthena>(Manager);
    if (World && LootOctreeWorld.Get() != World)
    {
        LootOctreeWorld = TWeakObjectPtr<UWorld>(World);
        World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor) { UFortServerBotManagerAthena::OnLootActorSpawned(Actor); }));
    }
#endif
}

// The manager's own OnGamePhaseStepChanged on the game state's GamePhaseStepChanged, as 21.40's
// UAthenaAIServiceLoot::OnPlaylistLoaded binds it (inline there, after LookForExistingLootActors). AddUnique: the
// services start again for a manager whose mutator is set twice. The handler only keeps a time (11.21 0x148EA20 and
// 12.40 alike; 10.40's manager has none), so a build whose own bind came back would at worst keep it twice.
static void BindGamePhaseStepChanged(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    UFunction* const OnGamePhaseStepChanged = UFortServerBotManagerAthena::FindStaticFunction_OnGamePhaseStepChanged();
    AFortGameStateAthena* const GameState = UFortServerBotManagerAthena::HasCachedGameState() ? static_cast<AFortGameStateAthena*>(Manager->CachedGameState) : nullptr;
    if (!OnGamePhaseStepChanged || !GameState || !AFortGameStateAthena::HasGamePhaseStep())
    {
        return;
    }
    FMulticastScriptDelegate& GamePhaseStepChanged = GameState->GamePhaseStepChanged;
    GamePhaseStepChanged.AddUniqueDynamic(Manager, OnGamePhaseStepChanged->GetFName());
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s hears the game state's GamePhaseStepChanged (the build's own OnGamePhaseStepChanged keeps the bus's launch time)"), *Manager->GetName());
#endif
}

void UFortServerBotManagerAthena::OnLootActorSpawned(AActor* Actor)
{
#if WITH_SERVER_CODE
    UFortServerBotManagerAthena* const Manager = LootOctreeManager.Get();
    if (!Manager || !Actor)
    {
        return;
    }
    UClass* const SupplyDropClass = AFortAthenaSupplyDrop::StaticClass();
    if (reinterpret_cast<UObject*>(Actor)->IsA(AFortPickup::StaticClass()))
    {
        if (Manager->AddLootActor(Actor, LootElementPickup))
        {
            BindLootActorDestroyed(Manager, Actor);
            UpdateLastNewPickupLootTime(Manager);
        }
    }
    else if (SupplyDropClass && reinterpret_cast<UObject*>(Actor)->IsA(SupplyDropClass))
    {
        AddCachedSupplyDrop(Manager, Actor);
    }
#endif
}

// LastNewPickupLootTime (21.40's UAthenaAIServiceLoot member; 11.00 keeps it unreflected on the manager at
// Natives::UFortServerBotManagerAthena_LastNewPickupLootTimeOffset, +0xD70) = the world's time. Nothing in 11.00
// writes it: Epic's writer went with the pickups' octree registration. UFortAthenaAIBotEvaluator_Loot's
// interaction-status observer (CL-9562734 0x1244460), on a searched chest or supply drop, keeps the value and waits
// without picking a new target; its update (slot 73, 0x1248B60) rescans as soon as the value passes the kept one. With
// it never written the bot left the chest's drops behind until its time or distance rescan, by then elsewhere.
static void UpdateLastNewPickupLootTime(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    const ptrdiff_t Offset = Natives::UFortServerBotManagerAthena_LastNewPickupLootTimeOffset;
    AFortGameModeAthena* const GameMode = Manager->CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    if (Offset <= 0 || !World)
    {
        return;
    }
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(Manager) + Offset) = World->GetTimeSeconds();
#endif
}

void UFortServerBotManagerAthena::OnPickupTossEnded(AActor* Pickup)
{
#if WITH_SERVER_CODE
    UFortServerBotManagerAthena* const Manager = LootOctreeManager.Get();
    if (!Manager || !Pickup || Pickup->IsPendingKill() || !Natives::FAILootOctree_RemoveLootActor)
    {
        return;
    }
    // AddLootActor adds nothing for an actor already in, so the element is taken out and put back where the pickup lies.
    Manager->RemoveLootActor(Pickup);
    if (Manager->AddLootActor(Pickup, LootElementPickup))
    {
        UpdateLastNewPickupLootTime(Manager);
        static int32_t Logged = 0;
        if (Logged < 3)
        {
            ++Logged;
            UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s came to rest and is new loot in %s's octree"), *reinterpret_cast<UObject*>(Pickup)->GetName(), *Manager->GetName());
        }
    }
#endif
}

void UFortServerBotManagerAthena::BuildSupportedItemList()
{
#if WITH_SERVER_CODE
    if (!HasSupportedItemTags())
    {
        return;
    }
    FGameplayTagContainer& Supported = GetMember_SupportedItemTags();
    const int32_t Before = Supported.Num();
    UDataTable* const Table = BotItemDataTable;
    UScriptStruct* const RowStruct = Table ? Table->RowStruct : nullptr;
    int32_t Rows = 0;
    if (RowStruct && RowStruct->IsChildOf(FFortBotItemDataTableRow::StaticStruct()))
    {
        for (auto& Pair : Table->GetRowMap())
        {
            const FFortBotItemDataTableRow* const Row = reinterpret_cast<const FFortBotItemDataTableRow*>(Pair.Value);
            ++Rows;
            if (Row && Row->GetMember_bIsSupported())
            {
                Supported.AddTag(Row->GetMember_Tag());
            }
        }
    }
    if (Before == 0)
    {
        // 13.00's native manager (MakeClassDefaultsFromManagerData): BP_PhoebeManager's PhoebeItemData isn't in the paks.
        const bool bNativeClass = GetClass() == StaticClass();
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s supports %d item tags from %s (%d rows; UseCustomSupportedItemList %g)%s"), *GetName(), Supported.Num(),
            Table ? *Table->GetName() : L"no BotItemDataTable", Rows, GetMember_UseCustomSupportedItemList().GetValueAtLevel(0.0f),
            !Table && bNativeClass ? L": the build ships no PhoebeItemData (BP_PhoebeManager is cooked server-only), so both stay empty and the bots may take any item" : L"");
    }
#endif
}

#if WITH_SERVER_CODE
// 21.40's UAthenaAIServiceLoot::UpdateSupplyDropTimer; 11.00's manager reflects no handle for it. One timer for the
// match's manager: arming it for a new manager replaces the old one.
static FTimerHandle SupplyDropStatusTimer;
static TWeakObjectPtr<UFortServerBotManagerAthena> SupplyDropStatusManager;
#endif

// Core's best guess at Epic's site for UpdateSupplyDropStatus's timer (SetBotMutator, where 12.41 sets up the bots'
// map data): the world's supply drops join CachedSupplyDrops, later ones as they spawn (OnLootActorSpawned), and a
// looping FTimerManager timer at SupplyDropStatusUpdateRate runs UpdateSupplyDropStatus.
static void StartSupplyDropStatusUpdates(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = Manager->CachedGameMode;
    UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr;
    UClass* const SupplyDropClass = AFortAthenaSupplyDrop::StaticClass();
    if (!World || !SupplyDropClass || !UFortServerBotManagerAthena::HasSupplyDropStatus())
    {
        return;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(GameMode), SupplyDropClass))
    {
        AddCachedSupplyDrop(Manager, Actor);
    }
    BindLootActorSpawned(Manager, World);
    if (SupplyDropStatusManager.Get() == Manager && SupplyDropStatusTimer.IsValid())
    {
        return;
    }
    const float Rate = Manager->GetMember_SupplyDropStatusUpdateRate().GetValueAtLevel(0.0f);
    if (Rate <= 0.0f)
    {
        UE_LOG(LogAthenaBots, Warning, TEXT("Battle Royale bots: %s's SupplyDropStatusUpdateRate is %g, so supply drops never join its loot octree"), *Manager->GetName(), Rate);
        return;
    }
    SupplyDropStatusManager = TWeakObjectPtr<UFortServerBotManagerAthena>(Manager);
    World->GetTimerManager().SetTimer(SupplyDropStatusTimer, FTimerDelegate::CreateUObject(Manager, &UFortServerBotManagerAthena::UpdateSupplyDropStatus), Rate, true);
    UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %s runs UpdateSupplyDropStatus every %g s (%d supply drops in the world)"), *Manager->GetName(), Rate, Manager->GetMember_CachedSupplyDrops().Num());
#endif
}

void UFortServerBotManagerAthena::UpdateSupplyDropStatus()
{
#if WITH_SERVER_CODE
    UFunction* const Function = FindStaticFunction_UpdateSupplyDropStatus();
    if (!Function || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    ProcessEvent(Function, nullptr);
    static bool bLogged = false;
    if (bLogged)
    {
        return;
    }
    const TStructArray<FCachedSupplyDrop>& Drops = GetMember_CachedSupplyDrops();
    int32_t InOctree = 0;
    for (int32_t Index = 0; Index < Drops.Num(); ++Index)
    {
        InOctree += Drops[Index].GetMember_bInOctree() ? 1 : 0;
    }
    if (InOctree > 0)
    {
        bLogged = true;
        UE_LOG(LogAthenaBots, Log, TEXT("Battle Royale bots: %d of %d supply drops are in %s's loot octree"), InOctree, Drops.Num(), *GetName());
    }
#endif
}

// A CachedSupplyDrops entry {SupplyDrop, not in the octree, where it is now}, once per supply drop. A destroyed
// (opened) one leaves the list and the octree through BindLootActorDestroyed (where the octree's remove was found;
// otherwise GC clears the entry's pointer, which UpdateSupplyDropStatus skips).
static void AddCachedSupplyDrop(UFortServerBotManagerAthena* Manager, AActor* SupplyDrop)
{
#if WITH_SERVER_CODE
    if (!SupplyDrop || reinterpret_cast<UObject*>(SupplyDrop)->IsPendingKill() || !UFortServerBotManagerAthena::HasSupplyDropStatus())
    {
        return;
    }
    TStructArray<FCachedSupplyDrop>& Drops = Manager->GetMember_CachedSupplyDrops();
    for (int32_t Index = 0; Index < Drops.Num(); ++Index)
    {
        if (reinterpret_cast<AActor*>(Drops[Index].GetMember_SupplyDrop()) == SupplyDrop)
        {
            return;
        }
    }
    FCachedSupplyDrop& Added = Drops.AddDefaulted();
    Added.SetMember_SupplyDrop(reinterpret_cast<AFortAthenaSupplyDrop*>(SupplyDrop));
    Added.SetMember_bInOctree(false);
    Added.SetMember_LastLocation(SupplyDrop->GetTransform().GetLocation());
    BindLootActorDestroyed(Manager, SupplyDrop);
#endif
}

static void RemoveCachedSupplyDrop(UFortServerBotManagerAthena* Manager, AActor* SupplyDrop)
{
#if WITH_SERVER_CODE
    if (!SupplyDrop || !UFortServerBotManagerAthena::HasSupplyDropStatus())
    {
        return;
    }
    TStructArray<FCachedSupplyDrop>& Drops = Manager->GetMember_CachedSupplyDrops();
    for (int32_t Index = Drops.Num() - 1; Index >= 0; --Index)
    {
        if (reinterpret_cast<AActor*>(Drops[Index].GetMember_SupplyDrop()) == SupplyDrop)
        {
            Drops.RemoveAt(Index);
        }
    }
#endif
}

UFortServerBotManagerAthena* UFortServerBotManagerAthena::GetServerBotManager(const UObject* WorldContextObject)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = WorldContextObject && FCoreAthenaBotManager::HasNativePlayerBots() ? AFortGameModeAthena::GetCurrent(WorldContextObject) : nullptr;
    UObject* const Manager = GameMode ? GameMode->GetServerBotManager() : nullptr;
    return Manager && StaticClass() && Manager->IsA(StaticClass()) ? reinterpret_cast<UFortServerBotManagerAthena*>(Manager) : nullptr;
#else
    return nullptr;
#endif
}

APawn* UFortServerBotManagerAthena::SpawnAI(const FVector& InSpawnLocation, const FRotator& InSpawnRotation, UObject* AISpawnerComponentList)
{
    UFunction* const Function = FindStaticFunction_SpawnAI();
    Reflection::FParams Params(Function);
    return Function && Params.Set(L"InSpawnLocation", InSpawnLocation) && Params.Set(L"InSpawnRotation", InSpawnRotation)
        && Params.Set(L"AISpawnerComponentList", AISpawnerComponentList) && Params.Call(reinterpret_cast<UObject*>(this)) ? Params.Take<APawn*>(L"ReturnValue") : nullptr;
}

bool UFortServerBotManagerAthena::HasSpawnBot()
{
    return StaticClass() && FindStaticFunction_SpawnBot() && FFortAthenaAIBotRunTimeCustomizationData::StaticStruct();
}

APawn* UFortServerBotManagerAthena::SpawnBot(const FVector& InSpawnLocation, const FRotator& InSpawnRotation, UFortAthenaAIBotCustomizationData* InBotData, const FGameplayTag& PredefinedCosmeticSetTag)
{
    if (!HasSpawnBot())
    {
        return nullptr;
    }
    Reflection::FParams Params(FindStaticFunction_SpawnBot(), true);
    FFortAthenaAIBotRunTimeCustomizationData* const RuntimeBotData = static_cast<FFortAthenaAIBotRunTimeCustomizationData*>(Params.GetAddress(L"InRuntimeBotData"));
    if (!RuntimeBotData)
    {
        return nullptr;
    }
    RuntimeBotData->PredefinedCosmeticSetTag = PredefinedCosmeticSetTag;
    return Params.Set(L"InSpawnLocation", InSpawnLocation) && Params.Set(L"InSpawnRotation", InSpawnRotation) && Params.Set(L"InBotData", InBotData)
        && Params.Call(reinterpret_cast<UObject*>(this)) ? Params.Take<APawn*>(L"ReturnValue") : nullptr;
}

void UFortServerBotManagerAthena::HookEvaluatorCall(const wchar_t* Name, uint8_t* Call)
{
    Hooks::RedirectCall(Name, Call, reinterpret_cast<void*>(&GetServerBotManager));
}

static void (*EvaluatorParentNative)(UObject* Evaluator, UObject* BehaviorTreeComponent) = nullptr;
static int32_t EvaluatorManagerOffset = 0;

static void EvaluatorParentCall(UObject* Evaluator, UObject* BehaviorTreeComponent)
{
    EvaluatorParentNative(Evaluator, BehaviorTreeComponent);
    *reinterpret_cast<UFortServerBotManagerAthena**>(reinterpret_cast<uint8_t*>(Evaluator) + EvaluatorManagerOffset) = UFortServerBotManagerAthena::GetServerBotManager(BehaviorTreeComponent);
}

void UFortServerBotManagerAthena::HookEvaluatorClear(const wchar_t* Name, uint8_t* Clear, uint8_t* ParentCall, int32_t CachedServerManagerOffset)
{
    // One evaluator only: ReachBeacon is the one class of 16.00 with a CachedServerManager.
    if (EvaluatorParentNative)
    {
        return;
    }
    static constexpr uint8_t Nop[8] = { 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 };
    EvaluatorParentNative = reinterpret_cast<decltype(EvaluatorParentNative)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(ParentCall), 1, 5));
    EvaluatorManagerOffset = CachedServerManagerOffset;
    if (Hooks::RedirectCall(Name, ParentCall, reinterpret_cast<void*>(&EvaluatorParentCall)))
    {
        Hooks::WriteBytes(Name, Clear, Nop);
    }
}

static APawn* (*SpawnRequestNative)(UObject* AISpawner, void* Request, const FTransform& SpawnTransform, void* SpawnParameters) = nullptr;
static void (*RegisterPawnNative)(UFortServerBotManagerAthena* This, AFortPlayerPawnAthena* Pawn) = nullptr;

// 15.50 (CL-15526472 0x226703B) asks for the manager once the pawn has spawned and its spawner data's components are done.
static APawn* SpawnRequestCall(UObject* AISpawner, void* Request, const FTransform& SpawnTransform, void* SpawnParameters)
{
    APawn* const Pawn = SpawnRequestNative(AISpawner, Request, SpawnTransform, SpawnParameters);
    AFortPlayerPawnAthena* const PlayerPawn = Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(Pawn));
    if (UFortServerBotManagerAthena* const Manager = PlayerPawn ? UFortServerBotManagerAthena::GetServerBotManager(reinterpret_cast<UObject*>(PlayerPawn)) : nullptr)
    {
        RegisterPawnNative(Manager, PlayerPawn);
    }
    return Pawn;
}

void UFortServerBotManagerAthena::HookSpawnRequestCall(uint8_t* Call, uintptr_t RegisterPawn)
{
    SpawnRequestNative = reinterpret_cast<decltype(SpawnRequestNative)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5));
    RegisterPawnNative = reinterpret_cast<decltype(RegisterPawnNative)>(RegisterPawn);
    Hooks::RedirectCall(L"UAthenaAISpawner::ProcessPendingSpawnRequests's spawn", Call, reinterpret_cast<void*>(&SpawnRequestCall));
}

UFortServerBotManagerAthena* UFortServerBotManagerAthena::GetServerBotManagerForAffiliation(const UObject* WorldContextObject)
{
    UFortServerBotManagerAthena* const Manager = GetServerBotManager(WorldContextObject);
#if WITH_SERVER_CODE
    if (AFortAthenaMutator_Bots* const BotMutator = Manager && IsAvailable() ? static_cast<AFortAthenaMutator_Bots*>(Manager->CachedBotMutator) : nullptr)
    {
        // The component asks with the pawn's world (13.00 0x1C95AB0: GetWorld, vtable +0x150), not the pawn. Its controller,
        // which exists by then, has put itself last in PlayerBots from its BeginPlay (henchmen have MangBotControllers).
        const TStructArray<FFortServerBotInfo>* const PlayerBots = Manager->GetPlayerBots();
        AFortAthenaAIBotController* Bot = PlayerBots && PlayerBots->Num() > 0 ? static_cast<AFortAthenaAIBotController*>((*PlayerBots)[PlayerBots->Num() - 1].BotController) : nullptr;
        // On 16.00 it isn't in PlayerBots yet, the last one there is the bot before it: then it is the one just named.
        AFortAthenaAIBotController* const Named = NamedBot.Get();
        NamedBot = TWeakObjectPtr<AFortAthenaAIBotController>();
        bool bRegistered = false;
        for (int32_t Index = 0; Named && PlayerBots && Index < PlayerBots->Num() && !bRegistered; ++Index)
        {
            bRegistered = static_cast<AFortAthenaAIBotController*>((*PlayerBots)[Index].BotController) == Named;
        }
        if (Named && !bRegistered)
        {
            Bot = Named;
        }
        BotMutator->OnBotSpawnedBySpawnAI(Bot);
        // The name step is over (16.00: another spawner data component's, 0x421B024, run before this one), and the player state
        // hasn't replicated since the spawn.
        if (AFortPlayerStateAthena* const State = Bot ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(reinterpret_cast<AController*>(Bot)->PlayerState))) : nullptr)
        {
            State->SetBotUniqueIdToUniqueId();
        }
        // The team step comes right after this answer (14.10 0x1EE1940, 0x2090810). These bots aren't configured by
        // SetStartupInventory, so OnBotConfigured never picked a team for them. Only in the warmup: a respawn keeps its team.
        AFortGameStateAthena* const GameState = Manager->CachedGameState;
        UWorld* const World = GameState ? GameState->GetWorld() : nullptr;
        const bool bWarmup = World && GameState->GamePhase <= EAthenaGamePhase::GetWarmup();
        const bool bPlayersTeams = FillsPlayersTeams(Manager);
        if (bWarmup || !bPlayersTeams)
        {
            Manager->PickNextBotTeam();
        }
        if (bWarmup && Bot && (bPlayersTeams || FillsPlayersSquads(Manager)))
        {
            ShowBotToTeamNextTick(Manager, World, Bot);
        }
    }
#endif
    return Manager;
}

void UFortServerBotManagerAthena::HookAffiliationCall(const wchar_t* Name, uint8_t* Call)
{
    Hooks::RedirectCall(Name, Call, reinterpret_cast<void*>(&GetServerBotManagerForAffiliation));
}
