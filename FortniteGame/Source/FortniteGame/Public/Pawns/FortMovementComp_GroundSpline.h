#pragma once

#include "GameFramework/MovementComponent.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// The speeds a ground spline mover is asked to reach; the server stamps Timestamp with its world time when it sets them.
// 21.40 adds SnapToNewSpeedRequestNum, so the struct is copied at the build's own size.
struct FGroundSplineSpeedData
{
    DefineUnrealStruct(FGroundSplineSpeedData, FortniteGame)
    DefineUProperty(float, Speed)
    DefineUProperty(float, Timestamp)
};

// Moves its actor along a spline on the ground: Save the World's Ride the Lightning (Mayday) escort and spotter vehicles,
// whose Blueprints call SetTargetSpeeds.
class UFortMovementComp_GroundSpline : public UMovementComponent
{
    DefineUnrealClass(UFortMovementComp_GroundSpline, FortniteGame)
    DefineUFunction(SetTargetSpeeds)

public:
    // Replicated (OnRep_TargetSpeeds); the component's tick moves towards it.
    DefineUStructProperty(FGroundSplineSpeedData, TargetSpeeds)

    void SetTargetSpeeds(const FGroundSplineSpeedData& NewTargetSpeeds);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execSetTargetSpeeds);
};
