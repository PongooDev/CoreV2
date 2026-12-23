#pragma once

#include "Items/FortPickup.h"
#include "NitrogenFare.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class UFortItemDefinition;
class UPrimitiveComponent;

// Joy Ride's stars, on the map and from the eliminated (13.40, NitrogenPickupStar_BP_C and NitrogenPickupStar_DeathDrop_BP_C).
// Its CanInteract is always false (interface slot 4): only the overlap takes one, by a player or a vehicle, and what
// OnNitrogenPickupOverlapped (0x123C8B0) did with it is stripped.
class ANitrogenPickup : public AFortPickup
{
    DefineUnrealClass(ANitrogenPickup, NitrogenRuntime)
    DefineUFunction(OnNitrogenPickupOverlapped)

public:
    DefineUProperty(UPrimitiveComponent*, AutoPickupTouchComponent)
    DefineUProperty(ENitrogenScoreReason, ScoreReason)
    // Replicated: the team whose clients don't show it, 255 for none (the constructor's, 13.40 0x1226A70).
    DefineUProperty(uint8_t, TeamHidden)

    static bool IsAvailable();
    void OnNitrogenPickupOverlapped(AActor* OtherActor);
    // Core's: Count points at Location, tossed to FinalLocation where bToss says so.
    static ANitrogenPickup* Spawn(UWorld* World, UClass* PickupClass, UFortItemDefinition* ItemDefinition, int32_t Count, const FVector& Location, const FVector& FinalLocation, bool bToss);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execOnNitrogenPickupOverlapped);
};
