#pragma once

#include "Items/FortInventoryOwnerInterface.h"
#include "UObject/ScriptInterface.h"

struct FFortItemEntry;

// The item an actor in the world carries (13.20+).
class UFortItemEntryComponent : public UObject
{
    DefineUnrealClass(UFortItemEntryComponent, FortniteGame)
    DefineUFunction(AddItemToInventoryOwner)
};

class UInventoryManagementLibrary : public UObject
{
    DefineUnrealClass(UInventoryManagementLibrary, FortniteGame)
    DefineUFunction(GiveItemEntryToInventoryOwner)

public:
    static bool GiveItemEntryToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const FFortItemEntry& ItemEntry);
    static void HookNatives();

private:
    // As the build's code calls it: the interface by value is a pointer to the caller's copy.
    static bool GiveItemEntryToInventoryOwnerHK(TScriptInterface<IFortInventoryOwnerInterface>* InventoryOwner, const FFortItemEntry* ItemEntry);
};
