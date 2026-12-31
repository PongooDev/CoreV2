#pragma once

#include "Building/BuildingItemCollectorActor.h"

class AFortPlayerController;
class UFortWorldItemDefinition;

// Chapter 2's weapon upgrade bench (11.00; B_Athena_Wumba_C): a collector whose interaction takes the held weapon and
// its UpgradeTable row's wood, stone and metal, and gives the row's UpgradedWeaponDef. Its ConsumeItems (11.00
// CL-9603448 0x14CCA00) is intact but for those four K2_RemoveItemFromPlayer calls, inlined to the stripped stub, and
// the GrantOutput it then calls (slot 0x147) is a nullsub: the bench counted the upgrade and changed nothing.
class ABuildingItemWeaponUpgradeActor : public ABuildingItemCollectorActor
{
    DefineUnrealClass(ABuildingItemWeaponUpgradeActor, FortniteGame)

public:
    DefineOptionalUProperty(UFortWorldItemDefinition*, WoodItem)
    DefineOptionalUProperty(UFortWorldItemDefinition*, MetalItem)
    DefineOptionalUProperty(UFortWorldItemDefinition*, BrickItem)

    // 21.40's virtual, server only: gives the controller the upgraded weapon ConsumeItems picked.
    void GrantOutput(AFortPlayerController* PlayerController, UFortWorldItemDefinition* UpgradedItem);

    // Redirects ConsumeItems' four removal calls and puts GrantOutput in its stripped slot. Called by
    // ABuildingItemCollectorActor::HookVTables once the collector's ConsumeItems and GrantOutput slots are known.
    static void HookVTables();
    // The bench's own FinishItemSelectionSetup slot (SetupIndex), which its BeginPlay jumps to: a bench that begins play
    // after the map's were rolled gets its roll there (AFortAthenaMapInfo::RollLateWeaponUpgradeMachine).
    static void HookSelectionSetup(int32_t SetupIndex);

private:
    static void FinishItemSelectionSetupHK(ABuildingItemWeaponUpgradeActor* This);
    static void GrantOutputHK(ABuildingItemWeaponUpgradeActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* UpgradedItem);
};
