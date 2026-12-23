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

// Where the server put the mover on its spline, and the server's world time then (12.50: 0x18 at the component's +0x180).
struct FGroundSplineMovement
{
    DefineUnrealStruct(FGroundSplineMovement, FortniteGame)
    DefineUProperty(float, DistanceAlongSpline)
    DefineUProperty(UObject*, SplineComponent)
    DefineUProperty(float, Timestamp)

public:
    static bool HasMovement() { return StaticStruct() && Member_DistanceAlongSpline.IsAvailable() && Member_SplineComponent.IsAvailable() && Member_Timestamp.IsAvailable(); }
};

// 13.40's name for it, with a count of the server's teleports: a client whose own copy is behind it, or on another spline,
// takes the replicated place at once (OnRep_ReplicatedSplineLocationData, 13.40 0x2719360).
struct FGroundSplineLocationData
{
    DefineUnrealStruct(FGroundSplineLocationData, FortniteGame)
    DefineUProperty(float, DistanceAlongSpline)
    DefineUProperty(UObject*, SplineComponent)
    DefineUProperty(int32_t, TeleportRequestNum)
    DefineUProperty(float, Timestamp)

public:
    static bool HasLocationData()
    {
        return StaticStruct() && Member_DistanceAlongSpline.IsAvailable() && Member_SplineComponent.IsAvailable() && Member_TeleportRequestNum.IsAvailable() && Member_Timestamp.IsAvailable();
    }
};

// Moves its actor along a spline on the ground: Save the World's Ride the Lightning (Mayday) escort and spotter vehicles,
// whose Blueprints call SetTargetSpeeds, and 12.50's Operation: Payload cart (AFortPlayerPushableCart).
class UFortMovementComp_GroundSpline : public UMovementComponent
{
    DefineUnrealClass(UFortMovementComp_GroundSpline, FortniteGame)
    DefineUFunction(SetTargetSpeeds)
    DefineUFunction(SetSpline)
    DefineUFunction(MulticastTeleportToDistanceOnSpline)
    DefineUFunction(TeleportToDistanceOnSpline)
    DefineUFunction(GetSplineDistance)
    DefineUFunction(GetTransformAtDistanceOnSpline)

public:
    // Replicated (OnRep_ReplicatedTargetSpeeds; TargetSpeeds before 13.40); the component's tick moves towards it.
    DefineRenamedUStructProperty(FGroundSplineSpeedData, ReplicatedTargetSpeeds, TargetSpeeds)
    // Replicated (OnRep_SplineMovement, 12.50 0x20BF4A0): a client without a spline takes this one and teleports to the
    // distance; one with a spline corrects towards it.
    DefineUStructProperty(FGroundSplineMovement, ReplicatedSplineMovement)
    // Replicated, from 13.40 in ReplicatedSplineMovement's place.
    DefineUStructProperty(FGroundSplineLocationData, ReplicatedSplineLocationData)
    DefineUProperty(UObject*, AbilitySystemComponent)
    // (int32 SplinePointIndex, bool bWasMovingForward): the component's tick crossed one of its spline's points.
    DefineUProperty(FMulticastScriptDelegate, OnCrossedSplinePoint)
    // Replicated, off by default (the constructor, 12.50 0x20BAD80, leaves it clear): the tick (0x20C1FD0) moves nothing on
    // the server or a client without it. Only its owner sets it (BP_MaydayEscortVehicle's overheat clears and sets it).
    DefineBitfieldUProperty(bTickGroundSplineMovement)

    void SetTargetSpeeds(const FGroundSplineSpeedData& NewTargetSpeeds);
    // The game's own (BlueprintAuthorityOnly, 12.50 exec 0x29B1BB0): travel along NewTravelSpline from NewDistanceOnSpline.
    // Its intact part (0x20C04A0) sets the spline and distance; the stripped server part is restored after it. 13.40 strips
    // all of it.
    void SetSpline(UObject* NewTravelSpline, float NewDistanceOnSpline);
    // The game's own NetMulticast (12.50 exec 0x29B1A80, _Implementation 0x20BEC30, intact): on authority SetSpline and a
    // teleport of the updated component to Distance; on a client, ReplicatedSplineMovement and OnRep_SplineMovement.
    void MulticastTeleportToDistanceOnSpline(UObject* NewTravelSpline, float Distance);
    // 13.40 replaces that multicast with this server function (stripped there); older builds get the multicast.
    void TeleportToDistanceOnSpline(UObject* NewTravelSpline, float Distance);
    float GetSplineDistance() const;
    bool GetTransformAtDistanceOnSpline(FTransform& OutTransform, float Distance) const;
    static bool HasTickGroundSplineMovement() { return Member_bTickGroundSplineMovement.IsAvailable(); }
    static bool HasReplicatedSplineMovement() { return FGroundSplineMovement::HasMovement() && Member_ReplicatedSplineMovement.IsAvailable(); }

    // Whether the build has 13.40's members, laid out as there (21.40 has the same order).
    static bool HasSplineLocationData();

    static void HookNatives();

private:
    // 21.40's names, unreflected: each local copy follows the replicated one.
    FGroundSplineLocationData& GetLocalSplineLocationData() const;
    int32_t& GetCurrentSplinePointServerOnly() const;
    TArray<FQuat>& GetGroundCheckPlanes() const;

    DECLARE_FUNCTION(execSetTargetSpeeds);
    DECLARE_FUNCTION(execSetSpline);
    DECLARE_FUNCTION(execTeleportToDistanceOnSpline);
};
