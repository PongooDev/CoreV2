#pragma once

#include "Building/BuildingSMActor.h"
#include "UObject/Stack.h"

class IFortPickupEventHandler;
class UFortItemDefinition;

// What a Creative feedback event is about: its tag (Creative.Event.CaptureItem.Taken, Dropped, Returned, Captured), the
// player and where.
struct FGameplayFeedbackEventParams
{
    DefineUnrealStruct(FGameplayFeedbackEventParams, FortniteGame)
};

class UFortPickupEventHandler : public UObject
{
    DefineUnrealClass(UFortPickupEventHandler, FortniteGame)
    DefineUFunction(HandleItemRemoved)
    DefineUFunction(HandlePickupDestroyed)
    DefineUFunction(HandlePickupSpawned)
};

// Creative's Capture Item Spawner (BP_Creative_ItemSpawner, TID_Creative_CaptureItemSpawner): it has one item out at a time
// (a flag, for Capture the Flag). UFortPickupInstigatorRegistryComponent tells it what becomes of the item through
// IFortPickupEventHandler: the Blueprint calls these as its parent's, then reads ItemRefCount. With none left it spawns the
// next item, or shows its flag again; taking the flag off the stand adds one (AddItemRef). It starts again at 0 whenever
// no game is running (ResetItemRefCount).
class ABuildingProp_CaptureItemSpawner : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingProp_CaptureItemSpawner, FortniteGame)
    DefineUProperty(int32_t, ItemRefCount)
    DefineUProperty(bool, bPickupWasClaimed)
    DefineUFunction(AddItemRef)
    DefineUFunction(RemoveItemRef)
    DefineUFunction(ResetItemRefCount)
    DefineUFunction(SendCaptureItemFeedbackEvent)
    DefineUFunction(NetMulticast_NotifyFeedbackEvent)

public:
    int32_t AddItemRef();
    int32_t RemoveItemRef();
    void ResetItemRefCount();
    void SendCaptureItemFeedbackEvent(const FGameplayFeedbackEventParams& EventParams, UFortItemDefinition* ItemDefinition, int32_t Quantity);

    // IFortPickupEventHandler.
    void HandlePickupSpawned_Implementation();
    void HandlePickupDestroyed_Implementation();
    void HandleItemRemoved_Implementation();

    DECLARE_FUNCTION(execAddItemRef);
    DECLARE_FUNCTION(execRemoveItemRef);
    DECLARE_FUNCTION(execResetItemRefCount);
    DECLARE_FUNCTION(execSendCaptureItemFeedbackEvent);

    static void HookNatives();

private:
    static ABuildingProp_CaptureItemSpawner* FromInterface(IFortPickupEventHandler* Interface) { return reinterpret_cast<ABuildingProp_CaptureItemSpawner*>(reinterpret_cast<uint8_t*>(Interface) - PickupEventHandlerInterfaceOffset); }
    static void HandlePickupSpawnedHK(IFortPickupEventHandler* Interface, void* Pickup);
    static void HandlePickupDestroyedHK(IFortPickupEventHandler* Interface, void* Pickup);
    static void HandleItemRemovedHK(IFortPickupEventHandler* Interface, void* PlayerController, const void* ItemEntry);
    static void SendCaptureItemFeedbackEventCall(ABuildingProp_CaptureItemSpawner* This, const FGameplayFeedbackEventParams& EventParams, UFortItemDefinition* ItemDefinition, int32_t Quantity);

    static inline ptrdiff_t PickupEventHandlerInterfaceOffset = 0;
};
