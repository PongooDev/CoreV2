#include "pch.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "Log.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortGroundSpline, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortGroundSpline)

static void StartReplicatedSplineMovementUpdates(UFortMovementComp_GroundSpline* Component);

void UFortMovementComp_GroundSpline::SetTargetSpeeds(const FGroundSplineSpeedData& NewTargetSpeeds)
{
#if WITH_SERVER_CODE
    // 12.30 (CL-12624643) 0x20259B0, which 12.40 strips: on authority only, and only once the world has a game state.
    AActor* Owner = GetOwner();
    if (!Owner || static_cast<ENetRole>(Owner->Role) != ROLE_Authority)
    {
        return;
    }
    UWorld* World = GetWorld();
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return;
    }
    FGroundSplineSpeedData& Speeds = TargetSpeeds;
    FGroundSplineSpeedData::StaticStruct()->CopyScriptStruct(&Speeds, &NewTargetSpeeds);
    Speeds.Timestamp = GameState->GetServerWorldTimeSeconds();
    if (Speeds.Speed > 0.0f)
    {
        StartReplicatedSplineMovementUpdates(this);
    }
#endif
}

// Core's best guess at SetSpline's stripped server part. Nothing in 12.50 writes ReplicatedSplineMovement on the server, yet
// OnRep_SplineMovement is how a client that joins later gets the spline, and the client half of
// MulticastTeleportToDistanceOnSpline (0x20BEC30) fills it the same way: the distance, the spline and the server's world time
// (Timestamp, which the OnRep extrapolates from).
static void SetReplicatedSplineMovement(UFortMovementComp_GroundSpline* Component, UObject* NewTravelSpline, float NewDistanceOnSpline)
{
#if WITH_SERVER_CODE
    AActor* const Owner = Component->GetOwner();
    if (!NewTravelSpline || !Owner || static_cast<ENetRole>(Owner->Role) != ROLE_Authority || !UFortMovementComp_GroundSpline::HasReplicatedSplineMovement())
    {
        return;
    }
    UWorld* const World = Component->GetWorld();
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    FGroundSplineMovement& Movement = Component->ReplicatedSplineMovement;
    Movement.DistanceAlongSpline = FMath::Max(NewDistanceOnSpline, 0.f);
    Movement.SplineComponent = NewTravelSpline;
    Movement.Timestamp = GameState ? GameState->GetServerWorldTimeSeconds() : -1.f;
    UE_LOG(LogFortGroundSpline, Log, TEXT("Ground spline: %s replicates %.0f along %s, timestamp %.2f (placed)"), *Owner->GetName(),
        static_cast<float>(Movement.DistanceAlongSpline), *NewTravelSpline->GetName(), static_cast<float>(Movement.Timestamp));
#endif
}

// The component's DistanceAlongSpline (12.50 +0x1C8) isn't reflected; the cart's GetCartDistanceAlongSpline (12.50 body
// 0x1A140B0) returns it as it is. -1 for any other owner.
static float GetDistanceAlongSpline(const UFortMovementComp_GroundSpline* Component)
{
    AFortPlayerPushableCart* const Cart = Cast<AFortPlayerPushableCart>(Component->GetOwner());
    return Cart ? Cart->GetCartDistanceAlongSpline() : -1.0f;
}

// Seconds between the server's ReplicatedSplineMovement writes while the mover moves. A client snaps back to the
// replicated distance once it is 3 s of travel and 500 uu past it (the constructor's +0x154 and +0x158, read by the tick at
// 0x20C2369), and otherwise eases out the error each OnRep_SplineMovement works out from the timestamp. A quarter second
// keeps the replicated distance well inside that at the cart's top speed (378 uu/s with four pushers).
static constexpr float ReplicatedSplineMovementInterval = 0.25f;

// The looping timer of each mover whose replicated movement is being kept up, and the distance it last wrote. Epic's
// tick needed neither; the build's layout has no room for them.
struct FReplicatedSplineMovementTimer
{
    FTimerHandle Handle;
    float LastDistance = -1.0f;
};
static TMap<const UFortMovementComp_GroundSpline*, FReplicatedSplineMovementTimer> ReplicatedSplineMovementTimers;

// Core's best guess at the server code the 12.50 tick (0x20C1FD0) lost: on authority it moves DistanceAlongSpline and
// broadcasts OnCrossedSplinePoint, but nothing in the build writes ReplicatedSplineMovement after placement, so every
// client snapped its cart back to the distance it was placed at (ClientOnlySnapToServerLocationAndSpeed, then
// MulticastTeleportToDistanceOnSpline to ReplicatedSplineMovement's distance) while the server's cart, which players
// collide with, went on. Epic likely wrote it from the authority branch of that tick; with no call there to restore (the
// component overrides no PreReplication either), the engine's timer writes it while the mover moves, started by
// SetTargetSpeeds and stopped once the mover has come to rest.
// Reason is logged; null for the writes while moving (four a second), which aren't.
static void UpdateReplicatedSplineMovement(UFortMovementComp_GroundSpline* Component, const TCHAR* Reason)
{
#if WITH_SERVER_CODE
    AActor* const Owner = Component->GetOwner();
    UWorld* const World = Component->GetWorld();
    AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
    const float Distance = GetDistanceAlongSpline(Component);
    if (!Owner || !GameState || Distance < 0.0f)
    {
        return;
    }
    FGroundSplineMovement& Movement = Component->ReplicatedSplineMovement;
    Movement.DistanceAlongSpline = Distance;
    Movement.Timestamp = GameState->GetServerWorldTimeSeconds();
    if (Reason)
    {
        UE_LOG(LogFortGroundSpline, Log, TEXT("Ground spline: %s replicates %.0f along %s, timestamp %.2f (%s)"), *Owner->GetName(), Distance,
            static_cast<UObject*>(Movement.SplineComponent) ? *static_cast<UObject*>(Movement.SplineComponent)->GetName() : TEXT("no spline"), static_cast<float>(Movement.Timestamp), Reason);
    }
#endif
}

static void StartReplicatedSplineMovementUpdates(UFortMovementComp_GroundSpline* Component)
{
#if WITH_SERVER_CODE
    UWorld* const World = Component->GetWorld();
    if (!World || !UFortMovementComp_GroundSpline::HasReplicatedSplineMovement() || !static_cast<UObject*>(Component->ReplicatedSplineMovement.SplineComponent))
    {
        return;
    }
    UpdateReplicatedSplineMovement(Component, TEXT("starting"));
    FReplicatedSplineMovementTimer& Timer = ReplicatedSplineMovementTimers.FindOrAdd(Component);
    if (Timer.Handle.IsValid())
    {
        return;
    }
    Timer.LastDistance = -1.0f;
    const TWeakObjectPtr<UFortMovementComp_GroundSpline> WeakComponent(Component);
    const UFortMovementComp_GroundSpline* const Key = Component;
    World->GetTimerManager().SetTimer(Timer.Handle, FTimerDelegate::CreateLambda([WeakComponent, Key]()
    {
        FReplicatedSplineMovementTimer* const Timer = ReplicatedSplineMovementTimers.Find(Key);
        UFortMovementComp_GroundSpline* const Component = WeakComponent.Get();
        UWorld* const World = Component ? Component->GetWorld() : nullptr;
        const float Distance = Component ? GetDistanceAlongSpline(Component) : -1.0f;
        // At rest: asked to stop, and no further along than at the last write.
        if (!Timer || !Component || Distance < 0.0f || (Component->TargetSpeeds.Speed <= 0.0f && Distance == Timer->LastDistance))
        {
            if (Timer)
            {
                FTimerHandle Handle = Timer->Handle;
                ReplicatedSplineMovementTimers.Remove(Key);
                if (World)
                {
                    World->GetTimerManager().ClearTimer(Handle);
                }
            }
            if (Component && Distance >= 0.0f)
            {
                UpdateReplicatedSplineMovement(Component, TEXT("at rest"));
            }
            return;
        }
        Timer->LastDistance = Distance;
        UpdateReplicatedSplineMovement(Component, nullptr);
    }), ReplicatedSplineMovementInterval, true);
#endif
}

void UFortMovementComp_GroundSpline::SetSpline(UObject* NewTravelSpline, float NewDistanceOnSpline)
{
    UFunction* const Function = FindStaticFunction_SetSpline();
    if (!Function)
    {
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"NewTravelSpline", NewTravelSpline);
    Params.Set(L"NewDistanceOnSpline", NewDistanceOnSpline);
    Params.Call(this);
    SetReplicatedSplineMovement(this, NewTravelSpline, NewDistanceOnSpline);
}

void UFortMovementComp_GroundSpline::MulticastTeleportToDistanceOnSpline(UObject* NewTravelSpline, float Distance)
{
    UFunction* const Function = FindStaticFunction_MulticastTeleportToDistanceOnSpline();
    if (!Function)
    {
        SetSpline(NewTravelSpline, Distance);
        return;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"NewTravelSpline", NewTravelSpline);
    Params.Set(L"Distance", Distance);
    Params.Call(this);
    // The authority half inlines SetSpline, so SetSpline's server part goes with it.
    SetReplicatedSplineMovement(this, NewTravelSpline, Distance);
}

DEFINE_FUNCTION(UFortMovementComp_GroundSpline::execSetTargetSpeeds)
{
    FStructOnScope Z_Param_NewTargetSpeeds(FGroundSplineSpeedData::StaticStruct());
    P_STACK.StepCompiledIn<UStructProperty>(Z_Param_NewTargetSpeeds.GetStructMemory());
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMovementComp_GroundSpline*>(Context)->SetTargetSpeeds(*reinterpret_cast<const FGroundSplineSpeedData*>(Z_Param_NewTargetSpeeds.GetStructMemory()));
    P_NATIVE_END;
}

void UFortMovementComp_GroundSpline::HookNatives()
{
    // 12.40 (CL-12837456) strips SetTargetSpeeds: 12.41's exec (CL-12905909 0x2942BC0) steps the parameter and calls the
    // shared empty function (0x660750) where 12.30's (0x28F4BF0) called the body, so Ride the Lightning's vehicles never
    // got their speeds. Builds before 12.21's SDK may have no such class; intact builds keep their own.
    UFunction* Function = FindStaticFunction_SetTargetSpeeds();
    if (!Function || !FGroundSplineSpeedData::StaticStruct() || !Member_TargetSpeeds.IsAvailable())
    {
        return;
    }
    if (!Finder::StrippedBodyCall(Function, &Finder::IsStubFunction))
    {
        UE_LOG(LogFortGroundSpline, Log, TEXT("Finder: UFortMovementComp_GroundSpline::SetTargetSpeeds has no stripped body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortGroundSpline, Error, TEXT("Finder: FFrame::Step not found, UFortMovementComp_GroundSpline::SetTargetSpeeds isn't restored"));
        return;
    }
    Function->SetNativeFunc(&execSetTargetSpeeds);
    UE_LOG(LogFortGroundSpline, Log, TEXT("Hook UFortMovementComp_GroundSpline::SetTargetSpeeds: native"));
}
