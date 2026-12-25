#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "Reflection.h"

class UFortHoagieVehicleConfigs : public UFortPhysicsVehicleConfigs
{
    DefineUnrealClass(UFortHoagieVehicleConfigs, HoagieRuntime)

public:
    DefineUProperty(float, CriticalHealth)
    static bool HasCriticalHealth() { return StaticClass() && Member_CriticalHealth.IsAvailable(); }
};

// The Choppa (HoagieVehicle_C, 12.20+). At 0 health it catches fire and goes down; it explodes some seconds after it has
// crashed, or at once when ServerCriticalHealth has run out too.
class AFortHoagieVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortHoagieVehicle, HoagieRuntime)

public:
    DefineUProperty(float, ServerCriticalHealth)
    DefineOptionalUProperty(UFortHoagieVehicleConfigs*, FortHoagieVehicleConfigs)
    static bool HasServerCriticalHealth() { return StaticClass() && Member_ServerCriticalHealth.IsAvailable(); }
};
