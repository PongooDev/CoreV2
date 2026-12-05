#pragma once

#include "Containers/Array.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Missions/FortMission.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AActor;
class UEnvQuery;
class UEnvQueryInstanceBlueprintWrapper;
class UFunction;

// One kind of vehicle the mission places: between MinSpawnCount and MaxSpawnCount of VehicleClass, each SpawnOffset above
// a spot of the mission's SpawnLocationQuery, which gets OccupiedLocationGameplayEffect while the vehicle lives (7.40+).
struct FMissionVehicleSpawnSet
{
    DefineUnrealStruct(FMissionVehicleSpawnSet, FortniteGame)

public:
    DefineUProperty(UClass*, VehicleClass)
    DefineUProperty(int32_t, MinSpawnCount)
    DefineUProperty(int32_t, MaxSpawnCount)
    DefineUProperty(FVector, SpawnOffset)
    DefineUProperty(UClass*, OccupiedLocationGameplayEffect)
    DefineUProperty(int32_t, OccupiedLocationGameplayEffectLevel)
};

// Save the World's placed vehicles (7.40+): Mission_VehiclePlacement_C (SharedMissionLists, every zone but Survival,
// Horde, the Keep, the Outpost and the Storm Shields) places 7 to 10 hoverboards (JackalVehicle_Campaign_C) on
// EQS_HoverboardPlacementQuery's spots (Tiered_QuestItem_Large_Child placements, 1536+ apart through
// ContextHoverboardsAlreadyPlaced), each spot marked with GE_ActivitiesLocationUsed (Activities.Placement.LocationUsed,
// which the query's tag test filters out).
// The class's only native override, BeginPlay, keeps only its Super call in every client build from 9.21 to 11.20
// (11.11 vtable 0x4D1D2B8 slot 0x61 = 0x3FFFA0 `jmp AActor::BeginPlay`; 10.00 slot 0x60 = 0x3AA510), and
// VehicleDestroyed's exec is the shared stub (11.20 0x1F5CB90): no hoverboard was ever placed. 21.40 keeps the state the
// body needs (CurrentVehicleCountMap, MaxVehicleCountMap, VehiclePlacementInfoMap: vehicle -> {PlacementActor,
// AppliedGameplayEffectHandle}); Core keeps it beside the mission (TMaps of its own) instead of in the unreflected maps.
class AFortMission_VehicleSpawn : public AFortMission
{
    DefineUnrealClass(AFortMission_VehicleSpawn, FortniteGame)
    DefineUFunction(VehicleDestroyed)

public:
    DefineUStructArrayProperty(FMissionVehicleSpawnSet, SpawnSets)
    DefineUProperty(UEnvQuery*, SpawnLocationQuery)

    void BeginPlay();
    // Bound to each placed vehicle's OnDestroyed: frees its spot and places another (best guess, see the body).
    void VehicleDestroyed(AActor* InVehicle);
    // The spawn query's end (Core's: Epic's ran it as an instant query, which the client builds don't link).
    void OnSpawnQueryFinished(UEnvQueryInstanceBlueprintWrapper* QueryInstance);

    static void HookVTables();

private:
    void SpawnNextVehicle();
    void SpawnVehicleAt(int32_t SpawnSetIndex, AActor* PlacementActor);

    DECLARE_FUNCTION(execVehicleDestroyed);
    DECLARE_FUNCTION(execOnSpawnQueryFinished);
    static void BeginPlayHK(AFortMission_VehicleSpawn* This);
    static inline void (*BeginPlayOG)(AFortMission_VehicleSpawn*) = nullptr;
    static inline UFunction* OnSpawnQueryFinishedFunction = nullptr;
};
