#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class UFortWorldItemDefinition;

// One item of a device's list: what it is and how many. Its ItemOptionData and TrackedIndex keep the struct's defaults.
struct FMinigameItemData
{
    DefineUnrealStruct(FMinigameItemData, FortniteGame)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, ItemDefinition)
    DefineUProperty(int32_t, ItemQuantity)
};

struct FMinigameSpawnerSpawnParams
{
    DefineUnrealStruct(FMinigameSpawnerSpawnParams, FortniteGame)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, PickupToSpawn)
    DefineUProperty(int32_t, PickupQuantity)
};

// The item list of a Creative device, its PickupItemList (PickupItemListComponent_C): the Capture Area's item filter, the
// Item Spawner's items, the Class Designer's loadout. A player fills it by dropping an item on the device: the Blueprint
// empties the list first (ClearItems; not the Class Designer, whose loadout grows), and two seconds later adds the pickup's
// items (AddItem) and destroys the pickup.
// The customize menu's clear button is AFortPlayerController::ServerClearItemList, which calls ClearItems.
class UFortMinigameItemListComponent : public UActorComponent
{
    DefineUnrealClass(UFortMinigameItemListComponent, FortniteGame)
    DefineUStructArrayProperty(FMinigameItemData, ItemListData)
    DefineUFunction(AddItem)
    DefineUFunction(AddItemsFromSpawnParams)
    DefineUFunction(RemoveItem)
    DefineUFunction(ClearItems)
    DefineUFunction(GetContainedItems)
    DefineUFunction(OnRep_ItemListData)

public:
    // The new item's index, INDEX_NONE without an item.
    int32_t AddItem(UFortWorldItemDefinition* ItemDefinition, int32_t ItemQuantity);
    void AddItemsFromSpawnParams(const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams);
    bool RemoveItem(int32_t ItemIndex);
    void ClearItems();
    TArray<UFortWorldItemDefinition*> GetContainedItems() const;
    void OnRep_ItemListData();

    DECLARE_FUNCTION(execAddItem);
    DECLARE_FUNCTION(execRemoveItem);
    DECLARE_FUNCTION(execClearItems);

    static void HookNatives();

private:
    // Core's names.
    int32_t AddItemData(const FString& ItemPath, int32_t ItemQuantity);
    void ItemListChanged();
    void ResaveOwner();

    static void AddItemsFromSpawnParamsCall(UFortMinigameItemListComponent* This, const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams);
    static void ClearItemsCall(UFortMinigameItemListComponent* This);
};
