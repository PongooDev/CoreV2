#pragma once

#include "Containers/Array.h"
#include "StructArray.h"
#include "Templates/Function.h"
#include "GameFramework/Actor.h"
#include "Items/FortItem.h"

class AFortPlayerController;
class UFortWorldItem;

struct FFortItemList : public FFastArraySerializer
{
    DefineUnrealStruct(FFortItemList, FortniteGame)
    DefineUStructArrayProperty(FFortItemEntry, ReplicatedEntries)
    DefineUProperty(TArray<UFortWorldItem*>, ItemInstances)

public:
    FFortItemEntry* FindReplicatedEntry(const FGuid& ItemGuid);
};

class AFortInventory : public AActor
{
    DefineUnrealClass(AFortInventory, FortniteGame)

public:
    DefineUStructProperty(FFortItemList, Inventory)
    // EFortInventoryType: World 0, Account 1, Outpost 2.
    DefineOptionalUProperty(uint8_t, InventoryType)
    // Set when the owning controller goes (1.10 0x6D23B0): a player with a world profile keeps the inventory, ownerless,
    // for their return; anyone else's is destroyed.
    DefineUProperty(bool, bIsShuttingDown)
    // Set by every change of the item list (15.00 0x2821510 and 0x28194B0, with bRequiresSaving), cleared by the
    // server's update of the inventory, which no build has.
    DefineOptionalUProperty(bool, bRequiresLocalUpdate)
    DefineUFunction(HandleInventoryLocalUpdate)

    void HandleInventoryLocalUpdate();
    // 15.00+: changes the owner hasn't been updated with, which a death waits for.
    static bool HasPendingLocalUpdate(const AFortInventory* Inventory);
    // The inventory is in use again (a rejoining player's): bIsShuttingDown off, where the build reflects it.
    void ClearShuttingDown();
    UFortWorldItem* FindWorldItem(const FGuid& ItemGuid);
    // Core's: how many of the item the inventory holds, over all its stacks.
    int32_t GetItemQuantity(const UFortItemDefinition* ItemDefinition);
    void AddWorldItem(UFortWorldItem* WorldItem);
    // Core's: the item AddWorldItem is putting in an inventory, while its update tells the owner of it. The update names
    // every item its owner hasn't been told of, so a player who comes back gets a call for each item they had, too.
    static UFortWorldItem* GetItemBeingAdded() { return ItemBeingAdded; }
    void UpdateWorldItemCount(UFortWorldItem* WorldItem, int32_t NewCount, bool bResetRegenCooldown = true);
    void UpdateWorldItemLoadedAmmo(UFortWorldItem* WorldItem, int32_t NewLoadedAmmo);
    void UpdateWorldItemPhantomReserveAmmo(UFortWorldItem* WorldItem, int32_t InCount);
    void UpdateWorldItemDurability(UFortWorldItem* WorldItem, float NewDurability);
    // Full durability for an item loaded without one (8.00+). False when the item has one of its own.
    bool InitializeLoadedDurability(UFortWorldItem* WorldItem);
    void RemoveWorldItem(UFortWorldItem* WorldItem);
    // The items past the backpack's size (GiveItemToInventoryOwner, a craft, the backend's grants) take the room there is
    // now, the first in the inventory first. Core's name: Epic's caller of SetInInventoryOverflow is in no build.
    void SettleBackpackOverflow();
    void RemoveWorldItemCount(UFortWorldItem* WorldItem, int32_t Count);
    int32_t AddWorldItemCopy(AFortPlayerController* Owner, const FFortItemEntry& Source, int32_t Count, int32_t MaxNewItems, TArray<UFortWorldItem*>* OutNewItems = nullptr);

    int32_t GetMaxStackSize(const UFortItemDefinition* ItemDefinition);
    int32_t GetOverflowAmount(const FFortItemEntry& ItemEntry, bool bForce);
    bool IsBackpackFull();
    // The free item slots left, from the same two interface functions. MaxWorldItemStacks where they weren't found.
    int32_t GetBackpackSpace();
    // Whether ItemEntry's items can go on Item's stack (MaxDurability: the entry's definition's at its level).
    bool CanStackWith(UFortWorldItem* Item, const FFortItemEntry& ItemEntry, float MaxDurability);
    int32_t AddItemStacks(const FFortItemEntry& ItemEntry, int32_t Count, int32_t MaxNewItems, bool bBackpack, bool bKeepOverflow,
        TFunctionRef<void(UFortWorldItem* Item, int32_t Added)> TopUp, TFunctionRef<UFortWorldItem*(int32_t StackCount, bool bOverflow)> NewStack);

    static constexpr int32_t MaxWorldItemStacks = 512;

private:
    static inline UFortWorldItem* ItemBeingAdded = nullptr;
};
