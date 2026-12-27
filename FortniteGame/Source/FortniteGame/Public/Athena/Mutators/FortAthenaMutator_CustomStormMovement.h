#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"

struct FSafeZoneRoute
{
    DefineUnrealStruct(FSafeZoneRoute, FortniteGame)
    DefineUStructProperty(FScalableFloat, bIsEnabled)
    DefineUStructProperty(FScalableFloat, bUsePOIStartLocation)
    DefineUStructProperty(FScalableFloat, StartRadius)
    DefineUStructProperty(FScalableFloat, EndRadius)
    DefineUProperty(FGameplayTag, StartPOITag)
    DefineUProperty(FVector, StartLocation)
    DefineUProperty(FVector, EndLocation)

    static bool IsAvailable()
    {
        return Member_bIsEnabled.IsAvailable() && Member_bUsePOIStartLocation.IsAvailable() && Member_StartRadius.IsAvailable() && Member_EndRadius.IsAvailable()
            && Member_StartPOITag.IsAvailable() && Member_StartLocation.IsAvailable() && Member_EndLocation.IsAvailable();
    }
};

// Storm circles that take routes of their own (15.10). What reads a route on the clients and the curve of a phase's progress
// are the build's.
class AFortAthenaMutator_CustomStormMovement : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_CustomStormMovement, FortniteGame)

public:
    DefineUStructArrayProperty(FSafeZoneRoute, SafeZoneRoutes)
    DefineUProperty(int32_t, SafeZoneRouteIndex)

    static bool IsAvailable() { return StaticClass() && FSafeZoneRoute::IsAvailable() && Member_SafeZoneRoutes.IsAvailable() && Member_SafeZoneRouteIndex.IsAvailable(); }
};
