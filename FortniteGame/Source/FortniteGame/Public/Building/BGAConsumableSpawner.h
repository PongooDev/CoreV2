#pragma once

#include "Building/BuildingActor.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Items/FortItem.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class UEnvQuery;
class UFunction;
class UEnvQueryInstanceBlueprintWrapper;
class UWorld;

// A hidden point in the map that spawns building gameplay actors to pick up around it (4.0's BP_BGACSpawner_C: Hop
// Rocks in the craters, Loot_AthenaDurrrables by default). It rolls SpawnLootTierGroup, whose items are
// UBGAConsumableWrapperItemDefinitions, and places each roll's ConsumableClass on a point its QueryTemplate finds
// (EQS_ConsumableBGAPlacement_Circle_M: a donut of 200 to 750 around the spawner, traced onto the geometry, randomly
// scored). Its native code is all server side and stripped from the client: 4.0's vtable (0x3394348) overrides only the
// destructor of ABuildingActor's, so nothing ever spawns. 21.40's class has the same members plus the query's result,
// the consumable classes' streamable handle, bAthenaPostApplyPlaylistDataTables and bSpawnedAnything: the roll waits for
// the playlist's loot tables. Its WorldReady (IFortInitializationInterface slot 3; 21.40 0x14950D540, 12.00
// 0xFFFF80089058C510, 12.61 0xFFFF80099ABEC030, 10.40 0xFFFF800893D48F90, 7.40 0xFFFF8009E12336C0, which the world
// manager calls on every placed actor before the game mode's FinishWorldInitialization) keeps ABuildingActor's part and,
// on authority in an Athena game mode (with a game state from 10.40), has the rest compiled out on all five, as does
// AthenaPostApplyPlaylistDataTables'. No build rolls the spawners itself, so Core's roll runs ungated.
class ABGAConsumableSpawner : public ABuildingActor
{
    DefineUnrealClass(ABGAConsumableSpawner, FortniteGame)

public:
    DefineUProperty(FName, SpawnLootTierGroup)
    DefineUProperty(ABuildingActor*, AssociatedBuildingActor)
    DefineUProperty(UEnvQuery*, QueryTemplate)
    DefineUStructArrayProperty(FAIDynamicParam, QueryConfig)
    DefineUProperty(bool, bAlignSpawnedActorsToSurface)
    DefineUStructArrayProperty(FFortItemEntry, ConsumablesToSpawn)

    // Core's: each spawner of the world rolls and spawns its consumables, once the playlist's loot tables are applied
    // (AFortGameModeAthena::UpdateLootForBuildingContainers, Epic's TActorIterator loop over the spawners). Called again
    // when the match's playlist brings other loot tables, it takes out what the earlier roll spawned and rolls again.
    static void SpawnWorldConsumables(UWorld* World);
    // Core's: the spawners of levels that came after that roll (the playlist's additional levels, a plot turned on late),
    // as the bus sets off. Epic's likely rolled in their own WorldReady, which the game calls for late actors too.
    static void SpawnLateWorldConsumables(UWorld* World);
    // Epic's (21.40 0x1494BB1A0: sets bAthenaPostApplyPlaylistDataTables, then on authority the roll, compiled out):
    // rolls SpawnLootTierGroup at the world's level and starts the placement query.
    void AthenaPostApplyPlaylistDataTables();
    // Places the roll's consumables on the query's points (the query's finished delegate in Epic's). Here the query's
    // OnQueryFinishedEvent calls it, through Core's native of the same name (execOnQueryFinished).
    void OnQueryFinished(UEnvQueryInstanceBlueprintWrapper* QueryInstance);

    // Adds OnQueryFinished's native to the class at boot, for the placement queries' OnQueryFinishedEvent to call.
    static void HookNatives();

private:
    static int32_t RollWorldSpawners(UWorld* World, int32_t& OutHidden);
    DECLARE_FUNCTION(execOnQueryFinished);
    static inline UFunction* OnQueryFinishedFunction = nullptr;
};
