#pragma once

#include "Building/BuildingProp_AISpawner.h"

// Creative's Creature Placer device (BP_CreaturePlacer, 10.10 on): one creature from an ABuildingProp_AISpawner rift.
// Its BeginPlay (10.40 0x13CDEE0) binds MinigameStateChanged to its MinigameProgress' state changes and the Turn On /
// Turn Off receivers to OnTurnOnReceived / OnTurnOffReceived, which switch the rift on and off.
class ABuildingProp_CreaturePlacer : public ABuildingProp_AISpawner
{
    DefineUnrealClass(ABuildingProp_CreaturePlacer, FortniteGame)
    DefineUFunction(MinigameStateChanged)

public:
    // Config; 10.40's MinigameStateChanged_Implementation spawns the rift only with it on.
    DefineOptionalUProperty(bool, bEnableCreativeCreatureSpawners)

    void MinigameStateChanged_Implementation(uint8_t NewMinigameState);

    static void HookVTables();

private:
    static void MinigameStateChangedHK(ABuildingProp_CreaturePlacer* This, uint8_t NewMinigameState);
    // The state the build's body spawns the rift on (10.40: EFortMinigameState::Setup); false where the body has no
    // stripped spawn (10.10-10.31 only switch a rift on there).
    static bool FindStrippedSpawnRift(uintptr_t Function, uint8_t& OutSpawnState);

    static inline void (*MinigameStateChangedOriginal)(ABuildingProp_CreaturePlacer*, uint8_t) = nullptr;
    static inline uint8_t SpawnRiftState = 0;
};
