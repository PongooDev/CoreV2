#pragma once

#include "GameFramework/Actor.h"

// Battle Royale's placed vehicle spawners (Athena_VehicleSpawner_C and Athena_CannonSpawner_C derive from it). Up to 9.30
// the Blueprint did everything: it bound SpawnVehicle to the game mode's OnMapInfoInitialized and asked the game mode's
// ShouldSpawnVehicle before it spawned. 9.40 (CL-7315705) moved both into native code, BeginPlay (slot 0x60) and
// SpawnVehicle as a BlueprintNativeEvent (its _Implementation slot 0xC0), and compiled them out: BeginPlay is a lone jmp
// to AActor::BeginPlay (0x39C9C0 -> 0x2CDE540), the _Implementation the shared empty function, ShouldSpawnVehicle is
// gone, and nothing called SpawnVehicle. The Blueprint's SpawnVehicle (the parent call, AreAthenaVehiclesEnabled,
// GetVehicleClassOverride, the NoVehicle calendar event, the spawn, then K2_DestroyActor) is intact.
class AFortAthenaVehicleSpawner : public AActor
{
    DefineUnrealClass(AFortAthenaVehicleSpawner, FortniteGame)
    DefineUFunction(SpawnVehicle)
    DefineUFunction(GetVehicleClass)

public:
    // 9.40+: SpawnVehicle is native (FUNC_Native) and the game mode has no ShouldSpawnVehicle, so the spawners' server
    // code is Core's.
    static bool HasNativeSpawnVehicle();

    void BeginPlay();
    // The BlueprintNativeEvent: the Blueprint's override, which spawns the vehicle.
    void SpawnVehicle();
    UClass* GetVehicleClass() const;

    static void HookVTables();

private:
    static void BeginPlayHK(AFortAthenaVehicleSpawner* This);
    static inline void (*BeginPlayOG)(AFortAthenaVehicleSpawner* This) = nullptr;
};
