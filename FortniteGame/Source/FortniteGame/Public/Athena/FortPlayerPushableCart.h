#pragma once

#include "Building/BuildingActor.h"
#include "Containers/Array.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaMutator_Uranium;
class AFortCheckPointSplineActor;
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
// movement's OnCrossedSplinePoint to it (BeginPlay 0x1A0BB60 keeps only a stripped call with MovementComponent), so
// SetSpline is Core's, from the round machine (AFortAthenaMutator_Uranium::SetupForNextRound).
class AFortPlayerPushableCart : public ABuildingActor
{
    DefineUnrealClass(AFortPlayerPushableCart, FortniteGame)
    DefineUFunction(OnRep_TeamRoles)
    DefineUFunction(OnRep_CurrentCheckpoint)
    DefineUFunction(OnSplinePointReached)
    DefineUFunction(OnSplineSet)

public:
    DefineUProperty(UFortMovementComp_GroundSpline*, MovementComponent)
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_Uranium>, UraniumMutatorOwner)
    DefineUProperty(TWeakObjectPtr<UObject>, SplineComponent)
    DefineUProperty(TArray<int32_t>, SplineCheckPointIndices)
    DefineUProperty(uint8_t, CurrentCheckPoint)
    DefineUStructProperty(FTeamRoles, TeamRoles)
    DefineUProperty(bool, bIsPushable)

    static bool IsAvailable() { return StaticClass() && FTeamRoles::StaticStruct() && Member_UraniumMutatorOwner.IsAvailable() && Member_TeamRoles.IsAvailable(); }
    // What SetSpline needs: the route's members and the movement's SetSpline.
    static bool HasRoute();

    // Core's (see the class comment): the cart travels SplineActor's route from its checkpoint CheckPointIndex.
    bool SetSpline(AFortCheckPointSplineActor* SplineActor, int32_t CheckPointIndex);
    void OnRep_CurrentCheckpoint();
};
