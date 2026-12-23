#pragma once

#include "Components/ActorComponent.h"
#include "GameplayEffect.h"
#include "Math/Vector.h"
#include "Reflection.h"

class ANitrogenFareValueIndicator;

// 13.40's order.
enum class ENitrogenPassengerState : uint8_t
{
    None,
    HailingCab,
    VehicleSeated,
    DroppedOff
};

// Joy Ride's part of a passenger's pawn: the clients play the state's animation (OnRep_PassengerState).
class UNitrogenPassengerPawnComponent : public UActorComponent
{
    DefineUnrealClass(UNitrogenPassengerPawnComponent, NitrogenRuntime)

public:
    DefineUProperty(ENitrogenPassengerState, PassengerState)
    DefineUProperty(ANitrogenFareValueIndicator*, FareValueIndicator)
    DefineUProperty(FVector, FareValueIndicatorOffset)
    DefineUProperty(UClass*, FareValueIndicatorClass)
    DefineUStructProperty(FScalableFloat, bDestroyFareValueIndicatorOnDisable)

    static bool IsAvailable()
    {
        return StaticClass() && Member_PassengerState.IsAvailable() && Member_FareValueIndicator.IsAvailable() && Member_FareValueIndicatorOffset.IsAvailable()
            && Member_FareValueIndicatorClass.IsAvailable() && Member_bDestroyFareValueIndicatorOnDisable.IsAvailable();
    }

    // Core's names for the server's half, stripped whole: no caller or writer is left in the build.
    void SetPassengerState(ENitrogenPassengerState NewState);
    void SpawnFareValueIndicator(uint8_t Value);
    void DisableFareValueIndicator();
};
