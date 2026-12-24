#include "pch.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/GameStateBase.h"
#include "Log.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectGlobals.h"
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
    // 13.40's tick (0x2724D52) moves the unreflected current speeds after these towards them, on the server too.
    FGroundSplineSpeedData& Speeds = ReplicatedTargetSpeeds;
    FGroundSplineSpeedData::StaticStruct()->CopyScriptStruct(&Speeds, &NewTargetSpeeds);
    Speeds.Timestamp = GameState->GetServerWorldTimeSeconds();
    if (Speeds.Speed > 0.0f)
    {
        StartReplicatedSplineMovementUpdates(this);
    }
#endif
}

// SetSpline's stripped server part, which 9.41 still has: its SetSpline (0x1738580) ends in a call (0x1738665) of 0x1738510,
// which on the authority sets ReplicatedSplineMovement to the spline, the distance and the game state's server world time
// (Timestamp, which a client's OnRep_SplineMovement extrapolates from). Nothing in 12.50 writes it on the server. Without a
// game state Epic writes nothing; Core still writes the spline, with a Timestamp of -1.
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
    if (UFortMovementComp_GroundSpline::HasSplineLocationData())
    {
        return Component->GetSplineDistance();
    }
    AFortPlayerPushableCart* const Cart = Cast<AFortPlayerPushableCart>(Component->GetOwner());
    return Cart ? Cart->GetCartDistanceAlongSpline() : -1.0f;
}

// The spline the clients are told of; null until one was set, and on builds that replicate none.
static UObject* GetReplicatedSpline(const UFortMovementComp_GroundSpline* Component)
{
    if (UFortMovementComp_GroundSpline::HasSplineLocationData())
    {
        return Component->ReplicatedSplineLocationData.SplineComponent;
    }
    return UFortMovementComp_GroundSpline::HasReplicatedSplineMovement() ? static_cast<UObject*>(Component->ReplicatedSplineMovement.SplineComponent) : nullptr;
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
static TMap<FObjectKey, FReplicatedSplineMovementTimer> ReplicatedSplineMovementTimers;

// The server code the 12.50 tick (0x20C1FD0) lost: on authority it moves DistanceAlongSpline and
// broadcasts OnCrossedSplinePoint, but nothing in the build writes ReplicatedSplineMovement after placement, so every
// client snapped its cart back to the distance it was placed at (ClientOnlySnapToServerLocationAndSpeed, then
// MulticastTeleportToDistanceOnSpline to ReplicatedSplineMovement's distance) while the server's cart, which players
// collide with, went on. 9.41's tick (0x173D310) ends in the write (0x173E062 calls 0x1738510), so Epic wrote it each tick
// the mover moved. 12.50 has no call left there to restore (the component overrides no PreReplication either), so the
// engine's timer writes it while the mover moves, started by SetTargetSpeeds and stopped once the mover has come to rest.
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
    const float Timestamp = GameState->GetServerWorldTimeSeconds();
    if (UFortMovementComp_GroundSpline::HasSplineLocationData())
    {
        FGroundSplineLocationData& Location = Component->ReplicatedSplineLocationData;
        Location.DistanceAlongSpline = Distance;
        Location.Timestamp = Timestamp;
    }
    else
    {
        FGroundSplineMovement& Movement = Component->ReplicatedSplineMovement;
        Movement.DistanceAlongSpline = Distance;
        Movement.Timestamp = Timestamp;
    }
    if (Reason)
    {
        UObject* const Spline = GetReplicatedSpline(Component);
        UE_LOG(LogFortGroundSpline, Log, TEXT("Ground spline: %s replicates %.0f along %s, timestamp %.2f (%s)"), *Owner->GetName(), Distance,
            Spline ? *Spline->GetName() : TEXT("no spline"), Timestamp, Reason);
    }
#endif
}

static void StartReplicatedSplineMovementUpdates(UFortMovementComp_GroundSpline* Component)
{
#if WITH_SERVER_CODE
    UWorld* const World = Component->GetWorld();
    if (!World || !GetReplicatedSpline(Component))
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
    World->GetTimerManager().SetTimer(Timer.Handle, FTimerDelegate::CreateWeakLambda(Component, [Component]()
    {
        FReplicatedSplineMovementTimer& Timer = ReplicatedSplineMovementTimers.FindChecked(Component);
        const float Distance = GetDistanceAlongSpline(Component);
        // At rest: asked to stop, and no further along than at the last write.
        if (Distance < 0.0f || (Component->ReplicatedTargetSpeeds.Speed <= 0.0f && Distance == Timer.LastDistance))
        {
            if (Distance >= 0.0f)
            {
                UpdateReplicatedSplineMovement(Component, TEXT("at rest"));
            }
            FTimerHandle Handle = Timer.Handle;
            ReplicatedSplineMovementTimers.Remove(Component);
            // Last: before 4.20 clearing the timer that runs frees this lambda and its capture.
            if (UWorld* const World = Component->GetWorld())
            {
                World->GetTimerManager().ClearTimer(Handle);
            }
            return;
        }
        Timer.LastDistance = Distance;
        UpdateReplicatedSplineMovement(Component, nullptr);
    }), ReplicatedSplineMovementInterval, true);
#endif
}

bool UFortMovementComp_GroundSpline::HasSplineLocationData()
{
    // 13.40: ReplicatedSplineLocationData 0x180, its local copy 0x198, ReplicatedTargetSpeeds 0x1B0, its local copy 0x1C8,
    // CurrentSplinePointServerOnly 0x1E0, AbilitySystemComponent 0x200 (21.40 has the same members 0x10 further on).
    static const bool bAvailable = []
    {
        if (!FGroundSplineLocationData::HasLocationData() || !FGroundSplineSpeedData::HasSpeeds() || !Member_ReplicatedSplineLocationData.IsAvailable()
            || !Member_ReplicatedTargetSpeeds.IsAvailable() || !Member_AbilitySystemComponent.IsAvailable())
        {
            return false;
        }
        const int32_t SpeedSize = FGroundSplineSpeedData::StaticStruct()->GetStructureSize();
        return Member_ReplicatedTargetSpeeds.GetOffsetChecked() - Member_ReplicatedSplineLocationData.GetOffsetChecked() == 2 * FGroundSplineLocationData::StaticStruct()->GetStructureSize()
            && Member_AbilitySystemComponent.GetOffsetChecked() - Member_ReplicatedTargetSpeeds.GetOffsetChecked() == 2 * SpeedSize + 0x20;
    }();
    return bAvailable;
}

FGroundSplineLocationData& UFortMovementComp_GroundSpline::GetLocalSplineLocationData() const
{
    return *reinterpret_cast<FGroundSplineLocationData*>(reinterpret_cast<uintptr_t>(this) + Member_ReplicatedSplineLocationData.GetOffsetChecked()
        + FGroundSplineLocationData::StaticStruct()->GetStructureSize());
}

int32_t& UFortMovementComp_GroundSpline::GetCurrentSplinePointServerOnly() const
{
    return *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Member_ReplicatedTargetSpeeds.GetOffsetChecked() + 2 * FGroundSplineSpeedData::StaticStruct()->GetStructureSize());
}

TArray<FQuat>& UFortMovementComp_GroundSpline::GetGroundCheckPlanes() const
{
    // 13.40 +0x228, read by the tick at 0x2724B10: after AbilitySystemComponent, LastUpdatedComponentLocation,
    // GroundCheckTimerHandle and CurrentGroundCheckSlot. FPlanes, the same four floats.
    return *reinterpret_cast<TArray<FQuat>*>(reinterpret_cast<uintptr_t>(this) + Member_AbilitySystemComponent.GetOffsetChecked() + 0x28);
}

float UFortMovementComp_GroundSpline::GetSplineDistance() const
{
    UFunction* const Function = FindStaticFunction_GetSplineDistance();
    if (!Function)
    {
        return -1.0f;
    }
    Reflection::FParams Params(Function);
    Params.Call(const_cast<UFortMovementComp_GroundSpline*>(this));
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : -1.0f;
}

bool UFortMovementComp_GroundSpline::GetTransformAtDistanceOnSpline(FTransform& OutTransform, float Distance) const
{
    UFunction* const Function = FindStaticFunction_GetTransformAtDistanceOnSpline();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"Distance", Distance);
    Params.Call(const_cast<UFortMovementComp_GroundSpline*>(this));
    // The parameter buffer isn't 16-byte aligned, so the transform is copied bytewise.
    const void* const Transform = Params.GetAddress(L"OutTransform");
    const bool* const ReturnValue = Params.Get<bool>(L"ReturnValue");
    if (!Transform || !ReturnValue || !*ReturnValue)
    {
        return false;
    }
    FMemory::Memcpy(&OutTransform, Transform, sizeof(FTransform));
    return true;
}

// One of USplineComponent's getters: PointIndex goes to those that take one.
template <typename ReturnType>
static ReturnType CallSplineGetter(UObject* Spline, const wchar_t* Path, int32_t PointIndex = 0)
{
    UFunction* const Function = FindObject<UFunction>(nullptr, Path);
    if (!Function)
    {
        return ReturnType();
    }
    Reflection::FParams Params(Function);
    if (Params.Has(L"PointIndex"))
    {
        Params.Set(L"PointIndex", PointIndex);
    }
    Params.Call(Spline);
    const ReturnType* const ReturnValue = Params.Get<ReturnType>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : ReturnType();
}

void UFortMovementComp_GroundSpline::SetSpline(UObject* NewTravelSpline, float NewDistanceOnSpline)
{
#if WITH_SERVER_CODE
    if (HasSplineLocationData())
    {
        // 13.30 (0x2695300), whose members 13.40 keeps in LocalSplineLocationData: on authority only, the spline, the
        // distance held within it, the next spline point (the tick compares it for OnCrossedSplinePoint) and no ground yet.
        // What 13.30 starts last, the ground check's timer, 13.40's tick starts itself (0x2727E80).
        AActor* const Owner = GetOwner();
        if (!NewTravelSpline || !Owner || static_cast<ENetRole>(Owner->Role) != ROLE_Authority)
        {
            return;
        }
        const float Length = CallSplineGetter<float>(NewTravelSpline, L"/Script/Engine.SplineComponent:GetSplineLength");
        const float Distance = FMath::Clamp(NewDistanceOnSpline, 0.0f, FMath::Max(Length, 0.0f));
        FGroundSplineLocationData& Local = GetLocalSplineLocationData();
        Local.SplineComponent = NewTravelSpline;
        Local.DistanceAlongSpline = Distance;
        int32_t First = 0;
        int32_t Last = CallSplineGetter<int32_t>(NewTravelSpline, L"/Script/Engine.SplineComponent:GetNumberOfSplinePoints") - 1;
        while (First <= Last)
        {
            const int32_t Middle = First + (Last - First) / 2;
            if (CallSplineGetter<float>(NewTravelSpline, L"/Script/Engine.SplineComponent:GetDistanceAlongSplineAtSplinePoint", Middle) >= Distance)
            {
                Last = Middle - 1;
            }
            else
            {
                First = Middle + 1;
            }
        }
        GetCurrentSplinePointServerOnly() = First;
        for (FQuat& Plane : GetGroundCheckPlanes())
        {
            FMemory::Memzero(&Plane, sizeof(FQuat));
        }
        // Core's best guess at what 13.40 adds: a client takes a new spline from the replicated location's OnRep.
        UWorld* const World = GetWorld();
        AGameStateBase* const GameState = World ? World->GetGameState() : nullptr;
        FGroundSplineLocationData& Replicated = ReplicatedSplineLocationData;
        Replicated.SplineComponent = NewTravelSpline;
        Replicated.DistanceAlongSpline = Distance;
        Replicated.Timestamp = GameState ? GameState->GetServerWorldTimeSeconds() : -1.0f;
        UE_LOG(LogFortGroundSpline, Log, TEXT("Ground spline: %s set on %s at %.0f of %.0f, next point %d"), *Owner->GetName(), *NewTravelSpline->GetName(), Distance, Length, First);
        return;
    }
#endif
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

void UFortMovementComp_GroundSpline::TeleportToDistanceOnSpline(UObject* NewTravelSpline, float Distance)
{
#if WITH_SERVER_CODE
    if (!HasSplineLocationData())
    {
        MulticastTeleportToDistanceOnSpline(NewTravelSpline, Distance);
        return;
    }
    // As the authority half of 13.30's MulticastTeleportToDistanceOnSpline (0x2689780): SetSpline, then the updated component
    // to its place there. 13.40's clients follow once they see a request they haven't had (TeleportRequestNum).
    AActor* const Owner = GetOwner();
    if (!NewTravelSpline || !Owner || static_cast<ENetRole>(Owner->Role) != ROLE_Authority)
    {
        return;
    }
    SetSpline(NewTravelSpline, Distance);
    FGroundSplineLocationData& Replicated = ReplicatedSplineLocationData;
    const int32_t RequestNum = Replicated.TeleportRequestNum + 1;
    Replicated.TeleportRequestNum = RequestNum;
    GetLocalSplineLocationData().TeleportRequestNum = RequestNum;
    FTransform Transform;
    USceneComponent* const Updated = UpdatedComponent;
    if (Updated && GetTransformAtDistanceOnSpline(Transform, Replicated.DistanceAlongSpline))
    {
        Updated->SetWorldTransform(Transform);
    }
#endif
}

DEFINE_FUNCTION(UFortMovementComp_GroundSpline::execSetSpline)
{
    P_GET_OBJECT(UObject, Z_Param_NewTravelSpline);
    P_GET_PROPERTY(UFloatProperty, Z_Param_NewDistanceOnSpline);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMovementComp_GroundSpline*>(Context)->SetSpline(Z_Param_NewTravelSpline, Z_Param_NewDistanceOnSpline);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortMovementComp_GroundSpline::execTeleportToDistanceOnSpline)
{
    P_GET_OBJECT(UObject, Z_Param_NewTravelSpline);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Distance);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMovementComp_GroundSpline*>(Context)->TeleportToDistanceOnSpline(Z_Param_NewTravelSpline, Z_Param_Distance);
    P_NATIVE_END;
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
    // 13.40 (CL-14113327) strips SetSpline and TeleportToDistanceOnSpline too, which share one empty exec (0x2D459B0), so
    // the vehicles had no road to follow. Each gets its own native.
    if (HasSplineLocationData() && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        UFunction* const SetSplineFunction = FindStaticFunction_SetSpline();
        if (SetSplineFunction && Finder::StrippedBodyCall(SetSplineFunction, &Finder::IsStubFunction))
        {
            SetSplineFunction->SetNativeFunc(&execSetSpline);
            UE_LOG(LogFortGroundSpline, Log, TEXT("Hook UFortMovementComp_GroundSpline::SetSpline: native"));
        }
        UFunction* const TeleportFunction = FindStaticFunction_TeleportToDistanceOnSpline();
        if (TeleportFunction && Finder::StrippedBodyCall(TeleportFunction, &Finder::IsStubFunction))
        {
            TeleportFunction->SetNativeFunc(&execTeleportToDistanceOnSpline);
            UE_LOG(LogFortGroundSpline, Log, TEXT("Hook UFortMovementComp_GroundSpline::TeleportToDistanceOnSpline: native"));
        }
    }

    // 12.40 (CL-12837456) strips SetTargetSpeeds: 12.41's exec (CL-12905909 0x2942BC0) steps the parameter and calls the
    // shared empty function (0x660750) where 12.30's (0x28F4BF0) called the body, so Ride the Lightning's vehicles never
    // got their speeds. Builds before 12.21's SDK may have no such class; intact builds keep their own.
    UFunction* Function = FindStaticFunction_SetTargetSpeeds();
    if (!Function || !FGroundSplineSpeedData::StaticStruct() || !Member_ReplicatedTargetSpeeds.IsAvailable())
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
