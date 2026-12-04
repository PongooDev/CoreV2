#pragma once

#include "Building/BuildingSMActor.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortPickup;
class AFortPlayerController;
class UFortItem;
class UFortPickupInstigatorRegistryComponent;
class UFortWorldItemDefinition;

struct FCaptureHandle
{
    FDelegateHandle Handle;
};
static_assert(sizeof(FCaptureHandle) == 0x08);

// Creative's Capture Area (BP_Creative_CaptureArea). With an item filter (its PickupItemList's GetContainedItems) the
// Blueprint scores a dropped pickup through CaptureItemsFromPickup (and destroys the pickup when it returns more than 0),
// a player who walks in through CaptureItemsFromPlayer (bRemoveOnFound = ConsumeItemOnScoring), and at the end of a
// timed player capture consumes the items through RemoveItemsFromPlayer. Its score is NumCaptured * ScorePerCapture +
// AddedScore (SendCaptureStatEvents). It binds a player who walks in to their inventory's changes
// (BindToControllerInventoryChangedEvent) and checks them again in OnOverlappedPlayerInventoryValidated, so picking the
// item up inside the area captures too; it unbinds them as they leave, and everyone as it is disabled or ends play.
class ABuildingProp_CaptureArea : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingProp_CaptureArea, FortniteGame)
    DefineUFunction(CaptureItemsFromPickup)
    DefineUFunction(CaptureItemsFromPlayer)
    DefineUFunction(RemoveItemsFromPlayer)
    DefineUFunction(BindToControllerInventoryChangedEvent)
    DefineUFunction(UnbindToControllerInventoryChangedEvent)
    DefineUFunction(UnbindAllControllersToInventoryChangedEvent)
    DefineUFunction(OnOverlappedPlayerInventoryValidated)

public:
    int32_t CaptureItemsFromPickup(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore);
    // AmountToRemove: how many at most, -1 for all. 11.20 (CL-10297577) on: 1 as a player scores by standing in the area, -1
    // as they deliver.
    int32_t CaptureItemsFromPlayer(bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t AmountToRemove, int32_t& AddedScore);
    void RemoveItemsFromPlayer(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController);

    void BindToControllerInventoryChangedEvent(AFortPlayerController* PlayerController);
    void UnbindToControllerInventoryChangedEvent(AFortPlayerController* PlayerController);
    void UnbindAllControllersToInventoryChangedEvent();
    void OnOverlappedPlayerInventoryValidated(AFortPlayerController* PlayerController);

    DECLARE_FUNCTION(execBindToControllerInventoryChangedEvent);
    DECLARE_FUNCTION(execUnbindToControllerInventoryChangedEvent);
    DECLARE_FUNCTION(execUnbindAllControllersToInventoryChangedEvent);

    static void HookCallSites();

private:
    // A TMap can't be copied, so it has no DefineUProperty accessors.
    using FInventoryChangedHandlesMap = TMap<AFortPlayerController*, FCaptureHandle>;
    static inline Reflection::FMemberInfo Member_InventoryChangedHandlesMap{ &StaticReflectionOwner, TEXT("InventoryChangedHandlesMap"), sizeof(FInventoryChangedHandlesMap), Reflection::EMemberKind::Value };
    FInventoryChangedHandlesMap& GetInventoryChangedHandlesMap() const { return Reflection::AccessMember<FInventoryChangedHandlesMap>(this, Member_InventoryChangedHandlesMap); }

    // The score the devices of the player's tracked items add.
    int32_t CaptureTrackedItemsFromPlayer(UFortPickupInstigatorRegistryComponent* Registry, const UFortWorldItemDefinition* ItemDefinition, AFortPlayerController* PlayerController, int32_t MaxItems);
    // Core's names: no build has Epic's handler.
    void OnControllerInventoryChanged(const TArray<const UFortItem*>& AddedItems, const TArray<const UFortItem*>& RemovedItems, const TArray<const UFortItem*>& ChangedItems, AFortPlayerController* PlayerController);
    void ValidateOverlappedPlayerInventory(TWeakObjectPtr<AFortPlayerController> WeakPlayerController);
    void ForgetDestroyedControllers();
    static void HookInventoryChangedNatives();

    static int32_t CaptureItemsFromPickupCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore);
    static int32_t CaptureItemsFromPlayerCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore);
    static int32_t CaptureItemsFromPlayerAmountCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t AmountToRemove, int32_t& AddedScore);
    static void RemoveItemsFromPlayerCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController);
};
