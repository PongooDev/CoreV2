#pragma once

#include "Components/ActorComponent.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortAthenaVehicle;

// Joy Ride's part of a taxi (13.40, NitrogenVehicleComponent_BP_C). What the build keeps is the client's: BeginPlay (0x122B010)
// sets OwningVehicle and makes the boost's effects. Stripped: the hits (HandleVehicleOnHit 0x123C5D0 steps its parameters) and
// the water (IsVehicleUnderCleanupWaterDepth runs a shared `return false`).
class UNitrogenVehicleComponent : public UActorComponent
{
    DefineUnrealClass(UNitrogenVehicleComponent, NitrogenRuntime)
    DefineUFunction(HandleVehicleOnHit)
    DefineUFunction(IsVehicleUnderCleanupWaterDepth)

public:
    DefineUStructProperty(FScalableFloat, MinimumBumpBonusStatVelocityKmh)
    DefineUProperty(float, CooldownBetweenBumps)
    DefineUStructProperty(FScalableFloat, bCleanupUnreachableVehicleInWater)
    DefineUProperty(float, VehicleWaterDepthCheckTickDelay)
    DefineUStructProperty(FScalableFloat, VehicleWaterDepthForCleanup)
    DefineUStructProperty(FScalableFloat, bCleanupUnreachableVehiclesSilently)
    DefineUStructProperty(FScalableFloat, VehicleInWaterCleanupDelay)

    static bool IsAvailable();
    // The server's half.
    void BeginPlay();
    void HandleVehicleOnHit(AActor* OtherActor);
    // The taxi's Blueprint asks it as the taxi blows up: its riders are hurt then.
    bool IsVehicleUnderCleanupWaterDepth() const;

    static void HookVTable();

private:
    DECLARE_FUNCTION(execHandleVehicleOnHit);
    DECLARE_FUNCTION(execIsVehicleUnderCleanupWaterDepth);
    static inline void (*BeginPlayOG)(UNitrogenVehicleComponent* This) = nullptr;
    static void BeginPlayHK(UNitrogenVehicleComponent* This);
    AFortAthenaVehicle* GetVehicle() const;
    // Core's names for the timer's steps.
    void CheckWaterDepth();
    void CleanUpVehicleInWater();
};
