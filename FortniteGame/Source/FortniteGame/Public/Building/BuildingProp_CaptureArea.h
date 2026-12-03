#pragma once

#include "Building/BuildingSMActor.h"
#include "Containers/Array.h"

class AFortPickup;
class AFortPlayerController;
class UFortWorldItemDefinition;

// Creative's Capture Area (BP_Creative_CaptureArea). With an item filter (its PickupItemList's GetContainedItems) the
// Blueprint scores a dropped pickup through CaptureItemsFromPickup (and destroys the pickup when it returns more than 0),
// a player who walks in through CaptureItemsFromPlayer (bRemoveOnFound = ConsumeItemOnScoring), and at the end of a
// timed player capture consumes the items through RemoveItemsFromPlayer. Its score is NumCaptured * ScorePerCapture +
// AddedScore (SendCaptureStatEvents).
class ABuildingProp_CaptureArea : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingProp_CaptureArea, FortniteGame)
    DefineUFunction(CaptureItemsFromPickup)
    DefineUFunction(CaptureItemsFromPlayer)
    DefineUFunction(RemoveItemsFromPlayer)

public:
    int32_t CaptureItemsFromPickup(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore);
    int32_t CaptureItemsFromPlayer(bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore);
    void RemoveItemsFromPlayer(const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController);

    static void HookCallSites();

private:
    static int32_t CaptureItemsFromPickupCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPickup* Pickup, int32_t& AddedScore);
    static int32_t CaptureItemsFromPlayerCall(ABuildingProp_CaptureArea* This, bool bRemoveOnFound, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController, int32_t& AddedScore);
    static void RemoveItemsFromPlayerCall(ABuildingProp_CaptureArea* This, const TArray<UFortWorldItemDefinition*>& ItemsToCapture, AFortPlayerController* PlayerController);
};
