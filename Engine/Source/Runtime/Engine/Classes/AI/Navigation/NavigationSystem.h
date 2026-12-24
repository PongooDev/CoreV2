#pragma once

#include "AI/Navigation/NavigationData.h"
#include "Misc/StringAssetReference.h"
#include "ObjectLayout.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"

namespace ENavigationBuildLock
{
    enum Type
    {
        NoUpdateInEditor = 1 << 1,
        InitialLock = 1 << 2,
        Custom = 1 << 3,
    };
}

class ANavMeshBoundsVolume;
class UWorld;

namespace FNavigationSystemRunMode
{
    enum Type : uint8_t
    {
        InvalidMode,
        GameMode,
        EditorMode,
        SimulationMode,
        PIEMode,
    };
}

// 4.2 (UE 4.20, Engine's AI/NavigationSystemConfig.h): what a world's navigation system is made from, the world
// settings' NavigationSystemConfig. Older builds have neither (StaticClass is null): GEngine's NavigationSystemClass.
class UNavigationSystemConfig : public UObject
{
    DefineUnrealClass(UNavigationSystemConfig, Engine)

public:
    // The class CreateAndConfigureNavigationSystem makes (an FSoftClassPath).
    DefineUProperty(FStringAssetReference, NavigationSystemClass)
};

// 4.2's NavigationSystem module config (UNavigationSystemV1::Configure reads it): whether the system spawns the agents'
// navigation data by itself. 8.30's Battle Royale one is UAthenaNavSystemConfig, a subclass (4.2 has it too).
class UNavigationSystemModuleConfig : public UNavigationSystemConfig
{
    DefineUnrealClass(UNavigationSystemModuleConfig, NavigationSystem)

public:
    DefineBitfieldUProperty(bAutoSpawnMissingNavData)
};

// 4.2 (UE 4.20, Engine's AI/NavigationSystemBase.h).
namespace FNavigationSystem
{
    // UEngine::LoadMap's call once the world's actors are initialized: when the world has no navigation system, one
    // made from the world settings' NavigationSystemConfig (none without a config), then, with bInitializeForWorld, its
    // InitializeForWorld(World, RunMode). False when the engine function wasn't found.
    bool AddNavigationSystemToWorld(UWorld& WorldOwner, FNavigationSystemRunMode::Type RunMode = FNavigationSystemRunMode::InvalidMode, bool bInitializeForWorld = true);
}

class UNavigationSystem : public UObject
{
    // 4.2 takes UE 4.20's NavigationSystem module: the class is UNavigationSystemV1 there (Engine keeps a stub
    // UNavigationSystem with none of its members).
    DefineMovedRenamedUnrealClass(UNavigationSystem, Engine, UNavigationSystemV1, NavigationSystem)
    DefineNativeMember(uint8_t, NavBuildingLockFlags, UNavigationSystem_NavBuildingLockFlags)
    DefineNativeMember(uint8_t, NavOctreeLockFlags, UNavigationSystem_bNavOctreeLock)
    DefineUFunction(OnNavigationBoundsUpdated)
    DefineUFunction(IsNavigationBeingBuilt)
    DefineUFunction(RegisterNavigationInvoker)
    DefineUFunction(K2_ProjectPointToNavigation)
    // UE 4.16 to 4.18's (1.1 to 1.9.1) only projection for scripts, which 4.19 (1.10) deprecated for K2_ProjectPointToNavigation.
    DefineUFunction(ProjectPointToNavigation)
    DefineUFunction(FindPathToLocationSynchronously)
    DefineUStructArrayProperty(FNavDataConfig, SupportedAgents)
    DefineUProperty(ANavigationData*, MainNavData)
    DefineUProperty(TArray<ANavigationData*>, NavDataSet)
    // Navigation generated only in tiles around the registered invokers (read when a navmesh makes its generator), and
    // whether the system spawns the agents' navigation data by itself once there are navigation bounds.
    DefineBitfieldUProperty(bGenerateNavigationOnlyAroundNavigationInvokers)
    DefineBitfieldUProperty(bAutoCreateNavigationData)
    // ENavDataGatheringModeConfig: 1 Instant, 2 Lazy (geometry gathered when a tile is built).
    DefineUProperty(uint8_t, DataGatheringMode)

public:
    // The main navigation data, what an agent with no data of its own falls back to (null on a build that doesn't
    // reflect MainNavData).
    ANavigationData* GetDefaultNavDataInstance() const { return Member_MainNavData.IsAvailable() ? static_cast<ANavigationData*>(MainNavData) : nullptr; }
    bool IsNavigationBuildingLocked() const { return NavBuildingLockFlags != 0; }
    void RemoveNavigationBuildLock(uint8_t Flags);
    void ReleaseInitialBuildingLock();
    void RebuildAll(bool bIsLoadTime = false);
    bool IsNavigationOctreeLocked() const { return (NavOctreeLockFlags & 1) != 0; }
    void SetNavigationOctreeLock(bool bLock) { NavOctreeLockFlags = static_cast<uint8_t>((NavOctreeLockFlags & ~1) | (bLock ? 1 : 0)); }
    void ConditionalPopulateNavOctree();
    void OnNavigationBoundsUpdated(ANavMeshBoundsVolume* NavVolume);
    void RequestRegistration(ANavigationData* NavData, bool bTriggerRegistrationProcessing = true);
    // Spawns navigation data for every supported agent the world has none for (each of the agents' class, unless its
    // default can't be spawned on rebuild or is static) and queues it for registration. The build's own virtual.
    void SpawnMissingNavigationData();
    // Registers the queued navigation data now and picks the main one (GetDefaultNavDataInstance). The build's own.
    void ProcessRegistrationCandidates();
    static bool CanSpawnMissingNavigationData();

    // An actor around which navigation is generated (TileGenerationRadius) and kept (TileRemovalRadius), while it lives.
    void RegisterNavigationInvoker(AActor* Invoker, float TileGenerationRadius, float TileRemovalRadius);

    static bool IsNavigationBeingBuilt(UObject* WorldContextObject);
    // UEngine::LoadMap's call once the world's actors are initialized: CreateNavigationSystem when the world has no
    // navigation system (GEngine's NavigationSystemClass, if the world settings' bEnableNavigationSystem is on), then
    // its OnWorldInitDone(Mode). False when the engine function wasn't found.
    static bool InitializeForWorld(UWorld* World, FNavigationSystemRunMode::Type Mode);
    // The point on the navigation data within QueryExtent of Point, or false when there is none there (no tile yet).
    // From 1.10 (UE 4.19); false on older builds, which don't have it.
    static bool K2_ProjectPointToNavigation(UObject* WorldContextObject, const FVector& Point, FVector& ProjectedLocation, ANavigationData* NavData, const FVector& QueryExtent);
    // The older one (UE 4.16's, 1.7.2 0x2A57150 and 1.8 0x2AD4610 build its reflection, its context parameter named
    // WorldContext): the point on the navigation data within
    // QueryExtent of Point, or Point itself when there is none there. Point too where the build doesn't reflect it.
    static FVector ProjectPointToNavigation(UObject* WorldContextObject, const FVector& Point, ANavigationData* NavData, const FVector& QueryExtent);
    // A synchronous search from PathStart to PathEnd on NavData: whether a whole path exists (UNavigationPath's IsValid and
    // not IsPartial). False too where the build reflects no such search, or the system has no main navigation data.
    static bool HasCompletePath(UObject* WorldContextObject, const FVector& PathStart, const FVector& PathEnd, ANavigationData* NavData);
};
