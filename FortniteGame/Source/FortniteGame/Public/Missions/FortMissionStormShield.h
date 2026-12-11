#pragma once

#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "UObject/Stack.h"

class AFortMissionStormSafeZone;
struct FVector;

// Save the World's storm shield (StW_Storm_SafeArea_*): the shield's radius and, from 6.10, the safe areas it spawns
// from SafeAreaTemplate, which replicate in SafeAreas for the clients' maps.
class AFortMissionStormShield : public AActor
{
    DefineUnrealClass(AFortMissionStormShield, FortniteGame)
    DefineUFunction(SpawnSafeAreaAtLocation)
    DefineUFunction(RemoveAndDestroySafeArea)
    // Knockout's shields (AFortAthenaMutator_Cobalt): their radius set as they spawn, and their removal at a round's end.
    DefineUFunction(InitializeRadiusValue)
    DefineUFunction(DestroyStormShield)

public:
    DefineUProperty(UClass*, SafeAreaTemplate)
    DefineUProperty(TArray<AFortMissionStormSafeZone*>, SafeAreas)

    AFortMissionStormSafeZone* SpawnSafeAreaAtLocation(const FVector& InLocation, const float InRadius);
    bool RemoveAndDestroySafeArea(AFortMissionStormSafeZone* AreaToRemove);
    DECLARE_FUNCTION(execSpawnSafeAreaAtLocation);
    DECLARE_FUNCTION(execRemoveAndDestroySafeArea);

    static void HookNatives();
};
