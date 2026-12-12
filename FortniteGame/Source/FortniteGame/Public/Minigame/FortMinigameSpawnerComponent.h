#pragma once

#include "Minigame/FortMinigameItemContainerComponent.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "StructArray.h"

// The item store of the Item Spawner and the vending machine (Minigame_Spawner_Component_C): ToSpawnList, filled as a
// player drops an item on the device, replicated and saved with the island.
class UFortMinigameSpawnerComponent : public UFortMinigameItemContainerComponent
{
    DefineUnrealClass(UFortMinigameSpawnerComponent, FortniteGame)
    DefineUStructArrayProperty(FMinigameSpawnerSpawnParams, ToSpawnList)
    DefineUFunction(OnRep_ToSpawnList)

public:
    // Restored (UFortMinigameItemContainerComponent's virtual, 21.40 slot 144): the customize menu's clear button.
    void ClearAllItems();
    void OnRep_ToSpawnList();

    // 12.10+, where the class's ClearAllItems slot is the empty stub (12.21 slot 0x7D: 0x5F7400, retn).
    static void HookNatives();

private:
    static void ClearAllItemsHK(UFortMinigameSpawnerComponent* This);
};
