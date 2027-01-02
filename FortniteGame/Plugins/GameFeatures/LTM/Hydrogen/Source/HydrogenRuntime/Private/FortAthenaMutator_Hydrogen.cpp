#include "pch.h"
#include "FortAthenaMutator_Hydrogen.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnAndSpectateSelect.h"
#include "Components/PrimitiveComponent.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortTeamInfo.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "HydrogenObjectiveActor.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "UI/FortUIInfoComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLTMHydrogen, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLTMHydrogen)

static void (*HydrogenBeginPlay)(AFortAthenaMutator_Hydrogen* This) = nullptr;
static void (*HydrogenOnGamePhaseChanged)(AFortAthenaMutator_Hydrogen* This, uint8_t NewPhase) = nullptr;

#if WITH_SERVER_CODE
// The class reflects no handles for its timers and delegates.
struct FHydrogenTimers
{
    FWeakObjectPtr Mutator;
    FDelegateHandle SafeZoneSpawned;
    FTimerHandle StormActivation;
    FTimerHandle StormTick;
    FTimerHandle VictoryPoints;
};
static FHydrogenTimers HydrogenTimers;

static FHydrogenTimers& TimersOf(const AFortAthenaMutator_Hydrogen* Mutator)
{
    if (HydrogenTimers.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        HydrogenTimers = FHydrogenTimers();
        HydrogenTimers.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return HydrogenTimers;
}

// AFortGameModeAthena's two calls with which the build's own modes end on a score (14.20 0x2158C70 makes both):
// StartEndGamePhaseTeam (0x201E6C0) places every player of a team and tells them, GrantLossToAllRemainingTeams (0x1FF91E0)
// places the teams without a place second and starts the end phase, only from the storm's phases on.
static bool (*GameModeStartEndGamePhaseTeam)(AFortGameModeAthena* This, int32_t Team, APlayerState* WinningPlayerState, int32_t Placement, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause) = nullptr;
static void (*GameModeGrantLossToAllRemainingTeams)(AFortGameModeAthena* This) = nullptr;

static uintptr_t FindFunctionByString(const wchar_t* Text)
{
    uintptr_t Found = 0;
    for (const uintptr_t Reference : Finder::StringRefs(Text))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        if (!Function || (Found && Found != Function))
        {
            return 0;
        }
        Found = Function;
    }
    return Found;
}

// The place of the path the storm circle is at, which the class doesn't reflect (HydrogenCapturePointsPathIndex in the build's log).
static int32_t CapturePointsPathIndexOffset = 0;

// GotoNextStormShieldNode logs it (14.20 0x13148C0 to 14.50, the same code): mov eax, [rbx+5B8h]; lea r8, the log line;
// mov [rsp+28h], eax; mov r9d, 6; lea rax, the text. Not by its neighbours: 14.40 put a member between it and ObjectiveAccoladeTag.
static bool ResolveCapturePointsPathIndex()
{
    for (const uintptr_t Reference : Finder::StringRefs(L"AFortAthenaMutator_Hydrogen::GotoNextStormShieldNode HydrogenCapturePointsPathIndex:%d"))
    {
        const uint8_t* const Load = reinterpret_cast<const uint8_t*>(Reference) - 23;
        if (Load[0] == 0x8B && (Load[1] & 0xF8) == 0x80 && Load[1] != 0x84 && Load[13] == 0x89 && Load[14] == 0x44 && Load[15] == 0x24)
        {
            CapturePointsPathIndexOffset = *reinterpret_cast<const int32_t*>(Load + 2);
        }
    }
    return CapturePointsPathIndexOffset > 0 && CapturePointsPathIndexOffset < AFortAthenaMutator_Hydrogen::StaticClass()->GetPropertiesSize();
}
#endif

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Hydrogen* Mutator)
{
    return Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
}

bool AFortAthenaMutator_Hydrogen::IsAvailable()
{
    return StaticClass() && AHydrogenObjectiveActor::IsAvailable() && AHydrogenPathActor::IsAvailable() && FTeamPointsEntry::IsAvailable() && FHydrogenPathNames::IsAvailable()
        && Member_bInitialized.IsAvailable() && Member_bWinnerDeclared.IsAvailable() && Member_WinningTeam.IsAvailable() && Member_WinningScore.IsAvailable()
        && Member_HydrogenTeamPoints.IsAvailable() && Member_CapturePointActors.IsAvailable() && Member_NonCapturePointActorsForPath.IsAvailable() && Member_SafeZoneRadius.IsAvailable()
        && Member_HydrogenCapturePointsPathsIndex.IsAvailable() && Member_HydrogenCapturePointsPathsIndexToUse.IsAvailable() && Member_PathGameplayTagToUse.IsAvailable()
        && Member_HydrogenCapturePointsPaths.IsAvailable() && Member_TickHydrogenStormShield_TimeBetweenTicks.IsAvailable() && Member_bStormActive.IsAvailable()
        && Member_SecondsTilStormActivation.IsAvailable() && Member_ObjectiveAccoladeTag.IsAvailable() && Member_EOMBonusAccoladeTag.IsAvailable()
        && Member_BonusVictoryPointsAwardedForLockedCapturedPoint.IsAvailable() && Member_HydrogenVictoryPointCheckTime.IsAvailable() && Member_HydrogenVictoryPointGoal.IsAvailable()
        && Member_OnInitialized.IsAvailable() && Member_DefaultRespawnCameraActorClass.IsAvailable()
        && Member_HydrogenCapturePointsPathsIndex.GetOffsetChecked() - Member_DefaultRespawnCameraActorClass.GetOffsetChecked() == static_cast<int32_t>(sizeof(UClass*) + sizeof(TArray<AActor*>))
        && FindStaticFunction_ActivateTheStormShield() && FindStaticFunction_AddBonusVictoryPointsForLockedCapturePoints() && FindStaticFunction_CheckVictoryPoints()
        && FindStaticFunction_EndGame() && FindStaticFunction_GetTimeToNextNode() && FindStaticFunction_GiveEOMBonusAccolade() && FindStaticFunction_GiveObjectiveAccolade()
        && FindStaticFunction_GotoNextStormShieldNode() && FindStaticFunction_IsInStormShield() && FindStaticFunction_OnGamePhaseStepChanged()
        && FindStaticFunction_OnRep_HydrogenTeamPointsChanged() && FindStaticFunction_OnRep_WinningTeam() && FindStaticFunction_OwningTeamChange()
        && FindStaticFunction_PositionHydrogenStormShield() && FindStaticFunction_SetupSafeZoneRoute() && FindStaticFunction_TickHydrogenStormShield();
}

AFortAthenaMutator_Hydrogen* AFortAthenaMutator_Hydrogen::GetCurrent(const UObject* WorldContextObject)
{
    static const bool bAvailable = IsAvailable();
    const TArray<AActor*> Mutators = bAvailable && WorldContextObject ? UGameplayStatics::GetAllActorsOfClass(WorldContextObject, StaticClass()) : TArray<AActor*>();
    return Mutators.Num() > 0 ? static_cast<AFortAthenaMutator_Hydrogen*>(reinterpret_cast<UObject*>(Mutators[0])) : nullptr;
}

TArray<AActor*>* AFortAthenaMutator_Hydrogen::GetPathActors() const
{
    return reinterpret_cast<TArray<AActor*>*>(reinterpret_cast<uintptr_t>(this) + Member_DefaultRespawnCameraActorClass.GetOffsetChecked() + sizeof(UClass*));
}

void AFortAthenaMutator_Hydrogen::OwningTeamChange(AHydrogenObjectiveActor* Objective, uint8_t NewTeam, uint8_t OldTeam)
{
    Reflection::FParams Params(StaticFunction_OwningTeamChange());
    Params.Set(L"Objective", Objective);
    Params.Set(L"NewTeam", NewTeam);
    Params.Set(L"OldTeam", OldTeam);
    Params.Call(this);
}

bool AFortAthenaMutator_Hydrogen::IsInStormShield(const FVector& TestLocation) const
{
    Reflection::FParams Params(StaticFunction_IsInStormShield());
    Params.Set(L"TestLocation", TestLocation);
    return Params.Call(const_cast<AFortAthenaMutator_Hydrogen*>(this)) && Params.Take<bool>(L"ReturnValue");
}

float AFortAthenaMutator_Hydrogen::GetTimeToNextNode() const
{
    Reflection::FParams Params(StaticFunction_GetTimeToNextNode());
    return Params.Call(const_cast<AFortAthenaMutator_Hydrogen*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

#if WITH_SERVER_CODE
// Core's, for its bots: Epic's Takeover has none, and the points' blueprint leaves its platforms out of the navmesh (the actor's
// bIsNavigationRelevant and the mesh components' bCanEverAffectNavigation are off), so no path led up the ramps. The solid ones,
// the platform and its ramps, go in; the points' other meshes only answer queries.
static void PutPlatformsInNavigation(const TArray<AHydrogenObjectiveActor*>& Points)
{
    if (!UPrimitiveComponent::FindStaticFunction_GetCollisionEnabled() || !AHydrogenObjectiveActor::HasNavigationRelevance())
    {
        return;
    }
    static constexpr uint8_t QueryAndPhysics = 3; // ECollisionEnabled
    int32_t Num = 0;
    for (AHydrogenObjectiveActor* const Point : Points)
    {
        Point->bIsNavigationRelevant = true;
        for (UActorComponent* const Component : Point->GetComponentsByClass(UStaticMeshComponent::StaticClass()))
        {
            if (Component && static_cast<UStaticMeshComponent*>(Component)->GetCollisionEnabled() == QueryAndPhysics && Component->SetCanEverAffectNavigation(true))
            {
                ++Num;
            }
        }
    }
    UE_LOG(LogFortLTMHydrogen, Log, TEXT("Marvel Takeover: %d meshes of %d capture points go into the navmesh"), Num, Points.Num());
}
#endif

void AFortAthenaMutator_Hydrogen::OnAllAdditionalPlaylistLevelsVisible()
{
#if WITH_SERVER_CODE
    // Core's best guess at the stripped set-up: the path (HydrogenCapturePointsPathsIndex, one of the enabled ones at random
    // when it names none), its places in PathNames' order, the points on it, and the teams with nothing yet.
    const AFortGameStateAthena* const GameState = GameStateOf(this);
    if (Role != ROLE_Authority || !GameState || bInitialized)
    {
        return;
    }
    const TStructArray<FHydrogenPathNames>& Paths = HydrogenCapturePointsPaths;
    TArray<int32_t> Enabled;
    for (int32_t Index = 0; Index < Paths.Num(); ++Index)
    {
        if (Paths[Index].bPathEnabled.GetValueAtLevel(0.0f) != 0.0f)
        {
            Enabled.Add(Index);
        }
    }
    int32_t PathIndex = static_cast<int32_t>(HydrogenCapturePointsPathsIndex.GetValueAtLevel(0.0f));
    if (!Enabled.Contains(PathIndex))
    {
        if (Enabled.Num() == 0)
        {
            UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Marvel Takeover: none of the %d paths is enabled"), Paths.Num());
            return;
        }
        PathIndex = Enabled[FMath::RandHelper(Enabled.Num())];
    }
    const FHydrogenPathNames& Path = Paths[PathIndex];
    const FGameplayTag& PathTag = Path.PathGameplayTag;
    HydrogenCapturePointsPathsIndexToUse = PathIndex;
    static_cast<FGameplayTag&>(PathGameplayTagToUse) = PathTag;

    TArray<AActor*> PathActors = UGameplayStatics::GetAllActorsOfClass(this, AHydrogenPathActor::StaticClass());
    TArray<AActor*> Others;
    for (AActor* const Actor : PathActors)
    {
        if (static_cast<const FGameplayTagContainer&>(static_cast<AHydrogenPathActor*>(Actor)->PathGameplayTags).HasTag(PathTag))
        {
            Others.Add(Actor);
        }
    }
    TArray<AHydrogenObjectiveActor*> Points;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(this, AHydrogenObjectiveActor::StaticClass()))
    {
        AHydrogenObjectiveActor* const Point = static_cast<AHydrogenObjectiveActor*>(Actor);
        if (static_cast<const FGameplayTagContainer&>(Point->PathGameplayTags).HasTag(PathTag))
        {
            Points.Add(Point);
        }
        PathActors.Add(Actor);
    }
    TArray<AActor*> Nodes;
    for (const FName& Name : static_cast<const TArray<FName>&>(Path.PathNames))
    {
        // By name alone: 14.20's HydrogenCapturePoint_Route3_7 has no PathGameplayTags.
        for (AActor* const Actor : PathActors)
        {
            if (reinterpret_cast<const UObject*>(Actor)->GetFName() == Name)
            {
                Nodes.Add(Actor);
                break;
            }
        }
    }
    // Best guess, with the stripped set-up: the levels hold the points of all paths (14.60: some 80, 13 of them on a path), and
    // nothing left in the build takes the others away. Their platforms stood all over the island, and CheckForStorm let them be
    // captured inside the circle, though the mutator counts only its CapturePointActors.
    int32_t NumRemoved = 0;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(this, AHydrogenObjectiveActor::StaticClass()))
    {
        if (Points.Num() > 0 && !Points.Contains(static_cast<AHydrogenObjectiveActor*>(Actor)) && !Nodes.Contains(Actor) && Actor->Destroy())
        {
            ++NumRemoved;
        }
    }
    CapturePointActors = Points;
    PutPlatformsInNavigation(Points);
    NonCapturePointActorsForPath = Others;
    *GetPathActors() = Nodes;

    const UFortPlaylistAthena* const Playlist = AFortGameStateAthena::HasCurrentPlaylist() ? const_cast<AFortGameStateAthena*>(GameState)->GetCurrentPlaylist() : nullptr;
    const int32_t NumTeams = Playlist && UFortPlaylistAthena::HasTeamSizes() ? static_cast<int32_t>(Playlist->MaxTeamCount) : 2;
    TStructArray<FTeamPointsEntry>& TeamPoints = HydrogenTeamPoints;
    TeamPoints.Empty();
    for (int32_t Index = 0; Index < NumTeams; ++Index)
    {
        TeamPoints.AddDefaulted().Team = static_cast<uint8_t>(EFortTeam::GetHumanPvP_Team1() + Index);
    }
    WinningScore = static_cast<int32_t>(HydrogenVictoryPointGoal.GetValueAtLevel(0.0f));
    bInitialized = true;
    ForceNetUpdate();
    // The bus flies toward the first circle (EAirCraftBehavior::FlyTowardFirstCircleCenter), and its path is made before the
    // playlist's modifiers spawn this mutator: made again around the first place, as AFortAthenaMutator_CenterSafezonesOnPOIs does.
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    AFortAthenaMapInfo* const MapInfo = static_cast<AFortAthenaMapInfo*>(GameState->MapInfo);
    if (GameMode && MapInfo && Nodes.Num() > 0 && GameState->GamePhase < EAthenaGamePhase::GetAircraft())
    {
        const FVector First = Nodes[0]->GetTransform().GetLocation();
        TArray<FVector> Locations;
        Locations.Add(First);
        Locations.Add(First);
        Locations.Add(First);
        GameMode->SafeZoneLocations = Locations;
        if (GameMode->bFlightPathInitialized && Natives::AFortAthenaMapInfo_InitializeFlightPathWithCenter)
        {
            Natives::AFortAthenaMapInfo_InitializeFlightPathWithCenter(MapInfo, const_cast<AFortGameStateAthena*>(GameState), false, 0.0f, 0.0f, 360.0f);
            UE_LOG(LogFortLTMHydrogen, Log, TEXT("Marvel Takeover: the bus flies toward (%.0f, %.0f): %s"), First.X, First.Y, *MapInfo->DescribeFlightPath(First));
        }
    }
    OnInitialized.ProcessMulticastDelegate(nullptr);
    UE_LOG(LogFortLTMHydrogen, Log, TEXT("Marvel Takeover: path %d of %d (%s), %d capture points (%d of other paths removed), %d places of the storm circle, %d teams, %d points win"), PathIndex, Paths.Num(),
        *PathTag.TagName.ToString(), Points.Num(), NumRemoved, Nodes.Num(), NumTeams, static_cast<int32_t>(WinningScore));
#endif
}

void AFortAthenaMutator_Hydrogen::OnGamePhaseStepChanged(uint8_t GamePhaseStep)
{
#if WITH_SERVER_CODE
    // Core's choice of moment: the circle shows itself from the warmup on (the playlist's StartsWithWarmUp) and sets out once
    // the bus is empty.
    if (Role != ROLE_Authority || !bInitialized || bStormActive || bWinnerDeclared || GamePhaseStep < EAthenaGamePhaseStep::GetStormForming() || GamePhaseStep >= EAthenaGamePhaseStep::GetEndGame())
    {
        return;
    }
    FHydrogenTimers& Timers = TimersOf(this);
    if (Timers.StormActivation.IsValid())
    {
        return;
    }
    PositionHydrogenStormShield();
    // Once more: as the safe zones begin the game mode goes on to safe zone phase 1 a tick later (14.20 0x2020660), whose times
    // are the playlist's zeros, and the circle would leave the first place at once.
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Hydrogen::PositionHydrogenStormShield));
    GetWorld()->GetTimerManager().SetTimer(Timers.StormActivation, FTimerDelegate::CreateLambda([WeakThis = TWeakObjectPtr<AFortAthenaMutator_Hydrogen>(this)]()
    {
        AFortAthenaMutator_Hydrogen* const Mutator = WeakThis.Get();
        if (!Mutator || Mutator->bWinnerDeclared)
        {
            return;
        }
        Mutator->ProcessEvent(FindStaticFunction_ActivateTheStormShield(), nullptr);
        FHydrogenTimers& Running = TimersOf(Mutator);
        FTimerManager& TimerManager = Mutator->GetWorld()->GetTimerManager();
        const float TickRate = FMath::Max(static_cast<float>(Mutator->TickHydrogenStormShield_TimeBetweenTicks), 0.05f);
        TimerManager.SetTimer(Running.StormTick, FTimerDelegate::CreateUObject(Mutator, &AFortAthenaMutator_Hydrogen::TickHydrogenStormShield, TickRate), TickRate, true);
        TimerManager.SetTimer(Running.VictoryPoints, FTimerDelegate::CreateUObject(Mutator, &AFortAthenaMutator_Hydrogen::OnCheckVictoryPoints),
            FMath::Max(static_cast<float>(Mutator->HydrogenVictoryPointCheckTime), 0.1f), true);
        // Each point looks for the storm at its own rate.
        for (AHydrogenObjectiveActor* const Point : static_cast<const TArray<AHydrogenObjectiveActor*>&>(Mutator->CapturePointActors))
        {
            if (Point)
            {
                TimerManager.SetTimer(Point->CheckForStormTimerHandle, FTimerDelegate::CreateUObject(Point, &AHydrogenObjectiveActor::CheckForStorm),
                    FMath::Max(static_cast<float>(Point->CheckForStormRate), 0.1f), true, 0.1f);
            }
        }
    }), FMath::Max(static_cast<float>(SecondsTilStormActivation), 0.1f), false);
#endif
}

void AFortAthenaMutator_Hydrogen::PositionHydrogenStormShield()
{
#if WITH_SERVER_CODE
    // The circle at the path's place it is at, going to the next: the build's SetupSafeZoneRoute starts safe zone phase 0
    // from Start to End, and the indicator's own Tick moves the circle while its shrink time runs. The times and the radius,
    // which stays the same, are set here.
    AFortGameStateAthena* const GameState = GameStateOf(this);
    const TArray<AActor*>& Nodes = *GetPathActors();
    const float TimeToNext = GetTimeToNextNode();
    if (Role != ROLE_Authority || !GameState || Nodes.Num() < 2)
    {
        return;
    }
    const int32_t Node = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(this) + CapturePointsPathIndexOffset);
    const AActor* const From = Nodes[Node >= 0 && Node < Nodes.Num() ? Node : 0];
    // Until the storm sets out the circle stands at the first place: the indicator is paused for the preview then, at the route's
    // end, and the bus flies to the first place and lets players out only inside the circle.
    const bool bPreview = GameState->GamePhase < EAthenaGamePhase::GetSafeZones();
    const AActor* const To = bPreview ? From : Nodes[(Node + 1) % Nodes.Num()];
    if (!From || !To)
    {
        return;
    }
    Reflection::FParams Params(StaticFunction_SetupSafeZoneRoute());
    Params.Set(L"StartVector", From->GetTransform().GetLocation());
    Params.Set(L"EndVector", To->GetTransform().GetLocation());
    Params.Call(this);
    AFortSafeZoneIndicator* const SafeZone = AFortGameStateAthena::HasSafeZoneIndicator() ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    if (!SafeZone && GameState->GamePhase < EAthenaGamePhase::GetEndGame())
    {
        // The game mode's update (14.20 0x2029080) spawns the indicator once SafeZonesStartTime has passed, at SafeZoneLocations[0],
        // which SetupSafeZoneRoute has just set, and gives it its times and radius right after the spawn (0x201AC20).
        FHydrogenTimers& Timers = TimersOf(this);
        if (!Timers.SafeZoneSpawned.IsValid())
        {
            Timers.SafeZoneSpawned = GetWorld()->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([WeakThis = TWeakObjectPtr<AFortAthenaMutator_Hydrogen>(this)](AActor* Spawned)
            {
                AFortAthenaMutator_Hydrogen* const Mutator = WeakThis.Get();
                if (Mutator && Cast<AFortSafeZoneIndicator>(reinterpret_cast<UObject*>(Spawned)))
                {
                    Mutator->GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(Mutator, &AFortAthenaMutator_Hydrogen::PositionHydrogenStormShield));
                }
            }));
        }
        return;
    }
    if (FHydrogenTimers& Timers = TimersOf(this); Timers.SafeZoneSpawned.IsValid())
    {
        GetWorld()->RemoveOnActorSpawnedHandler(Timers.SafeZoneSpawned);
        Timers.SafeZoneSpawned = FDelegateHandle();
    }
    if (!SafeZone || !AFortSafeZoneIndicator::HasShrinkTimes() || !AFortSafeZoneIndicator::HasLastRadius())
    {
        UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Marvel Takeover: no storm circle to position"));
        return;
    }
    const float Radius = SafeZoneRadius.GetValueAtLevel(0.0f);
    SafeZone->LastRadius = Radius;
    SafeZone->NextRadius = Radius;
    SafeZone->Radius = Radius;
    SafeZone->SafeZoneStartShrinkTime = GameState->GetServerWorldTimeSeconds() + (bStormActive ? 0.0f : FMath::Max(static_cast<float>(SecondsTilStormActivation), 0.0f));
    SafeZone->SafeZoneFinishShrinkTime = SafeZone->SafeZoneStartShrinkTime + TimeToNext;
    SafeZone->ForceNetUpdate();
    SetupDefaultRespawnTarget(SafeZone);
    UE_LOG(LogFortLTMHydrogen, Log, TEXT("Marvel Takeover: the storm circle (radius %.0f) goes from %s to %s in %.0f s"), Radius, *GetNameSafe(reinterpret_cast<const UObject*>(From)),
        *GetNameSafe(reinterpret_cast<const UObject*>(To)), TimeToNext);
#endif
}

void AFortAthenaMutator_Hydrogen::SetupDefaultRespawnTarget(AFortSafeZoneIndicator* SafeZone)
{
#if WITH_SERVER_CODE
    // Core's best guess at stripped code: nothing in the build makes SafeZoneCameraActor. Hydrogen_StormCameraActor moves itself on
    // each client around the component its root is attached to, and the screen's button wants the target's UFortUIInfoComponent.
    AFortAthenaMutator_RespawnAndSpectateSelect* const RespawnSelect = AFortAthenaMutator_RespawnAndSpectateSelect::GetCurrent(this);
    UClass* const CameraClass = DefaultRespawnCameraActorClass;
    if (!RespawnSelect || !RespawnSelect->IsActive() || !CameraClass || !Member_SafeZoneCameraActor.IsAvailable() || !Member_DefaultRespawnLabelText.IsAvailable()
        || !Member_DefaultRespawnTexture.IsAvailable() || !Member_DefaultRespawnDisplayPriority.IsAvailable() || !UFortUIInfoComponent::IsAvailable() || !AFortSafeZoneIndicator::HasSafeZoneMesh())
    {
        return;
    }
    USceneComponent* const Mesh = SafeZone->SafeZoneMesh;
    AActor* Camera = SafeZoneCameraActor;
    if (!Camera && Mesh)
    {
        FTransform At;
        At.SetLocation(SafeZone->GetSafeZoneCenter());
        Camera = GetWorld()->SpawnActor(CameraClass, &At);
        SafeZoneCameraActor = Camera;
        UFortUIInfoComponent* const Info = Camera ? static_cast<UFortUIInfoComponent*>(UCreativeQuickbarComponent::CreateFor(Camera, UFortUIInfoComponent::StaticClass())) : nullptr;
        if (!Info)
        {
            UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Marvel Takeover: no camera or UI info for the storm circle's respawn option"));
            return;
        }
        Info->LabelText = DefaultRespawnLabelText;
        if (UObject* const Texture = reinterpret_cast<UObject*>(static_cast<UTexture2D*>(DefaultRespawnTexture)))
        {
            Info->TextureSoftPointer.SetPath(Texture->GetPathName());
        }
        RespawnSelect->AddRespawnTargetData(Camera, Camera, 0xFF, DefaultRespawnDisplayPriority, true);
    }
    if (Camera && Mesh)
    {
        Camera->AttachToComponent(Mesh, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld);
    }
#endif
}

void AFortAthenaMutator_Hydrogen::TickHydrogenStormShield(float DeltaSeconds)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(this);
    const AFortSafeZoneIndicator* const SafeZone = GameState ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    if (!bStormActive || bWinnerDeclared || !SafeZone)
    {
        return;
    }
    // A tick early: once the time is over the game mode's own tick (0x2029080) would start safe zone phase 1.
    if (GameState->GetServerWorldTimeSeconds() + DeltaSeconds * 1.5f >= SafeZone->SafeZoneFinishShrinkTime)
    {
        ProcessEvent(FindStaticFunction_GotoNextStormShieldNode(), nullptr);
        PositionHydrogenStormShield();
    }
#endif
}

void AFortAthenaMutator_Hydrogen::OnCheckVictoryPoints()
{
#if WITH_SERVER_CODE
    if (bWinnerDeclared)
    {
        return;
    }
    Reflection::FParams Params(StaticFunction_CheckVictoryPoints());
    Params.Set(L"TimePassed", static_cast<float>(HydrogenVictoryPointCheckTime));
    Params.Call(this);
    ProcessEvent(FindStaticFunction_OnRep_HydrogenTeamPointsChanged(), nullptr);
    ForceNetUpdate();
    // What CheckVictoryPoints only logs: the one team ahead has the points it takes.
    TStructArray<FTeamPointsEntry>& TeamPoints = HydrogenTeamPoints;
    int32_t Best = INDEX_NONE;
    bool bTied = false;
    for (int32_t Index = 0; Index < TeamPoints.Num(); ++Index)
    {
        const float Points = TeamPoints[Index].VictoryPoints;
        if (Best == INDEX_NONE || Points > TeamPoints[Best].VictoryPoints)
        {
            Best = Index;
            bTied = false;
        }
        else if (Points == TeamPoints[Best].VictoryPoints)
        {
            bTied = true;
        }
    }
    const float Goal = HydrogenVictoryPointGoal.GetValueAtLevel(0.0f);
    if (Best != INDEX_NONE && !bTied && Goal > 0.0f && TeamPoints[Best].VictoryPoints >= Goal)
    {
        EndGame(TeamPoints[Best].Team);
    }
#endif
}

void AFortAthenaMutator_Hydrogen::AddBonusVictoryPointsForLockedCapturePoints(uint8_t InTeam)
{
#if WITH_SERVER_CODE
    int32_t Locked = 0;
    for (const AHydrogenObjectiveActor* const Point : static_cast<const TArray<AHydrogenObjectiveActor*>&>(CapturePointActors))
    {
        Locked += Point && Point->OwningTeam == InTeam && Point->HydrogenCaptureStateEnum == EHydrogenCaptureStateEnum::Captured ? 1 : 0;
    }
    TStructArray<FTeamPointsEntry>& TeamPoints = HydrogenTeamPoints;
    for (int32_t Index = 0; Index < TeamPoints.Num(); ++Index)
    {
        if (TeamPoints[Index].Team == InTeam)
        {
            TeamPoints[Index].VictoryPoints = TeamPoints[Index].VictoryPoints + Locked * BonusVictoryPointsAwardedForLockedCapturedPoint.GetValueAtLevel(0.0f);
            ForceNetUpdate();
        }
    }
#endif
}

void AFortAthenaMutator_Hydrogen::GiveObjectiveAccolade(AFortPlayerControllerAthena* FortController)
{
#if WITH_SERVER_CODE
    UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, ObjectiveAccoladeTag, FortController);
#endif
}

void AFortAthenaMutator_Hydrogen::GiveEOMBonusAccolade()
{
#if WITH_SERVER_CODE
    // Both teams': AccoladeID_099_Takeover_EOM_Bonus is for a match completed, not won.
    AGameStateBase* const GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
    for (APlayerState* const State : GameState ? static_cast<TArray<APlayerState*>&>(GameState->PlayerArray) : TArray<APlayerState*>())
    {
        UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(this, EOMBonusAccoladeTag, State ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwningController())) : nullptr);
    }
#endif
}

void AFortAthenaMutator_Hydrogen::OnObjectiveCaptured(AHydrogenObjectiveActor* Objective, uint8_t Team)
{
#if WITH_SERVER_CODE
    UE_LOG(LogFortLTMHydrogen, Log, TEXT("Marvel Takeover: team %d takes %s"), static_cast<int32_t>(Team), *GetNameSafe(reinterpret_cast<const UObject*>(Objective)));
    for (const AFortPlayerPawnAthena* const Pawn : Objective->GetPlayersOnPoint())
    {
        GiveObjectiveAccolade(Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))));
    }
    ProcessEvent(FindStaticFunction_OnRep_HydrogenTeamPointsChanged(), nullptr);
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Hydrogen::StopMatchTimers()
{
#if WITH_SERVER_CODE
    FHydrogenTimers& Timers = TimersOf(this);
    FTimerManager& TimerManager = GetWorld()->GetTimerManager();
    TimerManager.ClearTimer(Timers.StormActivation);
    TimerManager.ClearTimer(Timers.StormTick);
    TimerManager.ClearTimer(Timers.VictoryPoints);
    if (Timers.SafeZoneSpawned.IsValid())
    {
        GetWorld()->RemoveOnActorSpawnedHandler(Timers.SafeZoneSpawned);
        Timers.SafeZoneSpawned = FDelegateHandle();
    }
    TArray<AHydrogenObjectiveActor*>& Points = CapturePointActors;
    for (AHydrogenObjectiveActor* const Point : Points)
    {
        if (Point)
        {
            TimerManager.ClearTimer(Point->CheckForStormTimerHandle);
        }
    }
#endif
}

void AFortAthenaMutator_Hydrogen::EndGame(uint8_t Winner)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    const AFortGameStateAthena* const GameState = GameStateOf(this);
    // The match may have ended without the points, one team having left.
    if (Role != ROLE_Authority || bWinnerDeclared || !GameMode || !GameState || GameState->GamePhase >= EAthenaGamePhase::GetEndGame())
    {
        return;
    }
    bWinnerDeclared = true;
    WinningTeam = Winner;
    ForceNetUpdate();
    ProcessEvent(FindStaticFunction_OnRep_WinningTeam(), nullptr);
    StopMatchTimers();
    // Before the end phase, which has the match's accolades reported.
    GiveEOMBonusAccolade();
    UE_LOG(LogFortLTMHydrogen, Log, TEXT("Marvel Takeover: team %d wins the match"), static_cast<int32_t>(Winner));
    const uint8_t DeathCause = static_cast<uint8_t>(EDeathCause::GetWonMatch());
    GameModeStartEndGamePhaseTeam(GameMode, Winner, nullptr, 1, nullptr, nullptr, DeathCause);
    TStructArray<FTeamPointsEntry>& TeamPoints = HydrogenTeamPoints;
    for (int32_t Index = 0; Index < TeamPoints.Num(); ++Index)
    {
        if (const uint8_t Team = TeamPoints[Index].Team; Team != Winner)
        {
            GameModeStartEndGamePhaseTeam(GameMode, Team, nullptr, 2, nullptr, nullptr, DeathCause);
        }
    }
    GameModeGrantLossToAllRemainingTeams(GameMode);
    // It does nothing if a mutator of the playlist forbids the end (14.20 0x1FFD4F0); the match is decided all the same.
    if (GameState->GamePhase < EAthenaGamePhase::GetEndGame() && Natives::AFortGameModeAthena_StartEndGamePhase)
    {
        UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Marvel Takeover: GrantLossToAllRemainingTeams didn't start the end phase"));
        Natives::AFortGameModeAthena_StartEndGamePhase(GameMode, nullptr, nullptr, nullptr, EDeathCause::GetUnspecified());
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execOnGamePhaseStepChanged)
{
    P_GET_TINTERFACE(IFortSafeZoneInterface, Z_Param_SafeZoneInterfaceConst);
    P_GET_PROPERTY(UByteProperty, Z_Param_GamePhaseStep);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->OnGamePhaseStepChanged(Z_Param_GamePhaseStep);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execPositionHydrogenStormShield)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->PositionHydrogenStormShield();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execTickHydrogenStormShield)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_DeltaSeconds);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->TickHydrogenStormShield(Z_Param_DeltaSeconds);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execAddBonusVictoryPointsForLockedCapturePoints)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_InTeam);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->AddBonusVictoryPointsForLockedCapturePoints(Z_Param_InTeam);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execGiveObjectiveAccolade)
{
    P_GET_OBJECT(AFortPlayerControllerAthena, Z_Param_FortController);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->GiveObjectiveAccolade(Z_Param_FortController);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execGiveEOMBonusAccolade)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->GiveEOMBonusAccolade();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Hydrogen::execEndGame)
{
    P_GET_PROPERTY(UByteProperty, Z_Param_Winner);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Hydrogen*>(Context)->EndGame(Z_Param_Winner);
    P_NATIVE_END;
}

void AFortAthenaMutator_Hydrogen::BeginPlayHK(AFortAthenaMutator_Hydrogen* This)
{
    HydrogenBeginPlay(This);
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = This->Role == ROLE_Authority ? GameStateOf(This) : nullptr;
    if (!GameState)
    {
        return;
    }
    if (AFortGameStateAthena::HasGamePhaseStep())
    {
        GameState->GamePhaseStepChanged.AddUniqueDynamic(This, FindStaticFunction_OnGamePhaseStepChanged()->GetFName());
    }
    TMulticastDelegate<>* const LevelsVisible = GameState->GetOnAllAdditionalPlaylistLevelsVisibleDelegate();
    if (GameState->AreAllAdditionalPlaylistLevelsVisible())
    {
        This->OnAllAdditionalPlaylistLevelsVisible();
    }
    else if (LevelsVisible)
    {
        LevelsVisible->AddUObject(This, &AFortAthenaMutator_Hydrogen::OnAllAdditionalPlaylistLevelsVisible);
    }
#endif
}

void AFortAthenaMutator_Hydrogen::OnGamePhaseChangedHK(AFortAthenaMutator_Hydrogen* This, uint8_t NewPhase)
{
    HydrogenOnGamePhaseChanged(This, NewPhase);
#if WITH_SERVER_CODE
    const uint8_t Warmup = static_cast<uint8_t>(EAthenaGamePhase::GetWarmup());
    const uint8_t SafeZones = static_cast<uint8_t>(EAthenaGamePhase::GetSafeZones());
    if (NewPhase >= static_cast<uint8_t>(EAthenaGamePhase::GetEndGame()))
    {
        This->StopMatchTimers();
        return;
    }
    if (NewPhase < Warmup)
    {
        return;
    }
    // The last chance for a playlist whose levels were in view before the mutator was there.
    This->OnAllAdditionalPlaylistLevelsVisible();
    if (NewPhase == Warmup)
    {
        This->PositionHydrogenStormShield();
    }
    else if (NewPhase == SafeZones)
    {
        This->OnGamePhaseStepChanged(EAthenaGamePhaseStep::GetStormForming());
    }
#endif
}

void AFortAthenaMutator_Hydrogen::OnGamePhaseStepChangedHK(AFortAthenaMutator_Hydrogen* This, const void* SafeZoneInterface, uint8_t GamePhaseStep)
{
    This->OnGamePhaseStepChanged(GamePhaseStep);
}

void AFortAthenaMutator_Hydrogen::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    if (!Finder::ExecRunsStub(FindStaticFunction_EndGame()) || !Finder::ExecRunsStub(FindStaticFunction_PositionHydrogenStormShield()))
    {
        UE_LOG(LogFortLTMHydrogen, Log, TEXT("Finder: AFortAthenaMutator_Hydrogen's match flow has a body in this build, left alone"));
        return;
    }
    if (!Default || !Finder::ResolveStormMutatorLive(AFortGameModeAthena::SafeZoneLocationsInitializedOffset()) || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Finder: AFortAthenaMutator's BeginPlay slot or FFrame::Step not found, Marvel Takeover isn't restored"));
        return;
    }
    GameModeStartEndGamePhaseTeam = reinterpret_cast<decltype(GameModeStartEndGamePhaseTeam)>(FindFunctionByString(L"FortGameModeAthena: Team %d placed %d!"));
    GameModeGrantLossToAllRemainingTeams = reinterpret_cast<decltype(GameModeGrantLossToAllRemainingTeams)>(FindFunctionByString(L"[AFortGameModeAthena::GrantLossToAllRemainingTeams()]"));
    if (!GameModeStartEndGamePhaseTeam || !GameModeGrantLossToAllRemainingTeams)
    {
        UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Finder: AFortGameModeAthena::StartEndGamePhaseTeam or GrantLossToAllRemainingTeams not found, Marvel Takeover isn't restored"));
        return;
    }
    if (!ResolveCapturePointsPathIndex())
    {
        UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Finder: the storm circle's place on its path not found, Marvel Takeover isn't restored"));
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    // OnGamePhaseChanged's slot is the one the base's UFunction calls (14.20 0x1B8).
    UFunction* const PhaseFunction = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortAthenaMutator_GameModeBase:OnGamePhaseChanged");
    const auto Calls = PhaseFunction && PhaseFunction->GetNativeFunc() ? Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(PhaseFunction->GetNativeFunc())) : std::vector<int32_t>();
    const int32_t PhaseIndex = Calls.size() == 1 && Calls.front() % 8 == 0 ? Calls.front() / 8 : -1;
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    if (PhaseIndex < 0)
    {
        UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Finder: AFortAthenaMutator_Hydrogen::OnGamePhaseChanged's slot not found, Marvel Takeover isn't restored"));
        return;
    }
    Finder::ResolveFlightPathWithCenterLive(AFortGameModeAthena::FlightPathInitializedOffset());
    AFortGameState::ResolveOnAllAdditionalPlaylistLevelsVisibleDelegate();
    HydrogenBeginPlay = reinterpret_cast<decltype(HydrogenBeginPlay)>(VTable[BeginPlayIndex]);
    HydrogenOnGamePhaseChanged = reinterpret_cast<decltype(HydrogenOnGamePhaseChanged)>(VTable[PhaseIndex]);
    // Their execs are the build's shared stubs: each gets a native of its own.
    UFunction* const StepFunction = FindStaticFunction_OnGamePhaseStepChanged();
    if (StepFunction->GetOuter() == reinterpret_cast<UObject*>(StaticClass()))
    {
        StepFunction->SetNativeFunc(&execOnGamePhaseStepChanged);
    }
    else
    {
        // 15.20 (CL-15070882) has one UFunction on AFortAthenaMutator_GameModeBase, which Team Rumble's mutator and others use too,
        // and its exec (0x30EB110) calls a virtual (slot 0x1D8), empty in the base and here (0x9DBAF0).
        const std::vector<int32_t> StepCalls = Finder::DecodedVirtualCallDisplacements(reinterpret_cast<uintptr_t>(StepFunction->GetNativeFunc()));
        const int32_t StepIndex = StepCalls.size() == 1 && StepCalls.front() % 8 == 0 ? StepCalls.front() / 8 : -1;
        if (StepIndex > 0 && Finder::IsStubFunction(Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[StepIndex]))))
        {
            Hooks::SwapVTable(L"AFortAthenaMutator_Hydrogen::OnGamePhaseStepChanged", VTable, StepIndex, reinterpret_cast<void*>(&OnGamePhaseStepChangedHK));
        }
        else
        {
            UE_LOG(LogFortLTMHydrogen, Warning, TEXT("Finder: AFortAthenaMutator_Hydrogen::OnGamePhaseStepChanged's slot not found, the circle sets out with the safe zones' phase"));
        }
    }
    FindStaticFunction_PositionHydrogenStormShield()->SetNativeFunc(&execPositionHydrogenStormShield);
    FindStaticFunction_TickHydrogenStormShield()->SetNativeFunc(&execTickHydrogenStormShield);
    FindStaticFunction_AddBonusVictoryPointsForLockedCapturePoints()->SetNativeFunc(&execAddBonusVictoryPointsForLockedCapturePoints);
    FindStaticFunction_GiveObjectiveAccolade()->SetNativeFunc(&execGiveObjectiveAccolade);
    FindStaticFunction_GiveEOMBonusAccolade()->SetNativeFunc(&execGiveEOMBonusAccolade);
    FindStaticFunction_EndGame()->SetNativeFunc(&execEndGame);
    // Before the natives: it looks at one of their stubs.
    AHydrogenObjectiveActor::HookVTables();
    AHydrogenObjectiveActor::HookNatives();
    Hooks::SwapVTable(L"AFortAthenaMutator_Hydrogen::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    Hooks::SwapVTable(L"AFortAthenaMutator_Hydrogen::OnGamePhaseChanged", VTable, PhaseIndex, reinterpret_cast<void*>(&OnGamePhaseChangedHK));
    // The respawns' slot, by this class's own body; it is one of AFortAthenaMutator's, ahead of OnGamePhaseChanged's.
    const uintptr_t CalculateRespawnData = FindFunctionByString(L"AFortAthenaMutator_Hydrogen::FortGameModeAthena_CalculateRespawnData Respawning at location: %0.f %0.f %0.f");
    int32_t RespawnDataIndex = -1;
    for (int32_t Index = 0; CalculateRespawnData && RespawnDataIndex < 0 && Index < PhaseIndex; ++Index)
    {
        RespawnDataIndex = Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == CalculateRespawnData ? Index : -1;
    }
    // Its HandleRespawnPlayerAfterDeath too, a few slots on.
    const uintptr_t HandleRespawn = FindFunctionByString(L"AFortAthenaMutator_Hydrogen::FortGameModeAthena_HandleRespawnPlayerAfterDeath calling ClearRespawnData");
    int32_t HandleRespawnIndex = -1;
    for (int32_t Index = 0; HandleRespawn && HandleRespawnIndex < 0 && Index < PhaseIndex; ++Index)
    {
        HandleRespawnIndex = Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[Index])) == HandleRespawn ? Index : -1;
    }
    AFortAthenaMutator_RespawnAndSpectateSelect::HookVTables(RespawnDataIndex, HandleRespawnIndex);
    UE_LOG(LogFortLTMHydrogen, Log, TEXT("Finder: AFortAthenaMutator_Hydrogen's match flow is stripped, restored (BeginPlay slot 0x%X, OnGamePhaseChanged slot 0x%X)"), BeginPlayIndex, PhaseIndex);
#endif
}
