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

// The players of one team in the area (11.20 on).
struct FCaptureAreaTeamInfo
{
    DefineUnrealStruct(FCaptureAreaTeamInfo, FortniteGame)

public:
    TArray<AFortPlayerController*> Players;
    uint8_t InsideTeamIndex = 0;
};
static_assert(sizeof(FCaptureAreaTeamInfo) == 0x18);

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
    DefineUFunction(RegisterPlayerInsideArea)
    DefineUFunction(UnregisterPlayerInsideArea)
    DefineUFunction(UnregisterAllRegisteredPlayerInsideArea)
    DefineUFunction(OnFortPawnRegisteredInsideAreaDied)

public:
    DefineUProperty(TArray<FCaptureAreaTeamInfo>, CaptureAreaTeamsInfo)

    // 11.20 on: the Blueprint reports each player who walks in and out, and works out who takes the area
    // (TryToUpdateCaptureState, with UCaptureComponent) as OnTeamsInfoChanged tells it that CaptureAreaTeamsInfo changed. Both
    // are the shared empty function in the build (CL-10297577, exec 0x1F5CB90).
    void RegisterPlayerInsideArea(AFortPlayerController* PlayerInside);
    void UnregisterPlayerInsideArea(AFortPlayerController* OldPlayerInside);
    DECLARE_FUNCTION(execRegisterPlayerInsideArea);
    DECLARE_FUNCTION(execUnregisterPlayerInsideArea);
    // 12.30 (CL-12624643) on: the Blueprint can let everyone go at once (UnregisterAllRegisteredPlayerInsideArea, the
    // shared empty exec 0x649340), and a registered player's pawn dying takes them out
    // (OnFortPawnRegisteredInsideAreaDied, exec 0x2656DD0 -> virtual 0x1B51440, slot 0x1D6: it finds the pawn's controller in
    // CaptureAreaTeamsInfo and stops there, the UnregisterPlayerInsideArea call stripped). Nothing intact binds the
    // handler (its name has no code reference), so Epic's stripped RegisterPlayerInsideArea bound it to the pawn's OnDied.
    void UnregisterAllRegisteredPlayerInsideArea();
    void OnFortPawnRegisteredInsideAreaDied(AActor* DamagedActor);
    DECLARE_FUNCTION(execUnregisterAllRegisteredPlayerInsideArea);
    DECLARE_FUNCTION(execOnFortPawnRegisteredInsideAreaDied);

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
    // Takes the player, and whoever is gone, out of their team's list; true when one was in it.
    bool RemovePlayerInsideArea(AFortPlayerController* PlayerController);
    void NotifyTeamsInfoChanged();
    // Binds or unbinds the player's pawn's OnDied to OnFortPawnRegisteredInsideAreaDied, on builds that have it.
    void BindRegisteredPawnDied(AFortPlayerController* PlayerController, bool bBind);
    static void HookTeamsInfoNatives();

    static int32_t CaptureItemsFromPickupCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore);
    static int32_t CaptureItemsFromPlayerCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore);
    static int32_t CaptureItemsFromPlayerAmountCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t AmountToRemove, int32_t& AddedScore);
    static void RemoveItemsFromPlayerCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController);
};
