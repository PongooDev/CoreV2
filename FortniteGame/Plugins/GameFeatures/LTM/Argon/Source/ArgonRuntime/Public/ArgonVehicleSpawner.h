#pragma once

#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Reflection.h"
#include "UObject/PrimaryAssetId.h"

class AFortAthenaVehicle;

// A place for one of Rally Royale's cars. An AActor, not one of the vehicle spawners the game mode knows.
class AArgonVehicleSpawner : public AActor
{
    DefineUnrealClass(AArgonVehicleSpawner, ArgonRuntime)

public:
    // The cars this place may have, of those the mutator's VehicleOptionsList has enabled. None: any of them.
    DefineUProperty(TArray<FPrimaryAssetId>, OverrideVehicleAssetIds)
    DefineUProperty(ESpawnActorCollisionHandlingMethod, SpawnVehicleCollisionHandlingMethod)

    static bool IsAvailable() { return StaticClass() && Member_OverrideVehicleAssetIds.IsAvailable() && Member_SpawnVehicleCollisionHandlingMethod.IsAvailable(); }

    // Best guess at the name: 14.30 has no code of the class left.
    AFortAthenaVehicle* SpawnVehicle(UClass* VehicleClass, float FuelPercent);
};
