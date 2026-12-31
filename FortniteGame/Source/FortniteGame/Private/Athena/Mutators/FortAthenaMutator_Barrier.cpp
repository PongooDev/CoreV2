#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Barrier.h"
#include "Athena/AthenaBarrierFlag.h"
#include "Athena/AthenaBarrierObjective.h"
#include "Athena/AthenaBigBaseWall.h"
#include "Athena/AthenaFillFloor.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Fill.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Engine/CurveTable.h"
#include "Components/SceneComponent.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ScriptInterface.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static constexpr float RadiansToDegrees = 180.0f / 3.1415926535897932f;
static constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
// How often a team's CheckHealthThreshold looks at its mascot. The build keeps the timer's handle in the team state
// (CheckHealthThreshold clears it), not the rate it was set with; once a second is Core's.
static constexpr float HealthCheckRate = 1.0f;
// Half the width of a restaurant (TeamObjective_Food1_C's floor pieces reach 1024 from its middle).
static constexpr float RestaurantHalfExtent = 1024.0f;
// The player building grid: 512 uu cells, 384 uu a level.
static constexpr float BuildingCellSize = 512.0f;
static constexpr float BuildingLevelHeight = 384.0f;

// Core's helpers for the mode objects (21.40 names none), defined below.
// The restaurants, once: from BusLocked on and once the storm's circles are picked (21.40's mutator keeps a
// bSpawnedModeObjects).
static void SpawnModeObjects(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode);
static void SpawnBigBaseWall(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode);
static void SpawnObjectives(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode, const FVector& SafeZoneCenter, int32_t SafeZoneIndex);
static AFortAthenaMutator_Fill* FindFillMutator(AFortGameModeAthena* GameMode);
static void PlaceFloatingObjectives(const AFortAthenaMutator_Barrier* Mutator, float (&InOutLevelZ)[2]);
static void CapLavaAtMascots(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode);
static void SpawnObjective(AFortAthenaMutator_Barrier* Mutator, FBarrierTeamState& TeamState, const FVector& Location, float HeadYaw, int32_t ObjectId);

static AFortGameStateAthena* GameStateOf(AFortGameModeAthena* GameMode)
{
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    return World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
}

static FVector FlightEnd(const FAircraftFlightInfo& Flight)
{
    const FRotator Rotation = Flight.FlightStartRotation;
    const float Distance = Flight.FlightSpeed * Flight.TimeTillFlightEnd;
    const FVector Start = Flight.FlightStartLocation;
    return FVector(Start.X + FMath::Cos(Rotation.Yaw * DegreesToRadians) * Distance, Start.Y + FMath::Sin(Rotation.Yaw * DegreesToRadians) * Distance, Start.Z);
}

// The island's ground under Location: the landscape the first blocking hits down from high over it reach. Hits on
// anything else (6.30's floating island over Loot Lake, a roof, a tree) are traced through. False when there is no
// landscape under it (open water).
static bool GroundUnder(UObject* WorldContext, const FVector& Location, FVector& OutGround)
{
    float StartZ = 30000.0f;
    for (int32_t Attempt = 0; Attempt < 8; ++Attempt)
    {
        FVector Hit;
        UObject* HitActor = nullptr;
        UObject* HitComponent = nullptr;
        if (!UKismetSystemLibrary::LineTraceSingle(WorldContext, FVector(Location.X, Location.Y, StartZ), FVector(Location.X, Location.Y, -5000.0f), 0, false, true, Hit, HitActor, HitComponent))
        {
            return false;
        }
        if (HitActor && HitActor->GetClass()->GetName().Contains(L"Landscape", ESearchCase::CaseSensitive))
        {
            OutGround = Hit;
            return true;
        }
        StartZ = Hit.Z - 10.0f;
    }
    return false;
}

static FVector ClosestPointOnLine(const FVector& Point, const FVector& LineStart, const FVector& LineEnd)
{
    const FVector Line = LineEnd - LineStart;
    const float LengthSquared = Line.SizeSquared();
    const float Along = LengthSquared > 0.0f ? ((Point - LineStart) | Line) / LengthSquared : 0.0f;
    return LineStart + Line * Along;
}

// The last of the match's storm circles that still has a radius (the map info's SafeZoneDefinitions, as the
// playlist's game data scales them): Food Fight's first circle shrinks the map to the play area and the ones after
// hold it, then the radii go to 0. -1 without the definitions.
static int32_t LastSafeZoneWithRadius(AFortGameStateAthena* GameState)
{
    AFortAthenaMapInfo* MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    if (MapInfo && AFortAthenaMapInfo::HasSafeZoneDefinition())
    {
        // 7.40+: one definition, its curve levels the circles, as the game mode reads it (8.40 0xF37510: Count at
        // level 0, Radius at levels 0 to Count - 1). CoreV2 #610: 8.40's Food Fight: Deep Fried read no circles here.
        FFortSafeZoneDefinition& Definition = MapInfo->SafeZoneDefinition;
        const int32_t Count = static_cast<int32_t>(static_cast<FScalableFloat&>(Definition.Count).GetValueAtLevel(0.0f));
        int32_t Last = -1;
        for (int32_t Index = 0; Index < Count; ++Index)
        {
            if (static_cast<FScalableFloat&>(Definition.Radius).GetValueAtLevel(static_cast<float>(Index)) > 0.0f)
            {
                Last = Index;
            }
        }
        return Last;
    }
    if (!MapInfo || !AFortAthenaMapInfo::HasSafeZoneDefinitions())
    {
        return -1;
    }
    TStructArray<FFortSafeZoneDefinition>& Definitions = MapInfo->SafeZoneDefinitions;
    int32_t Last = -1;
    for (int32_t Index = 0; Index < Definitions.Num(); ++Index)
    {
        if (static_cast<FScalableFloat&>(Definitions[Index].Radius).GetValueAtLevel(0.0f) > 0.0f)
        {
            Last = Index;
        }
    }
    return Last;
}

FTimerHandle& FBarrierTeamState::GetHealthCheckTimerHandle()
{
    UScriptStruct* Struct = StaticStruct();
    const int32_t Size = Struct ? Struct->GetStructureSize() : 0x28;
    return *reinterpret_cast<FTimerHandle*>(reinterpret_cast<uint8_t*>(this) + Size - sizeof(FTimerHandle));
}

void AFortAthenaMutator_Barrier::FortGameStateAthena_GatherCustomCharacterPartOverrides(uint8_t TeamNum, TArray<UCustomCharacterPart*>& OutParts) const
{
    // As the build's own (0xD36460): the team's food (Team_0_State's for its TeamNum, else Team_1_State's), nothing for
    // MAX, else that food's FoodHeadData[FoodTeam].PartsToSwapIn, which take the place of the parts of their type.
    const FBarrierTeamState& Team0 = Team_0_State;
    const FBarrierTeamState& Team1 = Team_1_State;
    const uint8_t Food = TeamNum == static_cast<uint8_t>(Team0.TeamNum) ? static_cast<uint8_t>(Team0.FoodTeam) : static_cast<uint8_t>(Team1.FoodTeam);
    UScriptStruct* HeadDataStruct = FBarrierHeadData::StaticStruct();
    if (Food >= EBarrierFoodTeam::GetMAX() || !HeadDataStruct || !Member_FoodHeadData.IsAvailable())
    {
        return;
    }
    const FBarrierHeadData* HeadData = reinterpret_cast<const FBarrierHeadData*>(reinterpret_cast<const uint8_t*>(&static_cast<FBarrierHeadData&>(FoodHeadData)) + Food * HeadDataStruct->GetStructureSize());
    const TArray<UCustomCharacterPart*>& Parts = HeadData->PartsToSwapIn;
    for (int32_t Index = 0; Index < Parts.Num(); ++Index)
    {
        if (Parts[Index])
        {
            OutParts.Add(Parts[Index]);
        }
    }
}

void AFortAthenaMutator_Barrier::GatherCustomCharacterPartOverrides(UWorld* World, uint8_t TeamNum, TArray<UCustomCharacterPart*>& OutParts)
{
    AFortGameStateAthena* GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* MutatorList = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return;
    }
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        if (const AFortAthenaMutator_Barrier* Barrier = Cast<AFortAthenaMutator_Barrier>(Mutators[Index]))
        {
            Barrier->FortGameStateAthena_GatherCustomCharacterPartOverrides(TeamNum, OutParts);
        }
    }
}

void AFortAthenaMutator_Barrier::ForEachBarrierMutator(AFortGameModeAthena* GameMode, void (*Visit)(AFortAthenaMutator_Barrier*, AFortGameModeAthena*, uint8_t), uint8_t GamePhaseStep)
{
    const TArray<UObject*>* MutatorList = GameMode && StaticClass() ? GameMode->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return;
    }
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        if (AFortAthenaMutator_Barrier* Barrier = Cast<AFortAthenaMutator_Barrier>(Mutators[Index]))
        {
            Visit(Barrier, GameMode, GamePhaseStep);
        }
    }
}

void AFortAthenaMutator_Barrier::OnGamePhaseStepChanged(AFortGameModeAthena* GameMode, uint8_t GamePhaseStep)
{
#if WITH_SERVER_CODE
    // The barrier stands from the warmup on: its line is the game state's FlightPathMidLine, which the game mode's
    // OnPlaylistDataLoaded (6.30 0xCAC3F0, slot 0x1A4) works out with the buses' paths (0xC4C780) before the warmup
    // starts. The restaurants come at BusLocked, once the storm has its circles.
    if (!BigBaseWall && GamePhaseStep >= EAthenaGamePhaseStep::GetWarmup())
    {
        SpawnBigBaseWall(this, GameMode);
    }
    if (GamePhaseStep == EAthenaGamePhaseStep::GetBusLocked())
    {
        SpawnModeObjects(this, GameMode);
    }
#endif
}

void AFortAthenaMutator_Barrier::OnSafeZoneUpdated(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    SpawnModeObjects(this, GameMode);
#endif
}

static void SpawnModeObjects(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    // The restaurants, once the storm has its circles (the game mode picks every circle's centre as the storm starts,
    // at BusLocked): they stand around the play area's centre (GetSafeZoneLocation).
    AFortGameStateAthena* GameState = GameStateOf(GameMode);
    const FBarrierTeamState& Team0 = Mutator->Team_0_State;
    FVector SafeZoneCenter;
    const int32_t SafeZoneIndex = LastSafeZoneWithRadius(GameState);
    if (Team0.ObjectiveFlag || !GameState || GameState->GamePhase < EAthenaGamePhase::GetAircraft())
    {
        return;
    }
    if (SafeZoneIndex < 0 || !UFortKismetLibrary::GetSafeZoneLocation(GameMode, SafeZoneIndex, SafeZoneCenter))
    {
        UE_LOG(LogFort, Warning, TEXT("Food Fight: no restaurants yet, %s"), *(SafeZoneIndex < 0 ? FString(L"the map info has no storm circle with a radius")
                                                                                : FString::Printf(L"storm circle %d has no location", SafeZoneIndex)));
        return;
    }
    if (!Mutator->BigBaseWall)
    {
        SpawnBigBaseWall(Mutator, GameMode);
    }
    SpawnObjectives(Mutator, GameMode, SafeZoneCenter, SafeZoneIndex);
#endif
}

// The wall along the game state's FlightPathMidLine (AAthenaBigBaseWall::CreateWall), its foot at the lowest ground
// along the line, and the mutator's side of its two delegates.
static void SpawnBigBaseWall(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* GameState = GameStateOf(GameMode);
    UWorld* World = Mutator->GetWorld();
    UClass* WallClass = Mutator->BigBaseWallClass;
    if (!GameState || !World || !WallClass || !AFortGameStateAthena::HasTeamFlightPaths())
    {
        UE_LOG(LogFort, Warning, TEXT("Food Fight: no barrier (%s)"), !WallClass ? L"the mutator has no BigBaseWallClass" : L"no flight paths in this build");
        return;
    }
    const FAircraftFlightInfo& MidLine = GameState->FlightPathMidLine;
    FVector Start = MidLine.FlightStartLocation;
    FVector End = FlightEnd(MidLine);
    Start.Z = 0.0f;
    End.Z = 0.0f;
    if ((End - Start).SizeSquared() < 1.0f)
    {
        UE_LOG(LogFort, Warning, TEXT("Food Fight: no barrier, the game state's FlightPathMidLine is empty"));
        return;
    }
    // Its foot on the lowest of the island's ground along its line, so nothing passes under it anywhere (SM_Barrier stands
    // up from its origin: 0 to 84000 at Barrier_C's scale).
    float ZLevel = 0.0f;
    bool bFoundGround = false;
    constexpr int32_t GroundSamples = 128;
    for (int32_t Sample = 0; Sample <= GroundSamples; ++Sample)
    {
        FVector Ground;
        if (GroundUnder(Mutator, Start + (End - Start) * (static_cast<float>(Sample) / GroundSamples), Ground) && (!bFoundGround || Ground.Z < ZLevel))
        {
            ZLevel = Ground.Z;
            bFoundGround = true;
        }
    }
    const FVector Ground(0.0f, 0.0f, ZLevel);
    AAthenaBigBaseWall* Wall = AAthenaBigBaseWall::CreateWall(World, WallClass, Start, End, ZLevel);
    Mutator->BigBaseWall = Wall;
    if (!Wall)
    {
        UE_LOG(LogFort, Error, TEXT("Food Fight: %s couldn't be spawned"), *WallClass->GetName());
        return;
    }
    Mutator->ForceNetUpdate();
    TMulticastDelegate<>* StartingToComeDown = Wall->GetOnWallStartingToComeDown();
    TMulticastDelegate<>* WallDown = Wall->GetOnWallDown();
    const bool bComingDownBound = StartingToComeDown && StartingToComeDown->AddUObject(Mutator, &AFortAthenaMutator_Barrier::OnWallStartingToComeDown).IsValid();
    const bool bDownBound = WallDown && WallDown->AddUObject(Mutator, &AFortAthenaMutator_Barrier::OnWallIsDown).IsValid();
    UE_LOG(LogFort, Log, TEXT("Food Fight: %s from (%.0f, %.0f) to (%.0f, %.0f) at Z %.0f (down under Z %.0f); its fall starts %.0f s into the storm circle before circle %.0f; the mutator hears it start to fall %s and come down %s"),
        *Wall->GetName(), Start.X, Start.Y, End.X, End.Y, Ground.Z, static_cast<FScalableFloat&>(Wall->ZKillLevel).GetValueAtLevel(0.0f), static_cast<FScalableFloat&>(Mutator->TimeToBringDownWall).GetValueAtLevel(0.0f),
        static_cast<FScalableFloat&>(Mutator->SafeZonePhaseWhenToBringDownWall).GetValueAtLevel(0.0f), bComingDownBound ? L"yes" : L"no", bDownBound ? L"yes" : L"no");
#endif
}

// Each team's restaurant (ObjectiveFlag) ObjectiveDistanceFromWall off the wall, either side of the point of its line
// nearest the play area's centre (storm circle SafeZoneIndex's), on the side its bus flies, the mascots facing each
// other; the mascot's destroyed delegate, the team's CheckHealthThreshold timer and the HUD's objective entry.
static void SpawnObjectives(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode, const FVector& SafeZoneCenter, int32_t SafeZoneIndex)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* GameState = GameStateOf(GameMode);
    AAthenaBigBaseWall* Wall = Mutator->BigBaseWall;
    if (!GameState || !Wall)
    {
        return;
    }
    const FAircraftFlightInfo& MidLine = GameState->FlightPathMidLine;
    FVector LineStart = MidLine.FlightStartLocation;
    FVector LineEnd = FlightEnd(MidLine);
    LineStart.Z = 0.0f;
    LineEnd.Z = 0.0f;
    // The play area's centre on the wall's line, so the two restaurants are on either side of it.
    FVector FlatCenter = SafeZoneCenter;
    FlatCenter.Z = 0.0f;
    const FVector Center = ClosestPointOnLine(FlatCenter, LineStart, LineEnd);
    const float Yaw = static_cast<FRotator>(MidLine.FlightStartRotation).Yaw * DegreesToRadians;
    // The wall's right: the two sides of the map.
    const FVector Right(-FMath::Sin(Yaw), FMath::Cos(Yaw), 0.0f);
    const float Distance = static_cast<FScalableFloat&>(Mutator->ObjectiveDistanceFromWall).GetValueAtLevel(0.0f);
    const float ZOffset = static_cast<FScalableFloat&>(Mutator->ObjectiveZOffset).GetValueAtLevel(0.0f);
    // Deep Fried's restaurants float over the lava: its ObjectiveZOffset (Barrier.Lava.Objective.Zoffset, 15) is in
    // building levels, as its ObjectiveMaxZDiff (Barrier.Lava.Objective.MaxZdiff, 384) is one level. CoreV2 #614: taken
    // as units, they stood on the ground. Standard Food Fight (no Fill mutator) is placed as before.
    const bool bFloating = FindFillMutator(GameMode) != nullptr;

    // A team's side is the one its own bus flies on (TeamFlightPaths is in the teams' order).
    TStructArray<FAircraftFlightInfo>& TeamPaths = GameState->TeamFlightPaths;
    float Team0Side = 1.0f;
    if (TeamPaths.Num() >= 1)
    {
        const FVector TeamMiddle = (FVector(TeamPaths[0].FlightStartLocation) + FlightEnd(TeamPaths[0])) * 0.5f;
        Team0Side = ((TeamMiddle - Center) | Right) >= 0.0f ? 1.0f : -1.0f;
    }
    FBarrierTeamState* States[2] = { &static_cast<FBarrierTeamState&>(Mutator->Team_0_State), &static_cast<FBarrierTeamState&>(Mutator->Team_1_State) };
    UBuildingStructuralSupportSystem* SupportSystem = GameState->StructuralSupportSystem;
    FVector Spots[2];
    float LevelZs[2] = {};
    float FacingYaws[2] = {};
    for (int32_t Index = 0; Index < 2; ++Index)
    {
        const float Side = Index == 0 ? Team0Side : -Team0Side;
        const FVector Wanted = Center + Right * (Distance * Side);
        // On the player building grid, unturned, so its pieces are cells players build onto and trap: TeamObjective_Food1_C's
        // floors sit at (512, -256), (512, 256) and the like from its origin, and a grid floor's origin is the middle of its
        // cell's -Y edge (the floor mesh spans X -256..256, Y 0..512; ABuildingSMActor's BaseLocToPivotOffset is half a cell
        // along -Y). So the restaurant's origin is a cell's middle: the structural support system's cell there
        // (K2_GetGridBoxFromWorldLoc), whose centres are its GridOrigin plus whole cells. CoreV2 #506: cells counted from
        // the world origin put the restaurant half a cell off the grid in X and Y.
        const FBox Cell = SupportSystem ? SupportSystem->K2_GetGridBoxFromWorldLoc(Wanted) : FBox();
        // Without the grid's own query (it is reflected on every build with the mode), the nearest whole cell from the
        // world origin, which is where Athena's grid origin is in X and Y.
        const FVector Spot = Cell.IsValid ? FVector(Cell.GetCenter().X, Cell.GetCenter().Y, 0.0f)
                                          : FVector(FMath::RoundHalfFromZero(Wanted.X / BuildingCellSize) * BuildingCellSize, FMath::RoundHalfFromZero(Wanted.Y / BuildingCellSize) * BuildingCellSize, 0.0f);
        // Its floor (the pieces' tops are at its origin) on the first building level at or over the highest of the ground
        // under it (its corners, RestaurantHalfExtent each way, and its middle) and ObjectiveZOffset, so no part of it is
        // buried on a slope.
        float FloorZ = 0.0f;
        bool bFoundGround = false;
        for (const FVector& Offset : { FVector(0.0f, 0.0f, 0.0f), FVector(RestaurantHalfExtent, RestaurantHalfExtent, 0.0f), FVector(RestaurantHalfExtent, -RestaurantHalfExtent, 0.0f),
                 FVector(-RestaurantHalfExtent, RestaurantHalfExtent, 0.0f), FVector(-RestaurantHalfExtent, -RestaurantHalfExtent, 0.0f) })
        {
            FVector Ground;
            if (GroundUnder(Mutator, Spot + Offset, Ground) && (!bFoundGround || Ground.Z > FloorZ))
            {
                FloorZ = Ground.Z;
                bFoundGround = true;
            }
        }
        // The level: the grid's own (its levels are 384 uu from GridOrigin's Z), the one whose bottom is at or over the floor wanted.
        const float WantedZ = FloorZ + (bFloating ? ZOffset * BuildingLevelHeight : ZOffset);
        float LevelZ = FMath::CeilToFloat(WantedZ / BuildingLevelHeight) * BuildingLevelHeight;
        const FBox Level = SupportSystem ? SupportSystem->K2_GetGridBoxFromWorldLoc(FVector(Spot.X, Spot.Y, WantedZ)) : FBox();
        if (Level.IsValid)
        {
            LevelZ = Level.Min.Z < WantedZ - 1.0f ? Level.Min.Z + BuildingLevelHeight : Level.Min.Z;
        }
        Spots[Index] = Spot;
        LevelZs[Index] = LevelZ;
        // The mascot faces the barrier (and the other team's mascot across it).
        FacingYaws[Index] = FMath::Atan2(-Right.Y * Side, -Right.X * Side) * RadiansToDegrees;
    }
    if (bFloating)
    {
        PlaceFloatingObjectives(Mutator, LevelZs);
    }
    for (int32_t Index = 0; Index < 2; ++Index)
    {
        SpawnObjective(Mutator, *States[Index], FVector(Spots[Index].X, Spots[Index].Y, LevelZs[Index]), FacingYaws[Index], Index);
    }
    if (bFloating)
    {
        CapLavaAtMascots(Mutator, GameMode);
    }
    Mutator->ForceNetUpdate();
    FVector GridOrigin;
    int32_t GridSize[3] = {};
    const bool bHasGrid = SupportSystem && SupportSystem->GetGrid(GridOrigin, GridSize);
    UE_LOG(LogFort, Log, TEXT("Food Fight: the restaurants stand %.0f either side of (%.0f, %.0f), the barrier's line nearest storm circle %d's centre (%.0f, %.0f, %.0f off the line), %d team paths; building grid origin %s"),
        Distance, Center.X, Center.Y, SafeZoneIndex, SafeZoneCenter.X, SafeZoneCenter.Y, FMath::Sqrt(FVector::DistSquared(FlatCenter, Center)), TeamPaths.Num(),
        *(bHasGrid ? FString::Printf(L"(%.0f, %.0f, %.0f)", GridOrigin.X, GridOrigin.Y, GridOrigin.Z) : FString(SupportSystem ? L"unknown" : L"none (no structural support system)")));
#endif
}

// The playlist's Fill mutator (Deep Fried's lava), null without one.
static AFortAthenaMutator_Fill* FindFillMutator(AFortGameModeAthena* GameMode)
{
    const TArray<UObject*>* MutatorList = GameMode && AFortAthenaMutator_Fill::StaticClass() ? GameMode->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return nullptr;
    }
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        if (AFortAthenaMutator_Fill* Fill = Cast<AFortAthenaMutator_Fill>(Mutators[Index]))
        {
            return Fill;
        }
    }
    return nullptr;
}

// Deep Fried (a Fill mutator in the playlist): the restaurants' floors ObjectiveZOffset building levels over the ground,
// under ObjectiveMaxSpawnHeight, at one height (ObjectivesSpawnSameHeight) or at most ObjectiveMaxZDiff apart.
static void PlaceFloatingObjectives(const AFortAthenaMutator_Barrier* Mutator, float (&InOutLevelZ)[2])
{
    // The levels stay on the grid: whole levels are taken off or added.
    const float MaxSpawnHeight = AFortAthenaMutator_Barrier::HasObjectiveMaxSpawnHeight() ? static_cast<FScalableFloat&>(Mutator->ObjectiveMaxSpawnHeight).GetValueAtLevel(0.0f) : 0.0f;
    const float MaxZDiff = AFortAthenaMutator_Barrier::HasObjectiveMaxZDiff() ? static_cast<FScalableFloat&>(Mutator->ObjectiveMaxZDiff).GetValueAtLevel(0.0f) : 0.0f;
    const bool bSameHeight = AFortAthenaMutator_Barrier::HasObjectivesSpawnSameHeight() && static_cast<FScalableFloat&>(Mutator->ObjectivesSpawnSameHeight).GetValueAtLevel(0.0f) > 0.0f;
    const int32_t High = InOutLevelZ[0] >= InOutLevelZ[1] ? 0 : 1;
    if (bSameHeight)
    {
        InOutLevelZ[1 - High] = InOutLevelZ[High];
    }
    else if (MaxZDiff > 0.0f && InOutLevelZ[High] - InOutLevelZ[1 - High] > MaxZDiff)
    {
        InOutLevelZ[1 - High] += FMath::CeilToFloat((InOutLevelZ[High] - InOutLevelZ[1 - High] - MaxZDiff) / BuildingLevelHeight) * BuildingLevelHeight;
    }
    for (float& LevelZ : InOutLevelZ)
    {
        if (MaxSpawnHeight > 0.0f && LevelZ > MaxSpawnHeight)
        {
            LevelZ -= FMath::CeilToFloat((LevelZ - MaxSpawnHeight) / BuildingLevelHeight) * BuildingLevelHeight;
        }
    }
    UE_LOG(LogFort, Log, TEXT("Food Fight: the restaurants float at Z %.0f and %.0f (ObjectiveZOffset %.0f levels, at most Z %.0f, %s)"), InOutLevelZ[0], InOutLevelZ[1],
        static_cast<FScalableFloat&>(Mutator->ObjectiveZOffset).GetValueAtLevel(0.0f), MaxSpawnHeight, *(bSameHeight ? FString(L"one height") : FString::Printf(L"at most %.0f apart", MaxZDiff)));
}

// Deep Fried: the lava's cap, LavaLevelRelativeToMascot over the lower mascot (ABuildingFillFloor::SetCapHeight).
static void CapLavaAtMascots(AFortAthenaMutator_Barrier* Mutator, AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    // The lava stops LavaLevelRelativeToMascot (Mutator_Barrier_Lava_C: 100) over the lower mascot: the floor's tick
    // (8.40 0xEACB50) ends its move once it is over CapHeight, and a floor still waiting ends its next step there.
    AFortAthenaMutator_Fill* Fill = FindFillMutator(GameMode);
    AAthenaFillFloor* Floor = Fill ? static_cast<AAthenaFillFloor*>(Fill->LavaFloor) : nullptr;
    float MascotZ = 0.0f;
    bool bFoundMascot = false;
    for (const FBarrierTeamState* State : { &static_cast<FBarrierTeamState&>(Mutator->Team_0_State), &static_cast<FBarrierTeamState&>(Mutator->Team_1_State) })
    {
        AAthenaBarrierObjective* Objective = State->ObjectiveObject;
        USceneComponent* Root = Objective ? Objective->GetRootComponent() : nullptr;
        if (Root && (!bFoundMascot || Root->GetComponentLocation().Z < MascotZ))
        {
            MascotZ = Root->GetComponentLocation().Z;
            bFoundMascot = true;
        }
    }
    if (!Floor || !bFoundMascot || !AFortAthenaMutator_Barrier::HasLavaLevelRelativeToMascot())
    {
        UE_LOG(LogFort, Warning, TEXT("Food Fight: the lava isn't capped (%s)"), !Floor ? L"the Fill mutator has no LavaFloor" : !bFoundMascot ? L"no mascot" : L"no LavaLevelRelativeToMascot in this build");
        return;
    }
    const float CapHeight = MascotZ + static_cast<FScalableFloat&>(Mutator->LavaLevelRelativeToMascot).GetValueAtLevel(0.0f);
    const bool bCapped = Floor->SetCapHeight(CapHeight, true);
    UE_LOG(LogFort, Log, TEXT("Food Fight: the lava %s at Z %.0f (the lower mascot at Z %.0f, the floor at Z %.0f)"), bCapped ? L"stops" : L"can't be capped", CapHeight, MascotZ, static_cast<float>(Floor->FloorZ));
#endif
}

static void SpawnObjective(AFortAthenaMutator_Barrier* Mutator, FBarrierTeamState& TeamState, const FVector& Location, float HeadYaw, int32_t ObjectId)
{
#if WITH_SERVER_CODE
    UWorld* World = Mutator->GetWorld();
    UClass* FlagClass = Mutator->ObjectiveFlag;
    if (!World || !FlagClass)
    {
        return;
    }
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.Owner = Mutator;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    // The restaurant itself isn't turned (the grid's axes); only its mascot's head is.
    FTransform SpawnTransform;
    SpawnTransform.Rotation = FRotator(0.0f, 0.0f, 0.0f).Quaternion();
    SpawnTransform.SetLocation(Location);
    AAthenaBarrierFlag* Flag = Cast<AAthenaBarrierFlag>(World->SpawnActor(FlagClass, &SpawnTransform, SpawnParameters));
    if (!Flag)
    {
        UE_LOG(LogFort, Error, TEXT("Food Fight: team %s's restaurant (%s) couldn't be spawned"), *TeamState.TeamNum.ToString(), *FlagClass->GetName());
        return;
    }
    // SetTeam: from 7.40 a building's team interface reads the replicated TeamIndex, which only SetTeam writes.
    Flag->SetTeam(static_cast<uint8_t>(TeamState.TeamNum));
    Flag->FoodTeam = TeamState.FoodTeam;
    Flag->ForceNetUpdate();
    AAthenaBarrierObjective* Objective = Flag->GetObjectiveActor();
    if (Objective)
    {
        Objective->SetTeam(static_cast<uint8_t>(TeamState.TeamNum));
        Objective->FoodTeam = TeamState.FoodTeam;
        // TeamGenerator_C's OnHeadRotationSet turns the head to HeadRotationYaw + 90 (its mesh faces the side): so it
        // looks along Yaw, at the other team's mascot.
        Objective->HeadRotationYaw = HeadYaw - 90.0f;
        Objective->SetAllowDamage(false);
        Objective->ForceNetUpdate();
        TMulticastDelegate<AAthenaBarrierObjective*>* Destroyed = Objective->GetOnObjectiveDestroyed();
        if (!Destroyed || !Destroyed->AddUObject(Mutator, &AFortAthenaMutator_Barrier::OnObjectiveDestroyed).IsValid())
        {
            UE_LOG(LogFort, Error, TEXT("Food Fight: team %s's mascot can't tell the mutator it is destroyed"), *TeamState.TeamNum.ToString());
        }
    }
    TeamState.ObjectiveFlag = Flag;
    TeamState.ObjectiveObject = Objective;
    TeamState.bRespawnEnabled = true;
    // The HUD's objective bars under the minimap (BarrierObjectiveWidget, UBarrierWidgetBase's update 0x2EC2970) read the
    // restaurants from the game state's MutatorObjectDataArray: each AAthenaBarrierFlag there, the friendly or the enemy
    // one by its team, and its mascot's health. A mutator's objects go in as the build's own add does it (0xD45DD0:
    // AddDefaulted, ObjectId, then MarkItemDirty).
    AFortGameStateAthena* GameState = Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
    if (GameState && AFortGameStateAthena::HasMutatorObjectDataArray())
    {
        FGameplayMutatorObjectDataArray& Objects = GameState->MutatorObjectDataArray;
        FGameplayMutatorObjectData& Data = static_cast<TStructArray<FGameplayMutatorObjectData>&>(Objects.ObjectDataList).AddDefaulted();
        Data.TheObject = reinterpret_cast<UObject*>(Flag);
        Data.ObjectId = ObjectId;
        Objects.MarkItemDirty(Data);
        GameState->ForceNetUpdate();
    }
    if (UWorld* TimerWorld = Mutator->GetWorld())
    {
        TimerWorld->GetTimerManager().SetTimer(TeamState.GetHealthCheckTimerHandle(),
            FTimerDelegate::CreateUObject(Mutator, &AFortAthenaMutator_Barrier::CheckHealthThreshold, static_cast<uint8_t>(TeamState.TeamNum)), HealthCheckRate, true);
    }
    UE_LOG(LogFort, Log, TEXT("Food Fight: team %s's restaurant %s at (%.0f, %.0f, %.0f), facing %.0f; its mascot %s (%g of %g health); %d mutator objects for the HUD"), *TeamState.TeamNum.ToString(),
        *Flag->GetName(), Location.X, Location.Y, Location.Z, HeadYaw, *(Objective ? Objective->GetName() : FString(L"none")),
        Objective ? Objective->GetHealth() : 0.0f, Objective ? Objective->GetMaxHealth() : 0.0f,
        GameState && AFortGameStateAthena::HasMutatorObjectDataArray() ? static_cast<TStructArray<FGameplayMutatorObjectData>&>(static_cast<FGameplayMutatorObjectDataArray&>(GameState->MutatorObjectDataArray).ObjectDataList).Num() : -1);
#endif
}

void AFortAthenaMutator_Barrier::CheckHealthThreshold(uint8_t TeamNum)
{
#if WITH_SERVER_CODE
    UFunction* Function = FindStaticFunction_CheckHealthThreshold();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"TeamNum", TeamNum);
    Params.Call(this);
#endif
}

bool AFortAthenaMutator_Barrier::SetWinningTeam(uint8_t TeamNum)
{
    if (!Member_ObjectiveFlag.IsAvailable())
    {
        return false;
    }
    uint8_t* AfterObjectiveFlag = reinterpret_cast<uint8_t*>(this) + Member_ObjectiveFlag.GetOffsetChecked() + sizeof(void*);
    // The constructor's WinningTeam, no team has won, is EFortTeam's Spectator: 103 up to 7.30, 0 from 7.40's
    // renumbering, where WinningTeam is also a byte instead of an int32.
    const uint8_t Spectator = EFortTeam::GetSpectator();
    if (Spectator == 0)
    {
        // bGameEndsWhenObjectiveIsDestroyed (+0, BeginPlay sets it for a MutatorControlled playlist), WinningTeam (+1),
        // the win's done flag (+2): 7.40 0xDFAF40, 8.51 0x105D530, 9.41 0x123BA00, 10.40 0x12CD460, 11.31 0x1648A00,
        // 12.61 0x1A95740, from the game mode's tick over the mutators (7.40 0xD63C46).
        if (AfterObjectiveFlag[0] > 1 || AfterObjectiveFlag[2] > 1)
        {
            return false;
        }
        if (AfterObjectiveFlag[1] == Spectator)
        {
            AfterObjectiveFlag[1] = TeamNum;
        }
        return true;
    }
    // 6.30: bMutatorControlledWin (+0x380), WinningTeam (+0x384; the constructor's 0xD22B42: mov dword ptr [rbx+384h],
    // 67h), the win's done flag (+0x388).
    const int32_t NoWinningTeam = Spectator == Reflection::InvalidEnumValue ? 103 : Spectator;
    int32_t& WinningTeam = *reinterpret_cast<int32_t*>(AfterObjectiveFlag + 4);
    if (WinningTeam == NoWinningTeam)
    {
        WinningTeam = TeamNum;
        return true;
    }
    return WinningTeam >= EFortTeam::GetHumanPvP_Team1() && WinningTeam < NoWinningTeam;
}

static void SendMutatorEvent(AFortAthenaMutator_Barrier* Mutator, int32_t EventId, int32_t EventParam1)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* GameState = Mutator->GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Mutator->GetWorld()->GetGameState())) : nullptr;
    if (!GameState || !AFortGameStateAthena::HasMutatorEventData())
    {
        return;
    }
    FGameplayMutatorEventData& Event = GameState->MutatorEventData;
    Event.EventId = EventId;
    Event.EventParam1 = EventParam1;
    Event.EventParam2 = 0;
    Event.EventParam3 = 0;
    GameState->ForceNetUpdate();
#endif
}

void AFortAthenaMutator_Barrier::OnObjectiveDestroyed(AAthenaBarrierObjective* Objective)
{
#if WITH_SERVER_CODE
    FBarrierTeamState& Team0 = Team_0_State;
    FBarrierTeamState& Team1 = Team_1_State;
    FBarrierTeamState* Loser = Objective && Team0.ObjectiveObject == Objective ? &Team0 : Objective && Team1.ObjectiveObject == Objective ? &Team1 : nullptr;
    if (!Loser)
    {
        return;
    }
    FBarrierTeamState& Winner = Loser == &Team0 ? Team1 : Team0;
    Loser->bRespawnEnabled = false;
    // Its restaurant's icon goes red: the flag's minimap and compass brushes are FoodDisplayData's Enabled ones while its
    // CurrentState is FlagUp and the Disabled ones (tinted red) otherwise (AAthenaBarrierFlag 0xC48D40, which the
    // mutator's FortGameStateAthena_OnDrawSpecialActorIconsOnMap draws, 0xD2A6B0). Replicated; the clients'
    // OnRep_CurrentState plays the flag's OnStateChange.
    if (AAthenaBarrierFlag* LoserFlag = Loser->ObjectiveFlag)
    {
        LoserFlag->CurrentState = EBarrierFlagState::GetFlagDown();
        LoserFlag->ForceNetUpdate();
    }
    if (UWorld* World = GetWorld())
    {
        // Only this mascot's: where the playlist's WinConditionType doesn't end the match here, the other one plays on, and
        // its CheckHealthThreshold clears its own timer (21.40's OnObjectiveDestroyed, 0x149279150, touches neither).
        World->GetTimerManager().ClearTimer(Loser->GetHealthCheckTimerHandle());
    }
    const bool bWinningTeamSet = SetWinningTeam(static_cast<uint8_t>(Winner.TeamNum));
    ForceNetUpdate();
    SendMutatorEvent(this, 3, static_cast<uint8_t>(Loser->TeamNum));
    UE_LOG(LogFort, Log, TEXT("Food Fight: team %s's mascot is destroyed, team %s wins%s"), *Loser->TeamNum.ToString(), *Winner.TeamNum.ToString(),
        bWinningTeamSet ? L"" : L" (WinningTeam wasn't found: the match won't end)");
#endif
}

bool AFortAthenaMutator_Barrier::BringDownWall(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = GameStateOf(GameMode);
    AAthenaBigBaseWall* const Wall = BigBaseWall;
    UFunction* const Function = FindStaticFunction_OnGamePhaseStepChanged();
    if (!GameState || !Wall || !Function || Wall->BarrierState != EBarrierState::GetBarrierUp())
    {
        return false;
    }
    // AAthenaBigBaseWall::SetWallDropTimer has no UFunction. Its one caller is the mutator's own OnGamePhaseStepChanged
    // (14.40 0x21E08E0), when the storm shrinks in the circle before SafeZonePhaseWhenToBringDownWall, with
    // TimeToBringDownWall (0: at once): asked with this circle as that one, and both put back after.
    FScalableFloat& Phase = SafeZonePhaseWhenToBringDownWall;
    FScalableFloat& Time = TimeToBringDownWall;
    FCurveTableRowHandle& PhaseCurve = Phase.Curve;
    FCurveTableRowHandle& TimeCurve = Time.Curve;
    const float OldPhase = Phase.Value;
    const float OldTime = Time.Value;
    UCurveTable* const OldPhaseTable = PhaseCurve.CurveTable;
    UCurveTable* const OldTimeTable = TimeCurve.CurveTable;
    Phase.Value = static_cast<float>(static_cast<uint8_t>(GameState->SafeZonePhase)) + 1.0f;
    PhaseCurve.CurveTable = nullptr;
    Time.Value = 0.0f;
    TimeCurve.CurveTable = nullptr;
    Reflection::FParams Params(Function, true);
    // 7.40 and 8.51 take the step alone, 14.40 the game state's IFortSafeZoneInterface too, of which it only reads the object.
    if (Function->FindPropertyByName(FName(L"SafeZoneInterface", FNAME_Find)))
    {
        Params.Set(L"SafeZoneInterface", FScriptInterface(reinterpret_cast<UObject*>(GameState), nullptr));
    }
    Params.Set(L"GamePhaseStep", static_cast<uint8_t>(EAthenaGamePhaseStep::GetStormShrinking()));
    Params.Call(this);
    Phase.Value = OldPhase;
    PhaseCurve.CurveTable = OldPhaseTable;
    Time.Value = OldTime;
    TimeCurve.CurveTable = OldTimeTable;
    // SetWallDropTimer waits 10 s at least where it is given a time.
    return Wall->BarrierState != EBarrierState::GetBarrierUp() || Wall->TimeUntilWallComesDown > 0.0f;
#else
    return false;
#endif
}

void AFortAthenaMutator_Barrier::OnWallStartingToComeDown()
{
#if WITH_SERVER_CODE
    SendMutatorEvent(this, 1, 0);
    UE_LOG(LogFort, Log, TEXT("Food Fight: the barrier starts to come down"));
#endif
}

void AFortAthenaMutator_Barrier::OnWallIsDown()
{
#if WITH_SERVER_CODE
    SendMutatorEvent(this, 2, 0);
    for (FBarrierTeamState* State : { &static_cast<FBarrierTeamState&>(Team_0_State), &static_cast<FBarrierTeamState&>(Team_1_State) })
    {
        if (AAthenaBarrierObjective* Objective = State->ObjectiveObject)
        {
            Objective->SetAllowDamage(true);
        }
    }
    UE_LOG(LogFort, Log, TEXT("Food Fight: the barrier is down, the mascots can be damaged"));
#endif
}

uint8_t AFortAthenaMutator_Barrier::FortGameStateAthena_GetRespawnTimeOverride(const AController& Controller, float& OutRespawnTime)
{
#if WITH_SERVER_CODE
    // Up to 14.10 the four Food Fight playlists' RespawnTime is 1.0 x Barrier.RespawnTime. 14.20 pointed it at AthenaGameData
    // instead of the mode's AthenaCompositeGD_Barrier and left it 0.0 x the same row, in these four only (the same up to
    // 15.21). The pawn's death handler (15.20 0x21B4290) starts no respawn at 0, for a player or a bot, though the mutator's
    // own IsRespawningAllowed still says the team respawns. So the row the playlist names answers: 5 s, the mode's own
    // OverrideGameData being loaded over AthenaGameData's 7 s.
    // The build's Barrier has the base class's empty body here, and a stripped override would look the same: that Epic
    // answered from here is a guess.
    if (OutRespawnTime > 0.0f)
    {
        return 0;
    }
    AFortGameStateAthena* const GameState = GetWorld() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetWorld()->GetGameState())) : nullptr;
    UFortPlaylistAthena* const Playlist = GameState && UFortPlaylistAthena::HasRespawnTime() ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist)
    {
        return 0;
    }
    const FScalableFloat& PlaylistTime = Playlist->RespawnTime;
    const FCurveTableRowHandle& Row = PlaylistTime.Curve;
    float RowTime = 0.0f;
    if (!Row.Eval(0.0f, &RowTime, TEXT("AFortAthenaMutator_Barrier::FortGameStateAthena_GetRespawnTimeOverride")) || RowTime <= 0.0f)
    {
        return 0;
    }
    OutRespawnTime = RowTime;
    UE_LOG(LogFort, Log, TEXT("Food Fight: %s respawns after %.1f s, the playlist's own time is 0"), *Controller.GetName(), RowTime);
    return 1;
#else
    return 0;
#endif
}

uint8_t AFortAthenaMutator_Barrier::GetRespawnTimeOverrideHK(AFortAthenaMutator_Barrier* This, const AController* Controller, float* OutRespawnTime)
{
    return Controller && OutRespawnTime ? This->FortGameStateAthena_GetRespawnTimeOverride(*Controller, *OutRespawnTime) : 0;
}

void AFortAthenaMutator_Barrier::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    // Mutator_Barrier_C and Mutator_Barrier_Lava_C run on this class's vtable. Before 12.40 no mutator is asked for the time.
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || !UFortPlaylistAthena::HasRespawnTime() || !Finder::ResolveGetRespawnTimeOverrideLive())
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t Index = Natives::AFortAthenaMutator_GetRespawnTimeOverrideIndex;
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: AFortAthenaMutator_Barrier::FortGameStateAthena_GetRespawnTimeOverride has a body in this build, left alone"));
        return;
    }
    Hooks::SwapVTable(L"AFortAthenaMutator_Barrier::FortGameStateAthena_GetRespawnTimeOverride", VTable, Index, reinterpret_cast<void*>(&GetRespawnTimeOverrideHK));
#endif
}

