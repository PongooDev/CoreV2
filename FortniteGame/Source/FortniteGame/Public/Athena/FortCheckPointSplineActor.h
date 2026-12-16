#pragma once

#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "Math/Vector.h"
#include "Reflection.h"

// 12.50's Operation: Payload route (BP_Uranium_Spline_C and its kin, in the playlist's levels): a spline and its
// checkpoints. Its RegisterWithMutatorComponent hands it to AFortAthenaMutator_Uranium, which keeps it as a POI's
// SplineActor. Both getters are Blueprint events the route's Blueprint implements.
class AFortCheckPointSplineActor : public AActor
{
    DefineUnrealClass(AFortCheckPointSplineActor, FortniteGame)
    DefineUFunction(GetSplineComponent)
    DefineUFunction(GetCheckPointLocations)

public:
    static bool IsAvailable() { return StaticClass() && FindStaticFunction_GetSplineComponent() && FindStaticFunction_GetCheckPointLocations(); }

    // The USplineComponent the route follows.
    UObject* GetSplineComponent() const;
    // Where its checkpoints are, in the route's order.
    TArray<FVector> GetCheckPointLocations() const;
};
