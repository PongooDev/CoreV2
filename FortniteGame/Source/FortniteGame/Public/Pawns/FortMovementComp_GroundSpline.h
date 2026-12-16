#pragma once

#include "GameFramework/MovementComponent.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

// The speeds a ground spline mover is asked to reach; the server stamps Timestamp with its world time when it sets them.
// 21.40 adds SnapToNewSpeedRequestNum, so the struct is copied at the build's own size.
struct FGroundSplineSpeedData
{
    DefineUnrealStruct(FGroundSplineSpeedData, FortniteGame)
    DefineUProperty(float, Speed)
    DefineUProperty(float, Acceleration)
    DefineUProperty(float, YawSpeed)
    DefineUProperty(float, YawAcceleration)
    DefineUProperty(float, Timestamp)

public:
    static bool HasSpeeds() { return StaticStruct() && Member_Speed.IsAvailable() && Member_Acceleration.IsAvailable() && Member_Timestamp.IsAvailable(); }
};

// Moves its actor along a spline on the ground: Save the World's Ride the Lightning (Mayday) escort and spotter vehicles,
// whose Blueprints call SetTargetSpeeds, and 12.50's Operation: Payload cart (AFortPlayerPushableCart).
class UFortMovementComp_GroundSpline : public UMovementComponent
{
    DefineUnrealClass(UFortMovementComp_GroundSpline, FortniteGame)
    DefineUFunction(SetTargetSpeeds)
    DefineUFunction(SetSpline)

public:
    // Replicated (OnRep_TargetSpeeds); the component's tick moves towards it.
    DefineUStructProperty(FGroundSplineSpeedData, TargetSpeeds)
    // (int32 SplinePointIndex, bool bWasMovingForward): the component's tick crossed one of its spline's points.
    DefineUProperty(FMulticastScriptDelegate, OnCrossedSplinePoint)

    void SetTargetSpeeds(const FGroundSplineSpeedData& NewTargetSpeeds);
    // The game's own (BlueprintAuthorityOnly, 12.50 exec 0x29B1BB0): travel along NewTravelSpline from NewDistanceOnSpline.
    void SetSpline(UObject* NewTravelSpline, float NewDistanceOnSpline);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execSetTargetSpeeds);
};
