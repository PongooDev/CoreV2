#pragma once

#include "GameFramework/Actor.h"
#include "UObject/Stack.h"

class ABuildingActor;
class AFortPlayerPawn;

// A bubble safe from the storm that a storm shield spawns (AFortMissionStormShield::SpawnSafeAreaAtLocation; 9.00's
// Wargames "Safety Zone": ShieldGeneratorActor_C's generators). SafeZoneRadius replicates (OnRep_ZoneRadius scales
// the mesh and calls the Blueprint's OnSafeZoneRadiusChanged).
class AFortMissionStormSafeZone : public AActor
{
    DefineUnrealClass(AFortMissionStormSafeZone, FortniteGame)
    DefineUFunction(SetSafeZoneRadius)
    DefineUFunction(OnRep_ZoneRadius)
    DefineUFunction(OnPlayerPlacedBuildingActorInRadius)

public:
    DefineUProperty(float, SafeZoneRadius)
    static bool HasSafeZoneRadius() { return Member_SafeZoneRadius.IsAvailable(); }

    void SetSafeZoneRadius(const float InRadius);
    void OnRep_ZoneRadius();
    // 8.20+ Blueprint event (11.10+ DUDEBRO_StormShield_SafeZone: pieces built in a Storm King pylon's bubble are shielded).
    void OnPlayerPlacedBuildingActorInRadius(const ABuildingActor* BuildingPlaced, const AFortPlayerPawn* ByPlayer);
    // Tells every safe zone whose radius holds the player's newly placed piece (see the .cpp for why it's here).
    static void NotifyPlayerPlacedBuildingActor(ABuildingActor* BuildingPlaced, AFortPlayerPawn* ByPlayer);
    DECLARE_FUNCTION(execSetSafeZoneRadius);

    static void HookNatives();
};
