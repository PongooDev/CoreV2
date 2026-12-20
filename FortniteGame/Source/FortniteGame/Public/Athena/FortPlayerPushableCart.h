#pragma once

#include "Building/BuildingActor.h"
#include "GameplayEffect.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
#include "Containers/Array.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaMutator_Uranium;
class AFortCheckPointSplineActor;
class AFortPlayerPawn;
class UFortMovementComp_GroundSpline;

// Which team pushes a cart and which defends it.
struct FTeamRoles
{
    DefineUnrealStruct(FTeamRoles, FortniteGame)
    DefineUProperty(uint8_t, PusherTeam)
    DefineUProperty(uint8_t, DefenderTeam)
};

// 12.50's Operation: Payload cart (BP_Uranium_PushCart_C), an ABuildingGameplayActor in the game. Core declares no
// ABuildingGameplayActor, so this derives from its ABuildingActor. OnRep_TeamRoles (12.50 0x1A25980) broadcasts
// PlayerPushableCartOnTeamsRolesChanged with TeamRoles; the mutator's OnRep_PushCart binds its handlers to it.
//
// The cart's route: its SplineComponent and the spline point of each checkpoint (SplineCheckPointIndices, the first the
// route's start). OnSplinePointReached (12.50 0x1A26D90, intact) moves CurrentCheckPoint on and broadcasts
// OnCheckPointReached as the movement crosses the next checkpoint's point; nothing in 12.50 sets the route or binds the
// movement's OnCrossedSplinePoint to it (BeginPlay 0x1A0BB60's one stripped call is SetTargetSpeeds(SpeedData)), so
// SetSpline is Core's, from the round machine (AFortAthenaMutator_Uranium::SetupForNextRound).
//
// The push area: BP_Uranium_PushCart_C's push-area shape calls AddPlayerToPushArea/RemovePlayerFromPushArea on its overlaps
// (the C++ class overrides no overlap and has no handler UFunction). Both share the stepping exec 0x69D880 that calls the
// empty 0x6879A0, as SetNearCheckpoint's (0x11874A0) does, so they get their own natives. The rest is intact: OnRep_
// TotalActivePushers/Defenders (0x1A26490) broadcast OnPushersOrDefendersChanged, OnRep_bIsNearCheckpoint broadcasts
// OnCartApproachingCheckPoint, GetDesiredSpeed (0x1A14E50) is BasePushSpeed * PushSpeedPercentPerPusher while it is
// pushable with pushers and no defenders, and the movement's tick (0x20C1FD0) eases to the target speeds SetTargetSpeeds
// gives it (BeginPlay 0x1A0BB60 hands it SpeedData).
class AFortPlayerPushableCart : public ABuildingActor
{
    DefineUnrealClass(AFortPlayerPushableCart, FortniteGame)
    DefineUFunction(OnRep_TeamRoles)
    DefineUFunction(OnRep_CurrentCheckpoint)
    DefineUFunction(OnSplinePointReached)
    DefineUFunction(OnSplineSet)
    DefineUFunction(AddPlayerToPushArea)
    DefineUFunction(RemovePlayerFromPushArea)
    DefineUFunction(SetNearCheckpoint)
    DefineUFunction(OnRep_TotalActivePushers)
    DefineUFunction(OnRep_TotalActiveDefenders)
    DefineUFunction(OnRep_bIsNearCheckpoint)
    DefineUFunction(GetDesiredSpeed)
    DefineUFunction(GetDistanceToNextCheckPoint)
    DefineUFunction(GetTransformAtCheckPoint)
    DefineUFunction(GetCartDistanceAlongSpline)
    DefineUFunction(GetSplineDistanceAtCheckPoint)

public:
    // No parameters: OnRep_TotalActivePushers and OnRep_TotalActiveDefenders broadcast it (12.50 0x1A26490).
    DefineUProperty(FMulticastScriptDelegate, OnPushersOrDefendersChanged)
    // (bool bNewPlayerPushable)
    DefineUProperty(FMulticastScriptDelegate, OnCartPlayerPushableChanged)
    // (AFortPlayerPawn* PlayerState, bool bPlayerIsAPusher), as 12.50 names the parameters.
    DefineUProperty(FMulticastScriptDelegate, OnPlayerEnteredPushArea)
    DefineUProperty(FMulticastScriptDelegate, OnPlayerExitedPushArea)
    DefineUProperty(UFortMovementComp_GroundSpline*, MovementComponent)
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_Uranium>, UraniumMutatorOwner)
    DefineUProperty(TWeakObjectPtr<UObject>, SplineComponent)
    DefineUProperty(TArray<int32_t>, SplineCheckPointIndices)
    DefineUProperty(uint8_t, CurrentCheckPoint)
    DefineUStructProperty(FTeamRoles, TeamRoles)
    DefineUProperty(bool, bIsPushable)
    DefineUProperty(uint8_t, TotalActivePushers)
    DefineUProperty(uint8_t, TotalActiveDefenders)
    DefineUStructProperty(FScalableFloat, Acceleration)
    DefineUStructProperty(FScalableFloat, Deceleration)
    DefineUStructProperty(FScalableFloat, YawSpeed)
    DefineUProperty(bool, bIsNearCheckpoint)

    static bool IsAvailable() { return StaticClass() && FTeamRoles::StaticStruct() && Member_UraniumMutatorOwner.IsAvailable() && Member_TeamRoles.IsAvailable(); }
    // What SetSpline needs: the route's members and the movement's SetSpline.
    static bool HasRoute();

    // Core's (see the class comment): the cart travels SplineActor's route from its checkpoint CheckPointIndex.
    bool SetSpline(AFortCheckPointSplineActor* SplineActor, int32_t CheckPointIndex);
    void OnRep_CurrentCheckpoint();
    // A BlueprintImplementableEvent (21.40 thunk 0x1485122E0): the cart Blueprint's override, if it has one.
    void OnSplineSet();

    // What the push area needs: its members and UFunctions, and the movement's restored SetTargetSpeeds.
    static bool HasPushArea();
    static bool HasPushersOrDefendersChanged() { return Member_OnPushersOrDefendersChanged.IsAvailable(); }
    void AddPlayerToPushArea(AFortPlayerPawn* PlayerToAdd);
    void RemovePlayerFromPushArea(AFortPlayerPawn* PlayerToRemove);
    void SetNearCheckpoint(bool bNear);
    // Core's name (21.40's unknown): bIsPushable changes, OnCartPlayerPushableChanged is broadcast and the speed follows.
    void SetIsPlayerPushable(bool bNewPlayerPushable);
    float GetDesiredSpeed() const;
    float GetDistanceToNextCheckPoint() const;
    // The game's own (12.50 exec 0x2A425D0): where checkpoint CheckPointIndex of the route is; false without a route.
    bool GetTransformAtCheckPoint(FTransform& OutTransform, int32_t CheckPointIndex) const;
    // The game's own, intact in 12.50 (the HUD's progress bar reads them): how far along the route the cart and a
    // checkpoint are. -1 without the UFunction.
    static bool HasRouteDistances() { return HasRoute() && FindStaticFunction_GetCartDistanceAlongSpline() && FindStaticFunction_GetSplineDistanceAtCheckPoint(); }
    float GetCartDistanceAlongSpline() const;
    float GetSplineDistanceAtCheckPoint(int32_t CheckPointIndex) const;
    // Core's: the route's place and heading DistanceAlongSpline along it (clamped to the route); false without a route.
    bool GetRouteLocationAtDistance(float DistanceAlongSpline, FVector& OutLocation, FRotator& OutRotation) const;
    // Core's: the route spline's length (USplineComponent::GetSplineLength); -1 without a route.
    float GetRouteLength() const;

    static void HookNatives();

private:
    DECLARE_FUNCTION(execAddPlayerToPushArea);
    DECLARE_FUNCTION(execRemovePlayerFromPushArea);
    DECLARE_FUNCTION(execSetNearCheckpoint);
    // Core's name: TotalActivePushers/TotalActiveDefenders from the area's pawns, and the movement's new target speed.
    void UpdatePushers();
    void UpdateSpeedData();
    // 21.40's unreflected ActivePushers and ActiveDefenders (TArray<TWeakObjectPtr<AFortPlayerPawn>>) and SpeedData
    // (FGroundSplineSpeedData), at the build's own place: the 0x20 before TotalActivePushers (12.50 +0x830, +0x840) and the
    // padding after YawSpeed (+0x8F8).
    TArray<TWeakObjectPtr<AFortPlayerPawn>>& GetActivePushers() const;
    TArray<TWeakObjectPtr<AFortPlayerPawn>>& GetActiveDefenders() const;
    FGroundSplineSpeedData& GetSpeedData() const;
};
