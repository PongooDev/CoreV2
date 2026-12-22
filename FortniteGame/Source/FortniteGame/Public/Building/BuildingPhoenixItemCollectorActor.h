#pragma once

#include "Building/BuildingItemCollectorActor.h"

class AFortPlayerController;
class UFortWorldItemDefinition;

// Ventures' weapon vending machine (B_Phoenix_VendingMachine_C, three per zone from BP_Mission_Phoenix_Vending): each
// input sells an item for the crafting recipe of that item, less what ResourceWhitelist doesn't name (13.30 CL-13884634
// 0x20F2760 makes OutputItemRecipes from the inputs' OutputItemEntry). Its CanConsumeItems (0x20FA890) and ConsumeItems
// (0x20EDFC0) are the build's own. Stripped, as in its parent: the choice of what the inputs sell and GrantOutput.
class ABuildingPhoenixItemCollectorActor : public ABuildingItemCollectorActor
{
    DefineUnrealClass(ABuildingPhoenixItemCollectorActor, FortniteGame)

public:
    // Server only: rolls each input's OutputItemEntry from its loot tier group (Loot_Phoenix_VendingMachine). The body of
    // the stripped virtual the parent's FinishItemSelectionSetup calls first; Epic's name for it isn't known.
    void SelectOutputItems();

    // Save the World's own: ABuildingItemCollectorActor::HookVTables is for Battle Royale servers.
    static void HookVTables();

private:
    static void SelectOutputItemsHK(ABuildingPhoenixItemCollectorActor* This);
    static void GrantOutputHK(ABuildingPhoenixItemCollectorActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem);
};
