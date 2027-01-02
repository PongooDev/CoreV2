#pragma once

#include "Math/Box.h"
#include "Math/Vector.h"

#include "Containers/UnrealString.h"

class AActor;
class ANavigationData;
class UWorld;

// Core's backport of 8.30's Battle Royale navigation (UAthenaNavSystem, UAthenaNavSystemConfig, CoreV2 #233): 3.0's
// Athena_Terrain has no navmesh, no NavMeshBoundsVolume and no nav data (Athena-Bots-Plan.md 2.4), and a full-island
// build would stall the server (the Zone freezes, #16 / #29), so the navmesh is generated at runtime only in the tiles
// around navigation invokers, as 8.30's bUseNavigationInvokers does: each player bot's pawn is one.
//
// 3.0 has no UAthenaNavSystem, and Core can't add UClasses: this is a Core type named after Epic's, driving the world's
// own UNavigationSystem (UFortNavSystem) through its reflected members and UFunctions. Nothing is hooked.
//
// The navmesh's tiles are cached per build, map and agent (Core's, CoreV2 #233; 26.20 cooks the island's navmesh
// instead): each tile the engine builds for the base map is saved to a file beside Core.dll, the next matches add the
// saved tiles to their navmesh (dtNavMesh::addTile) and keep the ones around the bots in the generator's active tiles,
// so the engine only builds tiles nobody has saved yet, and the ones a structure changed (its own dirty areas).
class UAthenaNavSystem
{
public:
    // Once per match, when the bots need navigation: the invoker-only flag, one NavMeshBoundsVolume over the island,
    // the octree unlocked and populated, a navmesh for the player-sized agent, and the initial build lock released (its
    // RebuildAll only marks the invokers' tiles). False when the build's navigation can't be set up this way; the bots
    // steer without it.
    // BotGoalBounds: everything the bots go to; the island's bounds volume adds an invoker's reach around it.
    static bool InitializeForBots(UWorld* World, const FBox& BotGoalBounds);
    static bool IsInitialized();
    // A new match (its world is new: the server reloads the map after a match): the last world's navigation is gone
    // with it (UWorld::CleanupWorld cleans up its navigation system), so the next match sets its own up. The cached
    // tiles stay in memory for it.
    static void ResetForNewMatch();
    // Each frame: once the navmesh is registered, the octree is populated, the initial build lock released and the tile
    // cache's file read on a worker thread; then the tile cache: cached tiles added, the bots' cached tiles kept active,
    // new tiles saved.
    static void Tick(UWorld* World);

    // A structure was built, edited or destroyed at Actor (Core's building and harvesting code): the cached tiles under
    // it are out of date for this match, so the engine builds them again when a bot comes near, and none of them is
    // saved as the base map's. Near a bot the engine's own dirty area rebuilds them anyway.
    static void AddDirtyArea(const AActor* Actor);

    // The navmesh the bots path on, once registered with the navigation system.
    static ANavigationData* GetNavData(UWorld* World);

    // 8.30's AAthenaNavInvokerBox / RegisterNavGenerationObserver: navigation is generated around Invoker while it lives.
    static void RegisterNavigationInvoker(AActor* Invoker);

    // UNavigationSystem::ProjectPointToNavigation on the bots' navmesh: the nearest navmesh point within Extent of Point,
    // or false when there is none there (no tile built yet, or inside geometry).
    static bool ProjectPointToNavigation(UWorld* World, const FVector& Point, FVector& OutLocation, const FVector& Extent);
    // The same within the navmesh's default query extent (UNavigationSystem::ProjectPointToNavigation's INVALID_NAVEXTENT
    // default), the one the engine's path search projects a path's start and end with.
    static bool ProjectPointToNavigation(UWorld* World, const FVector& Point, FVector& OutLocation);
    // Whether there is navmesh under Location (its tile is built).
    static bool IsOnNavMesh(UWorld* World, const FVector& Location);

    // 11.00+ Creative: the world's UAthenaNavSystem (the playlist level's config override) spawns its agents' missing
    // navigation data when it has none, for its invokers to build tiles on. See the definition.
    static void SpawnMissingInvokerNavigationData(UWorld* World);

    // 13.00+: the client paks hold no navigation data for the island (most likely server-cooked), so a world whose
    // UAthenaNavSystem has none when the bot manager comes gets the engine's SpawnMissingNavigationData for its agents, built
    // around Epic's bots first (RegisterPlayerBotNavigationInvoker), then over the whole island. False when nothing was spawned (data already
    // there, an older build, or a failure, which logs an error). See the definition.
    static bool SpawnMissingPlayerBotNavigationData(UWorld* World);
    // Whether the world's navigation data is the one above: tiles made in the match.
    static bool HasGeneratedPlayerBotNavigationData(UWorld* World);
    // Whether a tile of that data around Location, as far as a bot's tiles reach, is still to be asked for or waits for its job.
    static bool IsBuildingPlayerBotTilesAt(UWorld* World, const FVector& Location);
    // How much of that data's tiles in an area have been asked for so far, 0 to 1. 1 when no island is being built.
    static float GetPlayerBotTilesShare(UWorld* World, const FBox& Area);
    // One of Epic's bots (player bot or henchman), configured with its pawn, or a far point of its patrol path: the spawned
    // navigation data's tiles around it are built first. Nothing where SpawnMissingPlayerBotNavigationData spawned nothing.
    static void RegisterPlayerBotNavigationInvoker(AActor* Pawn);
    // The same for a creature of the living world, whose tiles come right after the bots' (nothing where the build has its own).
    static void RegisterCreatureNavigationInvoker(AActor* Creature);
    // A henchman's patrol path: the points further from the one before or after than the tiles around the henchman reach
    // get tiles of their own, or the move there finds no goal and never starts. How many did. Same condition as above.
    static int32_t RegisterPatrolPathNavigationInvokers(const TArray<AActor*>& PatrolPoints);

    // 12.00+: the initial navigation lock UAthenaNavSystem releases at the match's start, released with the build's own
    // RemoveNavigationLocks if it is still on once bMatchStarted; the lock state is logged with When. See the definition.
    static void RemoveNavigationLocks(UWorld* World, bool bMatchStarted, const wchar_t* When);
    // How many tiles the navigation data Core had spawned for the bots has built, waiting and active, for the logs.
    static FString DescribePlayerBotTiles(UWorld* World);

    // For the log: the world's navigation system, its main navigation data and every registered one with its
    // RuntimeGeneration, and its invoker and auto-spawn settings.
    static FString DescribeNavigationData(UWorld* World);
    // For the log: each supported agent's default query extent and the island margin its navmesh tiles give.
    static FString DescribeQueryExtents(UWorld* World);
};
