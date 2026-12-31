#pragma once

#include "Building/BuildingProp_AISpawner.h"

class AController;
class AFortMinigame;
class UFortGameplayTriggerMessageComponent;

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
    DefineOptionalUProperty(bool, bEnabledOnGameState)
    DefineOptionalUProperty(uint8_t, GameStateEnable)
    // 13.30 on.
    DefineOptionalUProperty(uint8_t, CurrentMinigameState)
    // Sends the device's "creature eliminated" channel.
    DefineOptionalUProperty(UFortGameplayTriggerMessageComponent*, CreatureKilledTransmitComponent)

    // Minigame: 11.20 (CL-10297577) on, null before.
    void MinigameStateChanged_Implementation(AFortMinigame* Minigame, uint8_t NewMinigameState);

    static void HookVTables();
    // After UFortGameplayMessageDispatcherComponent::HookMessageComponents, which restores what the call sends through.
    static void HookCallSites();

private:
    static void MinigameStateChangedHK(ABuildingProp_CreaturePlacer* This, uint8_t NewMinigameState);
    static void MinigameStateChangedOfMinigameHK(ABuildingProp_CreaturePlacer* This, AFortMinigame* Minigame, uint8_t NewMinigameState);
    // NotifyAIPawnKilled's lost CreatureKilledTransmitComponent->SendTriggerMessage(Killer).
    static void NotifyAIPawnKilledHK(ABuildingProp_CreaturePlacer* This, void* Pawn, AController* Killer);
    static inline void (*NotifyAIPawnKilledOG)(ABuildingProp_CreaturePlacer* This, void* Pawn, AController* Killer) = nullptr;
    static void SendCreatureKilledMessageCall(UFortGameplayTriggerMessageComponent* TransmitComponent, AController* Killer);
    // The state the build's body spawns the rift on (10.40: EFortMinigameState::Setup); false where the body has no
    // stripped spawn (10.10-10.31 only switch a rift on there, and who spawned it isn't known).
    static bool FindStrippedSpawnRift(uintptr_t Function, uint8_t& OutSpawnState);
    // 11.00 on: the body is only the switch on, 10.40's spawn is gone without a trace.
    static bool IsSwitchOnOnly(uintptr_t Function);

    static inline void* MinigameStateChangedOriginal = nullptr;
    static inline bool bStateChangedPassesMinigame = false;
    static inline uint8_t SpawnRiftState = 0;
};
