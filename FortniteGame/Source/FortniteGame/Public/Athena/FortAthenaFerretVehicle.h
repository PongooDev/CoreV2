#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "Math/Vector.h"

class ABuildingActor;

// The X-4 Stormwing's numbers (VehicleConfigsFerret_C).
class UFortFerretVehicleConfigs : public UFortPhysicsVehicleConfigs
{
    DefineUnrealClass(UFortFerretVehicleConfigs, FortniteGame)

public:
    // What is left of the impact when the plane goes through a building piece while it boosts (14.00: 0.75).
    DefineUProperty(float, ImpactScaleWhenBoosting)
    static bool HasImpactScaleWhenBoosting() { return StaticClass() && Member_ImpactScaleWhenBoosting.IsAvailable(); }
};

// Battle Royale's X-4 Stormwing (7.00; FerretVehicle_C).
class AFortAthenaFerretVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortAthenaFerretVehicle, FortniteGame)
    DefineUFunction(IsBoosting)

public:
    DefineOptionalUProperty(UFortFerretVehicleConfigs*, FortFerretVehicleConfigs)
    bool IsBoosting() const;

    // Restored where its AddImpact is gone (12.00). 21.40's name and signature.
    void HandleSmashedThroughBuildingPiece(const FVector& ImpactPoint, const FVector& ImpactNormal, bool bDoBoostDamage, const ABuildingActor* BuildingHitActor);

    static void HookCallSites();

private:
    static inline void (*HandleSmashedThroughBuildingPieceOG)(AFortAthenaFerretVehicle* This, const FVector& ImpactPoint, const FVector& ImpactNormal, bool bDoBoostDamage, const ABuildingActor* BuildingHitActor) = nullptr;
    static void HandleSmashedThroughBuildingPieceHK(AFortAthenaFerretVehicle* This, const FVector& ImpactPoint, const FVector& ImpactNormal, bool bDoBoostDamage, const ABuildingActor* BuildingHitActor);
    static bool AddImpactCall(AFortAthenaVehicle* This, float ImpactMagnitude, const FVector& ImpactNormal, float TransverseSpeed, bool bIsFallingImpact);
    static void SmashedThroughBuildingPieceCall(AFortAthenaFerretVehicle* This, const FVector& ImpactPoint, const FVector& ImpactNormal, const ABuildingActor* BuildingHitActor);
};
