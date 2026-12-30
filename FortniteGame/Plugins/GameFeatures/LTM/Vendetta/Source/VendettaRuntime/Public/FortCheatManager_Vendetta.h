#pragma once

#include "Player/FortCheatManager_Coupled.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"

class AFortPlayerController;

// Mando's Bounty's cheats (15.30), a child of Wick's Bounty's. All of them are compiled out (their execs end in the shared empty
// function).
class UFortCheatManager_Vendetta : public UFortCheatManager_Coupled
{
    DefineUnrealClass(UFortCheatManager_Vendetta, VendettaRuntime)
    DefineUFunction(VendettaSpawnCloserAI)
    DefineUFunction(VendettaSpawnSniperAI)
    DefineUFunction(VendettaSpawnTankAI)
    DefineUFunction(VendettaSpawnMasterAI)
    DefineUFunction(VendettaSetPuckValueVisibility)
    DefineUFunction(VendettaSetPlacementEffectVisibility)

public:
    // Distance in front of the player, in units.
    void VendettaSpawnCloserAI(float Distance);
    void VendettaSpawnSniperAI(float Distance);
    void VendettaSpawnTankAI(float Distance);
    void VendettaSpawnMasterAI(float Distance);
    void VendettaSetPuckValueVisibility(bool bVisible);
    void VendettaSetPlacementEffectVisibility(bool bVisible);

    static void HookNatives();

    DECLARE_FUNCTION(execVendettaSpawnCloserAI);
    DECLARE_FUNCTION(execVendettaSpawnSniperAI);
    DECLARE_FUNCTION(execVendettaSpawnTankAI);
    DECLARE_FUNCTION(execVendettaSpawnMasterAI);
    DECLARE_FUNCTION(execVendettaSetPuckValueVisibility);
    DECLARE_FUNCTION(execVendettaSetPlacementEffectVisibility);

private:
    // Core's helpers.
    AFortPlayerController* GetPlayerController() const;
    void Reply(const FString& Message) const;
    void SpawnAI(UClass* SpawnerData, float Distance) const;
};
