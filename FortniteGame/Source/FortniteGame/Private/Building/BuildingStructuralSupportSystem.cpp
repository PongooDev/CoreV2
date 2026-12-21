#include "pch.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "AI/Navigation/FortNavigationGraph.h"
#include "Building/BuildingSMActor.h"
#include "Containers/Array.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "Hooks.h"
#include "Log.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

// 5.0+ added MinCellZ (the grid origin's Z is 384 * MinCellZ; 1.1-4.5 hard-code -3840). It is passed on every build:
// the six-argument function never reads the seventh slot.
static void (*InitializeGridOG)(UBuildingStructuralSupportSystem* This, const FVector* GridCenter, int32_t TileCells, int32_t TilesX, int32_t TilesY, int32_t CellsZ, int32_t MinCellZ) = nullptr;

// The grid's query by class (4.4+), and by actor (3.5+). Neither is on every build, so they are looked up, not declared.
static UFunction* CanAddBuildingActorClassToGridFunction()
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.BuildingStructuralSupportSystem:CanAddBuildingActorClassToGrid");
    return Function;
}

static UFunction* K2CanAddBuildingActorToGridFunction()
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.BuildingStructuralSupportSystem:K2_CanAddBuildingActorToGrid");
    return Function;
}

bool UBuildingStructuralSupportSystem::HasCanAddBuildingActorToGrid()
{
    return CanAddBuildingActorClassToGridFunction() || K2CanAddBuildingActorToGridFunction();
}

EFortStructuralGridQueryResults::Type UBuildingStructuralSupportSystem::CanAddBuildingActorClassToGrid(UObject* WorldContextObject, UClass* BuildingSMActorClassToCheck, const FVector& Location,
    const FRotator& Rotation, bool bMirrored, TArray<ABuildingActor*>* OutExistingBuildings, bool bAllowStaticOverlap) const
{
    // 5.40's (0xD22670): the class's default object, a building SM actor's, asked through CanAddBuildingActorToGrid
    // (0xD22780) at its GetStructuralGridWorldLocation for Location and Rotation. 3.5 to 4.2 reflect only that query by
    // actor (K2_CanAddBuildingActorToGrid, CanAddBuildingActorToGrid itself, 5.40 0x1388950), so the default object is
    // asked there at the place on the grid the 4.4+ function works out.
    ABuildingActor* DefaultObject = BuildingSMActorClassToCheck && BuildingSMActorClassToCheck->IsChildOf(ABuildingSMActor::StaticClass()) ? static_cast<ABuildingActor*>(BuildingSMActorClassToCheck->GetDefaultObject()) : nullptr;
    UFunction* ByClass = CanAddBuildingActorClassToGridFunction();
    UFunction* Function = ByClass ? ByClass : K2CanAddBuildingActorToGridFunction();
    if (!DefaultObject || !Function)
    {
        return EFortStructuralGridQueryResults::InvalidActor;
    }
    Reflection::FParams Params(Function, true);
    uint8_t* Result = Params.Get<uint8_t>(L"ReturnValue");
    const bool bSet = Result && Params.Set(L"WorldContextObject", WorldContextObject)
        && (ByClass ? Params.Set(L"BuildingSMActorClassToCheck", BuildingSMActorClassToCheck) : Params.Set(L"ActorToCheck", DefaultObject))
        && Params.Set(L"Location", ByClass ? Location : DefaultObject->GetStructuralGridWorldLocation(&Location, &Rotation)) && Params.Set(L"Rotation", Rotation) && Params.Set(L"bMirrored", bMirrored)
        && Params.Set(L"bAllowStaticOverlap", bAllowStaticOverlap);
    if (!bSet || !Params.Call(const_cast<UBuildingStructuralSupportSystem*>(this)))
    {
        return EFortStructuralGridQueryResults::InvalidActor;
    }
    if (OutExistingBuildings)
    {
        *OutExistingBuildings = Params.Take<TArray<ABuildingActor*>>(ByClass ? L"OutExistingBuildings" : L"ExistingBuildings");
    }
    return static_cast<EFortStructuralGridQueryResults::Type>(*Result);
}

static UFunction* K2GetGridBoxFromWorldLocFunction()
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.BuildingStructuralSupportSystem:K2_GetGridBoxFromWorldLoc");
    return Function;
}

// Before 3.5 the native is unreflected and called directly by its users; it is found from GridOrigin (resolved with the
// navigation graph's natives), so it is looked up once that offset is known.
static bool ResolveGetGridBoxFromWorldLoc()
{
    static bool bTried = false;
    if (!bTried && Natives::UBuildingStructuralSupportSystem_GridOrigin >= 0)
    {
        bTried = true;
        Natives::UBuildingStructuralSupportSystem_K2_GetGridBoxFromWorldLoc = reinterpret_cast<decltype(Natives::UBuildingStructuralSupportSystem_K2_GetGridBoxFromWorldLoc)>(
            Finder::BuildingStructuralSupportSystemGetGridBoxFromWorldLoc(Natives::UBuildingStructuralSupportSystem_GridOrigin));
    }
    return Natives::UBuildingStructuralSupportSystem_K2_GetGridBoxFromWorldLoc != nullptr;
}

// Fallback where the pre-3.5 native isn't found: its body (1.8.2 CL-3741772 0x4CAFE0, 3.5.2 CL-4008490 0xAFBBF0, the
// same) followed from GridOrigin. The cell centre is GridOrigin plus RoundToInt((Loc - GridOrigin) / 512) cells in X and
// Y, the level GridOrigin.Z plus FloorToInt((Z - GridOrigin.Z) / 384) levels, the box the cell's 512 x 512 x 384 around
// it. CoreV2 #706: without it, 1.x-3.3 bots built on cells from the world origin and the ground's height.
static FBox GridBoxFromGridOrigin(const UBuildingStructuralSupportSystem* SupportSystem, const FVector& WorldLocation)
{
    constexpr float CellSizeXY = 512.0f;
    constexpr float CellSizeZ = 384.0f;
    FVector GridOrigin;
    int32_t GridSize[3] = {};
    if (!SupportSystem->GetGrid(GridOrigin, GridSize))
    {
        return FBox();
    }
    const FVector Center(GridOrigin.X + static_cast<float>(FMath::RoundToInt((WorldLocation.X - GridOrigin.X) / CellSizeXY)) * CellSizeXY,
        GridOrigin.Y + static_cast<float>(FMath::RoundToInt((WorldLocation.Y - GridOrigin.Y) / CellSizeXY)) * CellSizeXY,
        GridOrigin.Z + static_cast<float>(FMath::FloorToInt((WorldLocation.Z - GridOrigin.Z) / CellSizeZ)) * CellSizeZ + CellSizeZ * 0.5f);
    const FVector HalfCell(CellSizeXY * 0.5f, CellSizeXY * 0.5f, CellSizeZ * 0.5f);
    return FBox(Center - HalfCell, Center + HalfCell);
}

FBox UBuildingStructuralSupportSystem::K2_GetGridBoxFromWorldLoc(const FVector& WorldLocation) const
{
    UFunction* Function = K2GetGridBoxFromWorldLocFunction();
    if (!Function)
    {
        if (ResolveGetGridBoxFromWorldLoc())
        {
            FBox Box;
            Natives::UBuildingStructuralSupportSystem_K2_GetGridBoxFromWorldLoc(this, &Box, &WorldLocation);
            return Box;
        }
        return GridBoxFromGridOrigin(this, WorldLocation);
    }
    Reflection::FParams Params(Function);
    FBox* Box = Params.Get<FBox>(L"ReturnValue");
    if (!Box || !Params.Set(L"WorldLocation", WorldLocation) || !Params.Call(const_cast<UBuildingStructuralSupportSystem*>(this)))
    {
        return FBox();
    }
    return *Box;
}

bool UBuildingStructuralSupportSystem::K2_GetGridIndicesFromWorldLoc(const FVector& WorldLoc, FBuildingSupportCellIndex& OutGridIndices)
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.BuildingStructuralSupportSystem:K2_GetGridIndicesFromWorldLoc");
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    const bool* ReturnValue = Params.Get<bool>(L"ReturnValue");
    const FBuildingSupportCellIndex* Indices = Params.Get<FBuildingSupportCellIndex>(L"OutGridIndices");
    if (!ReturnValue || !Indices || !Params.Set(L"WorldLoc", WorldLoc) || !Params.Call(this) || !*ReturnValue)
    {
        return false;
    }
    OutGridIndices = *Indices;
    return true;
}

bool UBuildingStructuralSupportSystem::K2_GetWorldLocFromGridIndices(const FBuildingSupportCellIndex& GridIndices, FVector& OutWorldLoc) const
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.BuildingStructuralSupportSystem:K2_GetWorldLocFromGridIndices");
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    const bool* ReturnValue = Params.Get<bool>(L"ReturnValue");
    const FVector* Location = Params.Get<FVector>(L"OutWorldLoc");
    if (!ReturnValue || !Location || !Params.Set(L"GridIndices", GridIndices) || !Params.Call(const_cast<UBuildingStructuralSupportSystem*>(this)) || !*ReturnValue)
    {
        return false;
    }
    OutWorldLoc = *Location;
    return true;
}

UBuildingStructuralSupportSystem* UBuildingStructuralSupportSystem::GetCurrent(const UObject* WorldContextObject)
{
    UObject* const Context = const_cast<UObject*>(WorldContextObject);
    UWorld* const World = !Context ? nullptr : Cast<UWorld>(Context) ? Cast<UWorld>(Context) : Context->GetWorld();
    AFortGameStateZone* const GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? static_cast<UBuildingStructuralSupportSystem*>(GameState->StructuralSupportSystem) : nullptr;
}

bool UBuildingStructuralSupportSystem::GetGrid(FVector& OutOrigin, int32_t OutSize[3]) const
{
    if (Natives::UBuildingStructuralSupportSystem_GridSize < 0 || Natives::UBuildingStructuralSupportSystem_GridOrigin < 0)
    {
        return false;
    }
    const uint8_t* Base = reinterpret_cast<const uint8_t*>(this);
    const int32_t* Size = reinterpret_cast<const int32_t*>(Base + Natives::UBuildingStructuralSupportSystem_GridSize);
    OutOrigin = *reinterpret_cast<const FVector*>(Base + Natives::UBuildingStructuralSupportSystem_GridOrigin);
    for (int32_t Axis = 0; Axis < 3; ++Axis)
    {
        OutSize[Axis] = Size[Axis];
    }
    return OutSize[0] > 0 && OutSize[1] > 0 && OutSize[2] > 0;
}

bool UBuildingStructuralSupportSystem::GetGridBounds(FBox& OutBounds) const
{
    static const ptrdiff_t GridBounds = []() -> ptrdiff_t
    {
        // GridOrigin (12 bytes) is followed by GridBounds on every build that has the field; the offset is taken only
        // when the graph's OnWorldInitialized reads it there: movups xmm0, [reg+GridOrigin+0Ch] (0F 10, mod 10).
        const ptrdiff_t Expected = Natives::UBuildingStructuralSupportSystem_GridOrigin >= 0 ? Natives::UBuildingStructuralSupportSystem_GridOrigin + 12 : -1;
        const std::vector<uintptr_t> Refs = Finder::StringRefs(L"AFortNavigationGraph::OnWorldInitialized time:%.3fms memory:%.1fkB");
        const uintptr_t WorldInit = Refs.size() == 1 ? Finder::FunctionStart(Refs[0]) : 0;
        for (uintptr_t Site = WorldInit; Expected >= 0 && WorldInit && Site + 7 <= WorldInit + 0x140; ++Site)
        {
            const uint8_t* Code = reinterpret_cast<const uint8_t*>(Site);
            if (Code[0] == 0x0F && Code[1] == 0x10 && (Code[2] & 0xC7) != 0x84 && (Code[2] & 0xC0) == 0x80 && *reinterpret_cast<const int32_t*>(Code + 3) == Expected)
            {
                UE_LOG(LogFortBuilding, Log, TEXT("Finder: UBuildingStructuralSupportSystem::GridBounds +0x%llX (read by AFortNavigationGraph::OnWorldInitialized +0x%llX)"), Expected, Site - Finder::ImageBase());
                return Expected;
            }
        }
        UE_LOG(LogFortBuilding, Log, TEXT("Finder: UBuildingStructuralSupportSystem::GridBounds not found (OnWorldInitialized %s)"), (WorldInit != 0) ? TEXT("true") : TEXT("false"));
        return -1;
    }();
    if (GridBounds < 0)
    {
        return false;
    }
    OutBounds = *reinterpret_cast<const FBox*>(reinterpret_cast<const uint8_t*>(this) + GridBounds);
    return OutBounds.IsValid != 0;
}

void UBuildingStructuralSupportSystem::InitializeGrid(const FVector* GridCenter, int32_t TileCells, int32_t TilesX, int32_t TilesY, int32_t CellsZ, int32_t MinCellZ)
{
    InitializeGridOG(this, GridCenter, TileCells, TilesX, TilesY, CellsZ, MinCellZ);

#if WITH_SERVER_CODE
    FVector GridOrigin;
    int32_t GridSize[3] = {};
    // Core's graph from the grid's layout on (hooked only where the build strips AFortNavigationGraph::OnWorldInitialized,
    // see Hook): the buildings registered from here fill its cells.
    if (!NavGraph && !AFortNavigationGraph::IsOnWorldInitializedIntact() && GetGrid(GridOrigin, GridSize))
    {
        UWorld* World = GetWorld();
        if (AFortNavigationGraph* Graph = AFortNavigationGraph::FindOrSpawn(World ? World : static_cast<UWorld*>(GWorld)))
        {
            Graph->InitializeCells(this);
        }
    }
    // Before 3.5 the grid box comes from the build's own unreflected native; checked once against the computation the
    // fallback uses, at the grid's origin, a half-cell tie and a few places around it (1.7.2 and 2.4.2: same at all five).
    static bool bCompared = false;
    if (!bCompared && !K2GetGridBoxFromWorldLocFunction() && ResolveGetGridBoxFromWorldLoc() && GetGrid(GridOrigin, GridSize))
    {
        bCompared = true;
        const FVector Samples[] = { GridOrigin, GridOrigin + FVector(256.0f, -256.0f, 384.0f), GridOrigin + FVector(1000.3f, -777.7f, 500.0f),
            GridOrigin + FVector(-3000.5f, 4100.2f, -100.0f), GridOrigin + FVector(70123.4f, 51234.9f, 2345.6f) };
        int32_t Mismatches = 0;
        for (const FVector& Sample : Samples)
        {
            const FBox Game = K2_GetGridBoxFromWorldLoc(Sample);
            const FBox Core = GridBoxFromGridOrigin(this, Sample);
            const bool bSame = Game.Min.X == Core.Min.X && Game.Min.Y == Core.Min.Y && Game.Min.Z == Core.Min.Z && Game.Max.X == Core.Max.X && Game.Max.Y == Core.Max.Y
                && Game.Max.Z == Core.Max.Z && Game.IsValid == Core.IsValid;
            Mismatches += bSame ? 0 : 1;
            UE_LOG(LogFortBuilding, Verbose, TEXT("K2_GetGridBoxFromWorldLoc(%.1f, %.1f, %.1f): game's (%.1f, %.1f, %.1f)-(%.1f, %.1f, %.1f), fallback's (%.1f, %.1f, %.1f)-(%.1f, %.1f, %.1f) %s"),
                Sample.X, Sample.Y, Sample.Z, Game.Min.X, Game.Min.Y, Game.Min.Z, Game.Max.X, Game.Max.Y, Game.Max.Z, Core.Min.X, Core.Min.Y, Core.Min.Z, Core.Max.X, Core.Max.Y, Core.Max.Z,
                bSame ? TEXT("same") : TEXT("DIFFERENT"));
        }
        UE_LOG(LogFortBuilding, Log, TEXT("K2_GetGridBoxFromWorldLoc: the game's native and the fallback differ at %d of %d places"), Mismatches, static_cast<int32_t>(UE_ARRAY_COUNT(Samples)));
    }
    // CanAddBuildingActorClassToGrid asks the building's GetStructuralGridWorldLocation on 3.5 to 4.2 (4.4+'s native
    // asks it itself); its slot is found once here, before the first query, where the hook runs (otherwise at first use).
    if (HasCanAddBuildingActorToGrid())
    {
        ABuildingActor::ResolveGetStructuralGridWorldLocation();
    }
#endif
}

void UBuildingStructuralSupportSystem::Hook()
{
    if (!AFortNavigationGraph::ResolveNatives())
    {
        return;
    }
    // Epic's InitializeGrid (21.40 0x1496E8D30, called by AFortWorldManager::Initialize / InitializeBuildingSys) only lays
    // the grid out and ends with OnGridInitializedEvent's Broadcast (12.61 0xFFFF80099ACA0090, support system +0x3A8;
    // 1.7.2's 0x7FF74EB92CA0 has none). The graph is laid out by AFortNavigationGraph::OnWorldInitialized (21.40
    // 0x153529350), whose only caller is UFortNavSystem::PrepareBoundsAndUnlock: it copies the grid's bounds, loads the
    // terrain and has UBuildingStructuralSupportSystem::PopulateNavigationGraph (0x1496F06C0) replay the buildings. Where
    // the build keeps that body the game does all of it and InitializeGrid, intact, is not hooked. Only where it is
    // stripped (1.7.2: no broadcast and no PopulateNavigationGraph caller to bind or call) does Core lay its graph out
    // here, so the buildings registered from then on fill the cells.
    if (AFortNavigationGraph::IsOnWorldInitializedIntact())
    {
        UE_LOG(LogFortBuilding, Log, TEXT("UBuildingStructuralSupportSystem::InitializeGrid not hooked: the game's AFortNavigationGraph::OnWorldInitialized lays the graph out"));
        return;
    }
    Hooks::Detour(L"UBuildingStructuralSupportSystem::InitializeGrid", reinterpret_cast<void*>(Natives::UBuildingStructuralSupportSystem_InitializeGrid), &InitializeGridHK, &InitializeGridOG);
}

void UBuildingStructuralSupportSystem::InitializeGridHK(UBuildingStructuralSupportSystem* This, const FVector* GridCenter, int32_t TileCells, int32_t TilesX, int32_t TilesY, int32_t CellsZ, int32_t MinCellZ)
{
    This->InitializeGrid(GridCenter, TileCells, TilesX, TilesY, CellsZ, MinCellZ);
}
