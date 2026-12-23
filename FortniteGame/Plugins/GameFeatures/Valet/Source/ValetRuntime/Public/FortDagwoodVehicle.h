#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "Reflection.h"

class AFortPlayerPawn;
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
    DefineUFunction(OnServerAltInteract)

public:
    void BeginPlay();
    float GetFuel() const;
    float GetFuelCapacity() const;
    // The Blueprint's event: a Gas Can or a pump's handle in the pawn's hands fills the tank.
    void OnServerAltInteract(AFortPlayerPawn* Pawn);

    static void HookVTables();
    static void HookCallSites();
    static void HookInteract();

private:
    static inline void (*BeginPlayOG)(AFortDagwoodVehicle* This) = nullptr;
    static void BeginPlayHK(AFortDagwoodVehicle* This);
    static inline bool (*ServerOnAttemptInteractOG)(void* Interface, const void* InteractType) = nullptr;
    // IFortInteractInterface's: This is the interface, not the actor.
    static bool ServerOnAttemptInteractHK(void* Interface, const void* InteractType);
    static void BreakDamageablePartCall(AFortDagwoodVehicle* This, const FName& ShapeName);
};
