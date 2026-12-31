#pragma once

#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItem.h"
#include "UObject/ScriptInterface.h"
#include "UObject/Stack.h"

class AActor;
class AFortPawn;
struct FGuid;
struct FVector;

// The item an actor in the world carries (13.20+).
class UFortItemEntryComponent : public UObject
{
    DefineUnrealClass(UFortItemEntryComponent, FortniteGame)
    DefineUFunction(AddItemToInventoryOwner)
    DefineUFunction(SetOwnedItem)

public:
    DefineUStructProperty(FFortItemEntry, OwnedItemEntry)
    static bool HasOwnedItemEntry() { return Member_OwnedItemEntry.IsAvailable(); }

    void SetOwnedItem(const FFortItemEntry& Item);
    bool AddItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner);
    DECLARE_FUNCTION(execAddItemToInventoryOwner);

    // Core's: a dropped item whose secondary fire throws it as an actor that carries it (the Gas Can) becomes that actor,
    // let go beside the pawn, or tossed onto TossLocation as AFortPickup::TossOntoFloor does. Null for every other item, which
    // drops as a pickup.
    static AActor* SpawnDroppedActor(AFortPawn* Dropper, const FFortItemEntry& ItemEntry, const FVector& TossLocation, bool bOntoFloor = false);
};

class UInventoryManagementLibrary : public UObject
{
    DefineUnrealClass(UInventoryManagementLibrary, FortniteGame)
    DefineUFunction(GiveItemEntryToInventoryOwner)
    DefineUFunction(RemoveItem)

public:
    static bool GiveItemEntryToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const FFortItemEntry& ItemEntry);
    // Count of the item, all of it for a negative one.
    static bool RemoveItem(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const FGuid& ItemGuid, int32_t Count);
    DECLARE_FUNCTION(execGiveItemEntryToInventoryOwner);
    DECLARE_FUNCTION(execRemoveItem);
    static void HookNatives();

private:
    // As the build's code calls it: the interface by value is a pointer to the caller's copy.
    static bool GiveItemEntryToInventoryOwnerHK(TScriptInterface<IFortInventoryOwnerInterface>* InventoryOwner, const FFortItemEntry* ItemEntry);
    static bool RemoveItemHK(TScriptInterface<IFortInventoryOwnerInterface>* InventoryOwner, const FGuid* ItemGuid, int32_t Count);
};
