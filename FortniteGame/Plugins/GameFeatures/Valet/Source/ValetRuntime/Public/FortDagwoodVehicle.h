#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class AFortPlayerPawn;
class UFortVehicleItemDefinition;

class UFortDagwoodVehicleManager : public UObject
{
    DefineUnrealClass(UFortDagwoodVehicleManager, ValetRuntime)
    DefineUFunction(OnVehicleSpawned)

public:
    void OnVehicleSpawned(AFortAthenaVehicle* Vehicle);
    static bool HasOnVehicleSpawned() { return StaticClass() && FindStaticFunction_OnVehicleSpawned(); }
    // OnVehicleSpawnsUpdated's first half: the share of the match's placed cars that get wheel boots.
    static void MakeShareInoperable(const TArray<AFortAthenaVehicle*>& SpawnedVehicles);
};

// One gear of a car as the server sets it while the match runs (16.00's reflected layout). GearIndex counts the car's reverse
// gears first, last one first, then its Gears (16.00 0xCF5608).
struct FRuntimeGearInfo
{
    int32_t GearIndex = 0;
    float TopSpeed = 0.0f;
    float MinSpeed = 0.0f;
    float PushForce = 0.0f;
};
static_assert(sizeof(FRuntimeGearInfo) == 0x10);

// The cars (the Valet game feature, driveable from 13.40): the Islander Prevalent (Valet_BasicCar_Vehicle_C) and, from it, the taxi,
// the OG Bear, the Titano Mudflap and the Victory Motors Whiplash. Their breakable windows and tyres are AFortAthenaVehicle's.
class AFortDagwoodVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortDagwoodVehicle, ValetRuntime)
    DefineUFunction(GetFuel)
    DefineUFunction(GetFuelCapacity)
    DefineUFunction(OnServerAltInteract)
    DefineUFunction(OnRep_IsInoperable)
    DefineUFunction(SetFuel)
    DefineUFunction(ServerAddRuntimeGearsInfo)
    DefineUFunction(OnRep_RuntimeModifiers)
    // 16.20's name for it.
    DefineUFunction(OnRep_DagwoodRuntimeModifiers)
    DefineUFunction(ApplyTireMod)

public:
    DefineUProperty(bool, bIsInoperable)
    DefineOptionalUProperty(TArray<FName>, SeatToWindowShapeNames)

    void BeginPlay();
    float GetFuel() const;
    float GetFuelCapacity() const;
    void SetFuel(float NewFuel);
    void OnRep_IsInoperable();
    // The game's own: the gear goes into the replicated runtime modifiers, whose OnRep writes it over the active gear. The async
    // physics never reads that one: ApplyRuntimeGears.
    void ServerAddRuntimeGearsInfo(const FRuntimeGearInfo& GearInfo);
    // Core's: puts the runtime gears into the car's own Gears, which the async physics drives by, for "vehiclespeed".
    void ApplyRuntimeGears();
    DECLARE_FUNCTION(execOnRep_RuntimeModifiers);
    DECLARE_FUNCTION(execApplyTireMod);
    static void HookClientNatives();
    static bool HasServerAddRuntimeGearsInfo() { return StaticClass() && FindStaticFunction_ServerAddRuntimeGearsInfo(); }
    // Puts boots on the front wheels: nobody can get in and the brakes stay on.
    void MakeInoperable();
    static bool HasInoperable() { return StaticClass() && Member_bIsInoperable.IsAvailable() && FindStaticFunction_OnRep_IsInoperable() && FindStaticFunction_SetFuel(); }
    // The Blueprint's event: a Gas Can or a pump's handle in the pawn's hands fills the tank.
    void OnServerAltInteract(AFortPlayerPawn* Pawn);

    static void HookVTables();
    static void HookCallSites();
    static void HookInteract();
    static void HookNatives();

private:
    static inline void (*BeginPlayOG)(AFortDagwoodVehicle* This) = nullptr;
    static void BeginPlayHK(AFortDagwoodVehicle* This);
    static inline bool (*ServerOnAttemptInteractOG)(void* Interface, const void* InteractType) = nullptr;
    // IFortInteractInterface's: This is the interface, not the actor.
    static bool ServerOnAttemptInteractHK(void* Interface, const void* InteractType);
    static void BreakDamageablePartCall(AFortDagwoodVehicle* This, const FName& ShapeName);
    static inline bool (*IsPassengerLeaningOG)(void* Unused, AFortPlayerPawn* Pawn) = nullptr;
    static inline void (*ApplyTireModNative)(AFortDagwoodVehicle* This, const FGameplayTag& NewTireModTag, UClass* GameplayEffect, AFortPlayerController* EventInstigator) = nullptr;
    static bool IsPassengerLeaningCall(void* Unused, AFortPlayerPawn* Pawn);
};
