#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "Reflection.h"

class UFortVehicleItemDefinition;

class UFortDagwoodVehicleManager : public UObject
{
    DefineUnrealClass(UFortDagwoodVehicleManager, ValetRuntime)
    DefineUFunction(OnVehicleSpawned)

public:
    void OnVehicleSpawned(AFortAthenaVehicle* Vehicle);
    static bool HasOnVehicleSpawned() { return StaticClass() && FindStaticFunction_OnVehicleSpawned(); }
};

// The cars (the Valet game feature, driveable from 13.40): the Islander Prevalent (Valet_BasicCar_Vehicle_C) and, from it, the taxi,
// the OG Bear, the Titano Mudflap and the Victory Motors Whiplash. Their breakable windows and tyres are AFortAthenaVehicle's.
class AFortDagwoodVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortDagwoodVehicle, ValetRuntime)
    DefineUFunction(GetFuel)
    DefineUFunction(GetFuelCapacity)

public:
    void BeginPlay();
    float GetFuel() const;
    float GetFuelCapacity() const;

    static void HookVTables();
    static void HookCallSites();

private:
    static inline void (*BeginPlayOG)(AFortDagwoodVehicle* This) = nullptr;
    static void BeginPlayHK(AFortDagwoodVehicle* This);
    static void BreakDamageablePartCall(AFortDagwoodVehicle* This, const FName& ShapeName);
};
