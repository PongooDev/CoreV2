#pragma once

#include "GameFramework/Actor.h"
#include "Math/Vector.h"
#include "Reflection.h"

// A watch tower of Impossible Escape (16.40, six in the mode's levels).
class ADaybreakPOIMarkerWatchTower : public AActor
{
    DefineUnrealClass(ADaybreakPOIMarkerWatchTower, DaybreakRuntime)
    DefineUFunction(IsLocationWithinRegionalVolume)

public:
    static bool IsAvailable() { return StaticClass() && FindStaticFunction_IsLocationWithinRegionalVolume(); }
    // An event the tower's Blueprint answers. Its one caller was UEnvQueryTest_DaybreakWatchTowerOverlap.
    bool IsLocationWithinRegionalVolume(const FVector& TestLocation);
};
