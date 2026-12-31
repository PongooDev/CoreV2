#pragma once

#include "GameFramework/Actor.h"

class AFortAthenaVehicle;

// The match's vehicle manager. Core only has its slipstream step.
class AFortVehicleManager : public AActor
{
public:
    // Core's name: a rider got out of Vehicle. One that is left in a slipstream goes on the manager's list of them.
    static void OnVehicleLeftByRider(AFortAthenaVehicle* Vehicle);

private:
    // 21.40's name; its own takes the frame's seconds.
    static void EjectExcessEmptyVehiclesInSkyTubes();
};
