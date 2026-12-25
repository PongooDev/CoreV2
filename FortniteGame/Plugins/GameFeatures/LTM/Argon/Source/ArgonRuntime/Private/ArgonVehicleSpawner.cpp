#include "pch.h"
#include "ArgonVehicleSpawner.h"
#include "Engine/World.h"
#include "FortDagwoodVehicle.h"
#include "Math/Transform.h"
#include "Templates/Casts.h"

AFortAthenaVehicle* AArgonVehicleSpawner::SpawnVehicle(UClass* VehicleClass, float FuelPercent)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    if (!World || !VehicleClass)
    {
        return nullptr;
    }
    const FTransform Place = GetTransform();
    FTransform SpawnTransform;
    SpawnTransform.Rotation = Place.Rotation;
    SpawnTransform.SetLocation(Place.GetLocation());
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = SpawnVehicleCollisionHandlingMethod;
    AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(World->SpawnActor(VehicleClass, &SpawnTransform, SpawnInfo));
    AFortDagwoodVehicle* const Car = AFortDagwoodVehicle::StaticClass() && Vehicle ? Cast<AFortDagwoodVehicle>(reinterpret_cast<UObject*>(Vehicle)) : nullptr;
    // Over the fuel the car rolled for itself as it began play.
    if (Car && FuelPercent > 0.0f)
    {
        Car->SetFuel(Car->GetFuelCapacity() * FuelPercent);
    }
    return Vehicle;
#else
    return nullptr;
#endif
}
