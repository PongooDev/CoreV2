#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Items/FortPickupInstigator.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class UFortWorldItemDefinition;

// One item of a device's list: what it is and how many. ItemOptionData keeps the struct's default: the item options are
// those of UFortAmmoItemDefinition and UFortCreativeGadgetItemDefinition::ItemOptions, which no asset of 11.00 sets, so
// nothing ever reaches SetPropertyOverridesForItem (stripped too). TrackedIndex isn't saved.
struct FMinigameItemData
{
    DefineUnrealStruct(FMinigameItemData, FortniteGame)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, ItemDefinition)
    DefineUProperty(int32_t, ItemQuantity)
    DefineUStructProperty(FPropertyOverrideData, ItemOptionData)
    DefineUProperty(int32_t, TrackedIndex)

public:
    static bool HasTracking() { return Member_ItemOptionData.IsAvailable() && Member_TrackedIndex.IsAvailable(); }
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
    DefineUStructProperty(FPickupInstigatorData, BaseInstigatorData)
    DefineUProperty(bool, bAllowItemTracking)
    DefineUFunction(AddItem)
    DefineUFunction(AddItemsFromSpawnParams)
    DefineUFunction(RemoveItem)
    DefineUFunction(ClearItems)
    DefineUFunction(GetContainedItems)
    DefineUFunction(OnRep_ItemListData)
    DefineUFunction(SetBaseInstigatorData)

public:
    // The new item's index, INDEX_NONE without an item.
    int32_t AddItem(UFortWorldItemDefinition* ItemDefinition, int32_t ItemQuantity);
    void AddItemsFromSpawnParams(const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams);
    bool RemoveItem(int32_t ItemIndex);
    void ClearItems();
    TArray<UFortWorldItemDefinition*> GetContainedItems() const;
    void OnRep_ItemListData();
    // What the device says of each of its items (the Capture Item Spawner's team, affiliation, colour, score and drop
    // preset, set with its options). False without item tracking.
    bool SetBaseInstigatorData(const FPickupInstigatorData& InstigatorData);

    // IFortPickupInstigator.
    bool GetInstigatorData_Implementation(FPickupInstigatorData& InstigatorData, int32_t ItemIndex) const;
    void SetTrackedIndex_Implementation(int32_t TrackedIndex, int32_t ItemIndex);

    DECLARE_FUNCTION(execAddItem);
    DECLARE_FUNCTION(execRemoveItem);
    DECLARE_FUNCTION(execClearItems);
    // 16.00's, where the empty bodies are inlined and there is no call to redirect.
    DECLARE_FUNCTION(execAddItemsFromSpawnParams);
    DECLARE_FUNCTION(execSetBaseInstigatorData);

    static void HookNatives();
    static bool IsRestored() { return bRestored; }
    // For UFortPickupInstigatorRegistryComponent::HookNatives: the list's side of the item tracking, all of it or none.
    static bool HookPickupInstigator();
    // 16.00's: the virtual the loaded items run, for the registrations its empty calls stood for. False when it isn't found.
    static bool HookItemsLoaded();

private:
    // Core's names (21.40 names none).
    int32_t AddItemData(const FString& ItemPath, int32_t ItemQuantity);
    void ItemListChanged();
    void ResaveOwner();

    static void AddItemsFromSpawnParamsCall(UFortMinigameItemListComponent* This, const TStructArray<FMinigameSpawnerSpawnParams>& ItemSpawnParams);
    static void ClearItemsCall(UFortMinigameItemListComponent* This);
    static bool SetBaseInstigatorDataCall(UFortMinigameItemListComponent* This, const FPickupInstigatorData& InstigatorData);
    static bool GetInstigatorDataHK(IFortPickupInstigator* Interface, FPickupInstigatorData& InstigatorData, int32_t ItemIndex);
    static void SetTrackedIndexHK(IFortPickupInstigator* Interface, int32_t TrackedIndex, int32_t ItemIndex);

    static void ItemsLoadedHK(UFortMinigameItemListComponent* This);
    static inline void (*ItemsLoadedOG)(UFortMinigameItemListComponent* This) = nullptr;
    // The unreflected byte that sends the loaded items back to load again.
    static inline int32_t ReloadOffset = -1;

    static inline bool bRestored = false;
    static inline ptrdiff_t PickupInstigatorInterfaceOffset = 0;
};
