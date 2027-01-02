#pragma once

#include "Building/BuildingSMActor.h"
#include "Containers/Array.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class AAthenaCreativeRift;
class ABuildingRift;
class USceneComponent;

// 10.10 (CL-7955722) splits the Creative creature spawner: ABuildingProp_DeimosSpawner (its knobs) derives from this
// prop, which spawns and destroys the rift. Its own virtuals follow MinigameEnded_Implementation (21.40's order, 10.10's
// slots): DestroyRift 0x1C8, PopulateOverrideAssets 0x1C9, OnOverrideAssetsLoaded 0x1CA, NotifyAIPawnSpawned 0x1CB,
// NotifyAIPawnDespawned 0x1CC, GetSpawnPosition 0x1CD, GetSpawnRotation 0x1CE (10.31 adds NotifyAIPawnKilled 0x1CD
// before GetSpawnPosition, 10.40 one more slot before DestroyRift). Only SpawnRift's body is stripped
// (its exec calls nullsub_1); the rest are intact but NotifyAIPawnDespawned, which is nullsub_1 in both classes.
class ABuildingProp_AISpawner : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingProp_AISpawner, FortniteGame)
    DefineUFunction(SpawnRift)
    DefineUFunction(DestroyRift)
    DefineUFunction(OnSpawnedRift)

public:
    DefineUProperty(UClass*, CreativeRiftClass)
    DefineUProperty(AAthenaCreativeRift*, CreativeRift)
    DefineUProperty(USceneComponent*, SpawnLocation)

    static bool IsAvailable() { return StaticClass() && Member_CreativeRiftClass.IsAvailable() && Member_CreativeRift.IsAvailable(); }

    void SpawnRift();
    // The Blueprint event that sets the new rift up from the device's knobs (BP_DeimosSpawner: damage on spawn, VFX).
    void OnSpawnedRift(ABuildingRift* SpawnedRift);

    DECLARE_FUNCTION(execSpawnRift);
    DECLARE_FUNCTION(execHandleOverrideAssetLoaded);

    // Restores SpawnRift's native; false where the build has no such prop or its virtuals aren't found.
    static bool HookNatives();
    static void HookCallSites();

private:
    static bool RestoreNatives();
    void PopulateOverrideAssets(TArray<FSoftObjectPtr::FSoftObjectPath>& OutAssets);
    void OnOverrideAssetsLoaded();
    FVector GetSpawnPosition();
    FQuat GetSpawnRotation();

    // Core's: loads OutAssets from Index on, one at a time; false when none is left to load.
    bool RequestOverrideAssetLoad(int32_t Index);

    static inline int32_t DestroyRiftIndex = -1;
    // GetSpawnRotation follows it.
    static inline int32_t GetSpawnPositionOffset = 5;
    static inline UFunction* HandleOverrideAssetLoadedFunction = nullptr;
};
