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
    static bool HasSafeAreas() { return Member_SafeAreas.IsAvailable(); }
    // The radius the shield's inside test uses (12.50 +0x2F0, read through its safe-zone interface, 0x189B220): a 2D
    // distance from the shield's root. -1 until InitializeRadiusValue (0x20A6ED0) sets it with ReplicatedRadius.
    DefineUProperty(float, CurrentLocalRadius)
    static bool HasCurrentLocalRadius() { return Member_CurrentLocalRadius.IsAvailable(); }
    // 12.61 reflects it; DUDEBRO_StormShield (12.61) leaves it false. Read through IsAntiStormShield.
    DefineBitfieldUProperty(bAntiStormShield)

    // 21.40 0x14A413D30: returns bAntiStormShield. False where the build doesn't reflect it.
    bool IsAntiStormShield() const { return Member_bAntiStormShield.IsAvailable() && bAntiStormShield; }

    AFortMissionStormSafeZone* SpawnSafeAreaAtLocation(const FVector& InLocation, const float InRadius);
    bool RemoveAndDestroySafeArea(AFortMissionStormSafeZone* AreaToRemove);
    DECLARE_FUNCTION(execSpawnSafeAreaAtLocation);
    DECLARE_FUNCTION(execRemoveAndDestroySafeArea);

    static void HookNatives();
};
