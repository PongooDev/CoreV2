#include "pch.h"
#include "FortAthenaMutator_PlayerSpawnPod.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/Mutators/FortAthenaMutator_SynchronizedTeleport.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerSpawnPod, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogPlayerSpawnPod)

static constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;

static float RandomRange(float Min, float Max)
{
    return Min + FMath::FRand() * (Max - Min);
}

static float YawOf(const FVector& Direction)
{
    return FMath::Atan2(Direction.Y, Direction.X) / DegreesToRadians;
}

static AFortPlayerPawnAthena* LivingPawnOf(AController* Controller)
{
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    return Pawn && !Pawn->IsDead() ? Pawn : nullptr;
}

bool AFortAthenaMutator_PlayerSpawnPod::IsAvailable()
{
    return StaticClass() && FPlayerSpawnPodData::IsAvailable() && Member_PodClass.IsAvailable() && Member_ViewTargetClass.IsAvailable() && Member_PodDataArray.IsAvailable()
        && Member_TeleportMutator.IsAvailable() && Member_PreLaunchDelay.IsAvailable() && Member_FallDuration.IsAvailable() && Member_RouteYawCenter.IsAvailable()
        && Member_RouteYawDeviation.IsAvailable() && Member_RouteMinXYDistancePercent.IsAvailable() && Member_RouteMaxXYDistancePercent.IsAvailable()
        && Member_StartAltitude.IsAvailable() && Member_StartAltitudeDeviation.IsAvailable() && Member_EndLocationUpperTraceOffset.IsAvailable()
        && Member_EndLocationLowerTraceOffset.IsAvailable() && Member_EjectPawnYawSpread.IsAvailable() && Member_EjectPawnPitch.IsAvailable()
        && Member_EjectPawnImpulseMagnitude.IsAvailable();
}

void AFortAthenaMutator_PlayerSpawnPod::ResetPods()
{
#if WITH_SERVER_CODE
    // The pods destroy themselves; the cameras don't.
    TStructArray<FPlayerSpawnPodData>& Pods = PodDataArray;
    for (int32_t Index = 0; Index < Pods.Num(); ++Index)
    {
        for (const auto& ViewTarget : Pods[Index].GetViewTargets())
        {
            if (ViewTarget.Value)
            {
                ViewTarget.Value->Destroy();
            }
        }
    }
    Pods.Empty();
    ForceNetUpdate();
#endif
}

const FPlayerSpawnPodData& AFortAthenaMutator_PlayerSpawnPod::AddPod(const TArray<AActor*>& Controllers, const FVector& LandLocation, const FVector& Center)
{
    TStructArray<FPlayerSpawnPodData>& Pods = PodDataArray;
    // Unique over the match: a client that still has the last round's pods tells them apart by it.
    static int32_t NextPodID = 0;
    FPlayerSpawnPodData& Pod = Pods.AddDefaulted();
    Pod.ID = ++NextPodID;
#if WITH_SERVER_CODE
    FVector EndLocation = LandLocation;
    FVector Ground;
    const FVector TraceStart(LandLocation.X, LandLocation.Y, Center.Z + EndLocationUpperTraceOffset.GetValueAtLevel(0.0f));
    const FVector TraceEnd(LandLocation.X, LandLocation.Y, Center.Z + EndLocationLowerTraceOffset.GetValueAtLevel(0.0f));
    if (UKismetSystemLibrary::LineTraceSingleByProfile(reinterpret_cast<UObject*>(this), TraceStart, TraceEnd, FName(L"Pawn"), false, Ground))
    {
        EndLocation.Z = Ground.Z;
    }
    // Best guess: the yaw is from the zone's centre outwards, and the distance a part of the altitude.
    const float Altitude = StartAltitude.GetValueAtLevel(0.0f) + RandomRange(-1.0f, 1.0f) * StartAltitudeDeviation.GetValueAtLevel(0.0f);
    const float Yaw = YawOf(EndLocation - Center) + RouteYawCenter.GetValueAtLevel(0.0f) + RandomRange(-1.0f, 1.0f) * RouteYawDeviation.GetValueAtLevel(0.0f);
    const float Distance = Altitude * RandomRange(RouteMinXYDistancePercent.GetValueAtLevel(0.0f), RouteMaxXYDistancePercent.GetValueAtLevel(0.0f));
    Pod.EndLocation = EndLocation;
    Pod.StartLocation = EndLocation + FVector(FMath::Cos(Yaw * DegreesToRadians) * Distance, FMath::Sin(Yaw * DegreesToRadians) * Distance, Altitude);
    TArray<AActor*>& PodControllers = Pod.Controllers;
    PodControllers = Controllers;
    Pod.State = EPlayerSpawnPodState::PreLaunch;
#endif
    return Pod;
}

void AFortAthenaMutator_PlayerSpawnPod::LaunchPods()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    UClass* const Class = PodClass;
    UClass* const CameraClass = ViewTargetClass;
    if (!World || !Class)
    {
        return;
    }
    TStructArray<FPlayerSpawnPodData>& Pods = PodDataArray;
    int32_t NumPods = 0;
    int32_t NumCameras = 0;
    for (int32_t Index = 0; Index < Pods.Num(); ++Index)
    {
        FPlayerSpawnPodData& Pod = Pods[Index];
        FTransform SpawnTransform;
        SpawnTransform.SetLocation(Pod.StartLocation);
        Pod.State = EPlayerSpawnPodState::Moving;
        for (AActor* const Controller : static_cast<TArray<AActor*>&>(Pod.Controllers))
        {
            if (AFortPlayerPawnAthena* const Pawn = LivingPawnOf(reinterpret_cast<AController*>(Controller)))
            {
                static_cast<TArray<AActor*>&>(Pod.EnteredPawns).Add(reinterpret_cast<AActor*>(Pawn));
            }
        }
        // Deferred: the BeginPlay of both looks for its data by the actor.
        AActor* const PodActor = UGameplayStatics::BeginDeferredActorSpawnFromClass(World, Class, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!PodActor)
        {
            continue;
        }
        Pod.PodActor = PodActor;
        UGameplayStatics::FinishSpawningActor(PodActor, SpawnTransform);
        ++NumPods;
        for (AActor* const Controller : static_cast<TArray<AActor*>&>(Pod.Controllers))
        {
            AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller));
            AActor* const Camera = PlayerController && CameraClass ? UGameplayStatics::BeginDeferredActorSpawnFromClass(World, CameraClass, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn) : nullptr;
            if (!Camera)
            {
                continue;
            }
            // Its owner is whose view it takes (its BeginPlay calls SetViewTarget) and who may tell the server it is done.
            Camera->SetOwner(Controller);
            Pod.GetViewTargets().Add(Controller, Camera);
            UGameplayStatics::FinishSpawningActor(Camera, SpawnTransform);
            ++NumCameras;
        }
    }
    ForceNetUpdate();
    UE_LOG(LogPlayerSpawnPod, Log, TEXT("Shockwave: %d of %d pods are on their way, %d cameras"), NumPods, Pods.Num(), NumCameras);
#endif
}

void AFortAthenaMutator_PlayerSpawnPod::EjectPlayers(const FVector& Center, int32_t& OutEjected)
{
    OutEjected = 0;
#if WITH_SERVER_CODE
    TStructArray<FPlayerSpawnPodData>& Pods = PodDataArray;
    // Best guess: over the pod, clear of its collision.
    constexpr float HeightOverPod = 400.0f;
    // The magnitude is an impulse: over the 100 kg of the engine's default UCharacterMovementComponent::Mass.
    const float Speed = EjectPawnImpulseMagnitude.GetValueAtLevel(0.0f) / 100.0f;
    const float Pitch = EjectPawnPitch.GetValueAtLevel(0.0f) * DegreesToRadians;
    const float Spread = EjectPawnYawSpread.GetValueAtLevel(0.0f);
    for (int32_t Index = 0; Index < Pods.Num(); ++Index)
    {
        FPlayerSpawnPodData& Pod = Pods[Index];
        const FVector EndLocation = Pod.EndLocation;
        const TArray<AActor*>& Controllers = Pod.Controllers;
        // The client's movement of a pawn asks the pod's state first.
        Pod.LandTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
        Pod.State = EPlayerSpawnPodState::Ejected;
        for (int32_t Seat = 0; Seat < Controllers.Num(); ++Seat)
        {
            AController* const Controller = reinterpret_cast<AController*>(Controllers[Seat]);
            AFortPlayerPawnAthena* const Pawn = LivingPawnOf(Controller);
            if (!Pawn)
            {
                continue;
            }
            // Towards the zone's centre, the team side by side.
            const float Yaw = YawOf(Center - EndLocation) + (static_cast<float>(Seat) - static_cast<float>(Controllers.Num() - 1) * 0.5f) * Spread;
            const FVector Direction(FMath::Cos(Yaw * DegreesToRadians), FMath::Sin(Yaw * DegreesToRadians), 0.0f);
            const FVector Location = EndLocation + Direction * 100.0f + FVector(0.0f, 0.0f, HeightOverPod);
            const FRotator Rotation(0.0f, Yaw, 0.0f);
            Pawn->SetStasisMode(EFortPawnStasisMode::GetNone());
            reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation);
            if (AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Controller)))
            {
                PlayerController->ClientSetLocation(Location, Rotation);
                SetViewTarget(PlayerController, nullptr, 0.0f);
            }
            Pawn->LaunchCharacterJump(Direction * (FMath::Cos(Pitch) * Speed) + FVector(0.0f, 0.0f, FMath::Sin(Pitch) * Speed), true, true, true, false);
            static_cast<TArray<AActor*>&>(Pod.EjectedPawns).Add(reinterpret_cast<AActor*>(Pawn));
            ++OutEjected;
        }
    }
    ForceNetUpdate();
#endif
}

void AFortAthenaMutator_PlayerSpawnPod::SetViewTarget(AFortPlayerControllerAthena* PlayerController, AActor* ViewTarget, float BlendTime)
{
#if WITH_SERVER_CODE
    AActor* const Target = ViewTarget ? ViewTarget : (PlayerController ? reinterpret_cast<AActor*>(PlayerController->GetPawn()) : nullptr);
    if (Target)
    {
        PlayerController->SetViewTargetWithBlend(Target, BlendTime);
    }
#endif
}

// (AFortPlayerControllerAthena*, AActor*, FViewTargetTransitionParams, bool): the pod camera's Blueprint alone calls it.
void AFortAthenaMutator_PlayerSpawnPod::execSetViewTarget(UObject* Context, void* TheStack, RESULT_DECL)
{
    struct FViewTargetTransitionParams
    {
        float BlendTime;
        uint8_t BlendFunction;
        float BlendExp;
        uint32_t bLockOutgoing;
    };
    P_GET_OBJECT(AFortPlayerControllerAthena, PlayerController);
    P_GET_OBJECT(AActor, ViewTarget);
    P_GET_STRUCT(FViewTargetTransitionParams, TransitionParams);
    P_GET_UBOOL(bUnused);
    P_FINISH;
    static_cast<AFortAthenaMutator_PlayerSpawnPod*>(Context)->SetViewTarget(PlayerController, ViewTarget, TransitionParams.BlendTime);
}

void AFortAthenaMutator_PlayerSpawnPod::HookNatives()
{
#if WITH_SERVER_CODE
    // 15.10's exec (0xFA9210) steps its four parameters and calls the shared empty function.
    UFunction* const Function = FindStaticFunction_SetViewTarget();
    if (IsAvailable() && Function && Function->NumParms == 4 && Finder::ExecRunsStub(Function) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        Function->SetNativeFunc(&execSetViewTarget);
    }
#endif
}
