#pragma once

#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPoiVolume;
class UFunction;
class UWorld;

// Battle Royale's POI manager (3.0). AFortGameModeAthena::InitGame spawns it (the game mode keeps it unreflected at
// +0xBE8); HandleMatchHasStarted calls its InitalizePoiManger (3.0 0x9EE480), which puts every AFortPoiVolume in
// AllPoiVolumes and the ones ShouldTickUpdate says are small in SmallTickUpdatedPoi. Its tick (0xA05A70) tests up to
// MaxNumTestsPerFrame players a frame, round robin (TestPlayerIndex), against SmallTickUpdatedPoi
// (AFortPoiVolume::CheckPawnOverlap: tags the pawn, sends Visit). The stat senders (Interact, Land, eliminations) ask
// the game mode for a pawn's location tags (its virtual at slot 0x141, 0x9AD110), which asks GetTagsForPawnLocation
// (0x9EB7C0) to test AllPoiVolumes.
class AFortPoiManager : public AActor
{
    DefineUnrealClass(AFortPoiManager, FortniteGame)

public:
    DefineUProperty(TArray<AFortPoiVolume*>, SmallTickUpdatedPoi)
    DefineUProperty(TArray<AFortPoiVolume*>, AllPoiVolumes)
    DefineUProperty(int32_t, MaxNumTestsPerFrame)
    // 11.00: the volumes InitializePoiManager (IDA 13337: 0x...9804E10, from AFortGameModeAthena::OnPlaylistDataLoaded)
    // found large, which BuildPOIGrid (0x...97F9C80) puts on the manager's 2D grid instead of the tick's list.
    DefineOptionalUProperty(TArray<AFortPoiVolume*>, LargePoiVolumes)

    // The manager has the list of large volumes (5.0+); 11.00's tests them on its grid, not in its tick.
    static bool HasPoiGrid() { return StaticClass() && Member_LargePoiVolumes.IsAvailable(); }

    static AFortPoiManager* Get(UWorld* World);

    // Once the match has started and InitalizePoiManger has listed the volumes, puts the volumes Core shaped in
    // SmallTickUpdatedPoi by ShouldTickUpdate's own test on their shape, as long as World's manager is there: from the
    // game mode's OnHandleMatchHasStarted (HandleMatchHasStarted), bound here.
    static void WatchInitialization(UWorld* World);

    // Core's: the fix above, once. The game mode's OnHandleMatchHasStarted calls it through Core's native of the same
    // name (execHandleMatchHasStarted), after AFortGameModeAthena::HandleMatchHasStarted's InitalizePoiManger.
    void HandleMatchHasStarted();

    // Adds HandleMatchHasStarted's native to the class at boot, for OnHandleMatchHasStarted to call.
    static void HookNatives();

private:
    DECLARE_FUNCTION(execHandleMatchHasStarted);
    static inline UFunction* HandleMatchHasStartedFunction = nullptr;
};
