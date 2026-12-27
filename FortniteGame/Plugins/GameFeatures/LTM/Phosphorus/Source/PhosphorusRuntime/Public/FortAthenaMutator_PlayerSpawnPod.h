#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GameplayEffect.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AActor;
class AFortAthenaMutator_SynchronizedTeleport;
class AFortPlayerControllerAthena;

// 15.10's order.
enum class EPlayerSpawnPodState : uint8_t
{
    Setup,
    PreLaunch,
    Moving,
    Landed,
    Ejected
};

struct FPlayerSpawnPodData
{
    using FViewTargets = TMap<AActor*, AActor*>;

    DefineUnrealStruct(FPlayerSpawnPodData, PhosphorusRuntime)
    DefineUProperty(int32_t, ID)
    DefineUProperty(FVector, EndLocation)
    DefineUProperty(TArray<AActor*>, Controllers)
    DefineUProperty(TArray<AActor*>, EnteredPawns)
    DefineUProperty(TArray<AActor*>, EjectedPawns)
    DefineUProperty(EPlayerSpawnPodState, State)
    DefineUProperty(FVector, StartLocation)
    DefineUProperty(AActor*, PodActor)
    DefineUProperty(float, LandTime)
    // ViewTargetsByPlayerController: the camera of each player in the pod. Not replicated: a camera replicates its pod's ID.
    FViewTargets& GetViewTargets() const { return Reflection::AccessMember<FViewTargets>(this, Member_ViewTargetsByPlayerController); }

private:
    static inline Reflection::FMemberInfo Member_ViewTargetsByPlayerController{ &StaticReflectionOwner, TEXT("ViewTargetsByPlayerController"), sizeof(FViewTargets), Reflection::EMemberKind::Value, nullptr };

public:
    static bool IsAvailable()
    {
        return Member_ID.IsAvailable() && Member_EndLocation.IsAvailable() && Member_Controllers.IsAvailable() && Member_EnteredPawns.IsAvailable() && Member_EjectedPawns.IsAvailable()
            && Member_State.IsAvailable() && Member_StartLocation.IsAvailable() && Member_PodActor.IsAvailable() && Member_ViewTargetsByPlayerController.IsAvailable()
            && Member_LandTime.IsAvailable();
    }
};

// The pods a round's teams come down in (15.10, Shockwave). The pod's and the camera's Blueprints are whole: each finds its
// data here, by the actor on the server and by its replicated ID on a client, and moves itself. The build also keeps what
// the pawns in a pod may do. Everything that fills PodDataArray, spawns the pods and lets the players out is stripped.
class AFortAthenaMutator_PlayerSpawnPod : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_PlayerSpawnPod, PhosphorusRuntime)
    DefineUFunction(SetViewTarget)

public:
    DefineUProperty(UClass*, PodClass)
    DefineUProperty(UClass*, ViewTargetClass)
    DefineUStructArrayProperty(FPlayerSpawnPodData, PodDataArray)
    DefineUProperty(AFortAthenaMutator_SynchronizedTeleport*, TeleportMutator)
    DefineUStructProperty(FScalableFloat, PreLaunchDelay)
    DefineUStructProperty(FScalableFloat, FallDuration)
    DefineUStructProperty(FScalableFloat, RouteYawCenter)
    DefineUStructProperty(FScalableFloat, RouteYawDeviation)
    DefineUStructProperty(FScalableFloat, RouteMinXYDistancePercent)
    DefineUStructProperty(FScalableFloat, RouteMaxXYDistancePercent)
    DefineUStructProperty(FScalableFloat, StartAltitude)
    DefineUStructProperty(FScalableFloat, StartAltitudeDeviation)
    DefineUStructProperty(FScalableFloat, EndLocationUpperTraceOffset)
    DefineUStructProperty(FScalableFloat, EndLocationLowerTraceOffset)
    DefineUStructProperty(FScalableFloat, EjectPawnYawSpread)
    DefineUStructProperty(FScalableFloat, EjectPawnPitch)
    DefineUStructProperty(FScalableFloat, EjectPawnImpulseMagnitude)

    static bool IsAvailable();

    // Core's names: the round's mutator drives these. AddPod gives a team its pod's route, which ends on the ground at
    // LandLocation and starts high over the side away from Center; LaunchPods spawns the pods; EjectPlayers lets out who
    // came down in them, OutEjected of them.
    void ResetPods();
    const FPlayerSpawnPodData& AddPod(const TArray<AActor*>& Controllers, const FVector& LandLocation, const FVector& Center);
    void LaunchPods();
    void EjectPlayers(const FVector& Center, int32_t& OutEjected);

    // Epic's; the blend is by its time alone. Without a ViewTarget the player views their own pawn again.
    void SetViewTarget(AFortPlayerControllerAthena* PlayerController, AActor* ViewTarget, float BlendTime);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execSetViewTarget);
};
