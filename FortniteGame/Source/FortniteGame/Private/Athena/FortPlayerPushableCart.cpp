#include "pch.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Athena/FortCheckPointSplineActor.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Components/SceneComponent.h"
#include "Finder.h"
#include "HAL/UnrealMemory.h"
#include "Natives.h"
#include "GameFramework/PlayerState.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "UObject/UObjectGlobals.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPushableCart, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPushableCart)

static UFunction* SplineComponentFunction(const wchar_t* Path)
{
    return FindObject<UFunction>(nullptr, Path);
}

// USplineComponent::FindInputKeyClosestToWorldLocation: the spline point nearest Location, as a fractional point index.
static float FindInputKeyClosestToWorldLocation(UObject* Spline, const FVector& Location)
{
    UFunction* const Function = SplineComponentFunction(L"/Script/Engine.SplineComponent:FindInputKeyClosestToWorldLocation");
    if (!Function)
    {
        return 0.0f;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"WorldLocation", Location);
    Params.Call(Spline);
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : 0.0f;
}

static float GetDistanceAlongSplineAtSplinePoint(UObject* Spline, int32_t PointIndex)
{
    UFunction* const Function = SplineComponentFunction(L"/Script/Engine.SplineComponent:GetDistanceAlongSplineAtSplinePoint");
    if (!Function)
    {
        return 0.0f;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"PointIndex", PointIndex);
    Params.Call(Spline);
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : 0.0f;
}

// USplineComponent's own getters, in world space (ESplineCoordinateSpace::World is 1).
static bool GetSplineLocationAndRotationAtDistance(UObject* Spline, float Distance, FVector& OutLocation, FRotator& OutRotation)
{
    UFunction* const LocationFunction = SplineComponentFunction(L"/Script/Engine.SplineComponent:GetLocationAtDistanceAlongSpline");
    UFunction* const RotationFunction = SplineComponentFunction(L"/Script/Engine.SplineComponent:GetRotationAtDistanceAlongSpline");
    UFunction* const LengthFunction = SplineComponentFunction(L"/Script/Engine.SplineComponent:GetSplineLength");
    if (!LocationFunction || !RotationFunction || !LengthFunction)
    {
        return false;
    }
    Reflection::FParams LengthParams(LengthFunction);
    LengthParams.Call(Spline);
    const float* const Length = LengthParams.Get<float>(L"ReturnValue");
    const float Clamped = FMath::Clamp(Distance, 0.0f, Length ? *Length : 0.0f);
    const uint8_t World = 1;
    Reflection::FParams LocationParams(LocationFunction);
    LocationParams.Set(L"Distance", Clamped);
    LocationParams.Set(L"CoordinateSpace", World);
    LocationParams.Call(Spline);
    Reflection::FParams RotationParams(RotationFunction);
    RotationParams.Set(L"Distance", Clamped);
    RotationParams.Set(L"CoordinateSpace", World);
    RotationParams.Call(Spline);
    const FVector* const Location = LocationParams.Get<FVector>(L"ReturnValue");
    const FRotator* const Rotation = RotationParams.Get<FRotator>(L"ReturnValue");
    if (!Location || !Rotation)
    {
        return false;
    }
    OutLocation = *Location;
    OutRotation = *Rotation;
    return true;
}

bool AFortPlayerPushableCart::HasRoute()
{
    return IsAvailable() && Member_MovementComponent.IsAvailable() && Member_SplineComponent.IsAvailable() && Member_SplineCheckPointIndices.IsAvailable()
        && Member_CurrentCheckPoint.IsAvailable() && Member_TeamRoles.IsAvailable() && Member_bIsPushable.IsAvailable() && FindStaticFunction_OnSplinePointReached() && UFortMovementComp_GroundSpline::FindStaticFunction_SetSpline()
        && UFortMovementComp_GroundSpline::StaticClass() && AFortCheckPointSplineActor::IsAvailable();
}

bool AFortPlayerPushableCart::SetSpline(AFortCheckPointSplineActor* SplineActor, int32_t CheckPointIndex)
{
#if WITH_SERVER_CODE
    UObject* const Spline = SplineActor ? SplineActor->GetSplineComponent() : nullptr;
    UFortMovementComp_GroundSpline* const Movement = MovementComponent;
    if (!Spline || !Movement)
    {
        UE_LOG(LogFortPushableCart, Warning, TEXT("Operation: Payload: %s has no %s to travel"), *GetName(), Spline ? TEXT("movement") : TEXT("route spline"));
        return false;
    }
    // Each checkpoint is the spline point nearest its location, and the route's start is checkpoint 0: OnSplinePointReached
    // compares the point crossed with SplineCheckPointIndices[CurrentCheckPoint + 1].
    TArray<int32_t> Indices;
    for (const FVector& Location : SplineActor->GetCheckPointLocations())
    {
        const int32_t Index = FMath::RoundToInt(FindInputKeyClosestToWorldLocation(Spline, Location));
        if (Indices.Num() == 0 || Index > Indices.Last())
        {
            Indices.Add(Index);
        }
    }
    if (Indices.Num() == 0 || Indices[0] != 0)
    {
        Indices.Insert(0, 0);
    }
    SplineComponent = TWeakObjectPtr<UObject>(Spline);
    SplineCheckPointIndices = Indices;
    CurrentCheckPoint = static_cast<uint8_t>(FMath::Clamp(CheckPointIndex, 0, Indices.Num() - 1));
    OnRep_CurrentCheckpoint();

    // Core's: nothing the build keeps binds OnSplinePointReached; Epic's binding is likely in the stripped server code.
    if (UFunction* const Reached = FindStaticFunction_OnSplinePointReached())
    {
        FMulticastScriptDelegate& OnCrossed = Movement->OnCrossedSplinePoint;
        OnCrossed.AddUniqueDynamic(this, Reached->GetFName());
    }
    const float Distance = GetDistanceAlongSplineAtSplinePoint(Spline, Indices[CurrentCheckPoint]);
    // Core's: the movement's SetSpline only sets the spline and distance (12.50 0x20C04A0) and its tick moves the cart only
    // once it has speed, so the cart stayed where it was spawned. The movement's intact multicast teleports it to the
    // checkpoint on the server and on the clients connected now; clients joining later take it from ReplicatedSplineMovement.
    Movement->MulticastTeleportToDistanceOnSpline(Spline, Distance);
    // Core's best guess at the stripped server code that let the cart's movement tick: bTickGroundSplineMovement is clear
    // by default, the cart Blueprint never sets it and 12.50 has no code that does (only its reflected SetBit 0x29B09B0),
    // so the tick returned at once and the target speeds SetTargetSpeeds gave moved nothing. The cart travels its route
    // from now on, at the speed its push area asks for.
    if (UFortMovementComp_GroundSpline::HasTickGroundSplineMovement() && !Movement->bTickGroundSplineMovement)
    {
        Movement->bTickGroundSplineMovement = true;
    }
    OnSplineSet();
    ForceNetUpdate();
    USceneComponent* const Root = GetRootComponent();
    const FVector Location = Root ? Root->GetComponentLocation() : FVector(0.f, 0.f, 0.f);
    UE_LOG(LogFortPushableCart, Log, TEXT("Operation: Payload: %s on %s at checkpoint %d of %d (%.0f along it), now at (%.0f, %.0f, %.0f)"), *GetName(),
        *reinterpret_cast<UObject*>(SplineActor)->GetName(), static_cast<int32_t>(CurrentCheckPoint), Indices.Num() - 1, Distance, Location.X, Location.Y, Location.Z);
    return true;
#else
    return false;
#endif
}

void AFortPlayerPushableCart::OnRep_CurrentCheckpoint()
{
    if (UFunction* const Function = FindStaticFunction_OnRep_CurrentCheckpoint())
    {
        ProcessEvent(Function, nullptr);
    }
}

void AFortPlayerPushableCart::OnSplineSet()
{
    // As Epic's thunk: ProcessEvent(FindFunctionChecked(NAME_...)), so a Blueprint override runs; the class's own
    // UFunction has no script.
    UFunction* const Event = FindStaticFunction_OnSplineSet();
    if (UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr)
    {
        ProcessEvent(Function, nullptr);
    }
}

bool AFortPlayerPushableCart::HasPushArea()
{
    static const bool bAvailable = []
    {
        // ActivePushers and ActiveDefenders fill the 0x20 before TotalActivePushers (12.50 0x830-0x850); SpeedData the
        // padding between YawSpeed and bIsNearCheckpoint.
        UScriptStruct* const SpeedStruct = FGroundSplineSpeedData::StaticStruct();
        UScriptStruct* const ScalableFloat = FScalableFloat::StaticStruct();
        return HasRoute() && Member_TotalActivePushers.IsAvailable() && Member_TotalActiveDefenders.IsAvailable() && Member_Acceleration.IsAvailable()
            && Member_Deceleration.IsAvailable() && Member_YawSpeed.IsAvailable() && Member_bIsNearCheckpoint.IsAvailable()
            && Member_OnCartPlayerPushableChanged.IsAvailable() && Member_OnPlayerEnteredPushArea.IsAvailable() && Member_OnPlayerExitedPushArea.IsAvailable()
            && SpeedStruct && ScalableFloat && FGroundSplineSpeedData::HasSpeeds()
            && Member_TotalActivePushers.GetOffsetChecked() - Member_TeamRoles.GetOffsetChecked() >= 0x22
            && Member_bIsNearCheckpoint.GetOffsetChecked() - (Member_YawSpeed.GetOffsetChecked() + ScalableFloat->GetStructureSize()) >= SpeedStruct->GetStructureSize()
            && FindStaticFunction_AddPlayerToPushArea() && FindStaticFunction_RemovePlayerFromPushArea() && FindStaticFunction_SetNearCheckpoint()
            && FindStaticFunction_OnRep_TotalActivePushers() && FindStaticFunction_OnRep_TotalActiveDefenders() && FindStaticFunction_OnRep_bIsNearCheckpoint()
            && FindStaticFunction_GetDesiredSpeed() && UFortMovementComp_GroundSpline::FindStaticFunction_SetTargetSpeeds();
    }();
    return bAvailable;
}

TArray<TWeakObjectPtr<AFortPlayerPawn>>& AFortPlayerPushableCart::GetActivePushers() const
{
    return *reinterpret_cast<TArray<TWeakObjectPtr<AFortPlayerPawn>>*>(reinterpret_cast<uintptr_t>(this) + Member_TotalActivePushers.GetOffsetChecked() - 0x20);
}

TArray<TWeakObjectPtr<AFortPlayerPawn>>& AFortPlayerPushableCart::GetActiveDefenders() const
{
    return *reinterpret_cast<TArray<TWeakObjectPtr<AFortPlayerPawn>>*>(reinterpret_cast<uintptr_t>(this) + Member_TotalActivePushers.GetOffsetChecked() - 0x10);
}

FGroundSplineSpeedData& AFortPlayerPushableCart::GetSpeedData() const
{
    return *reinterpret_cast<FGroundSplineSpeedData*>(reinterpret_cast<uintptr_t>(this) + Member_YawSpeed.GetOffsetChecked() + FScalableFloat::StaticStruct()->GetStructureSize());
}

// The pawn's team as the cart's roles count it; none (0xFF) without an Athena player state.
static uint8_t TeamOfPawn(AFortPlayerPawn* Pawn)
{
    APlayerState* const State = Pawn ? static_cast<APlayerState*>(Pawn->PlayerState) : nullptr;
    AFortPlayerStateAthena* const AthenaState = State ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(State)) : nullptr;
    return AthenaState ? static_cast<uint8_t>(AthenaState->TeamIndex) : 0xFF;
}

static void BroadcastPushArea(FMulticastScriptDelegate& Delegate, AFortPlayerPawn* Pawn, bool bPlayerIsAPusher)
{
    struct
    {
        AFortPlayerPawn* PlayerState;
        bool bPlayerIsAPusher;
    } Parameters{ Pawn, bPlayerIsAPusher };
    Delegate.ProcessMulticastDelegate(&Parameters);
}

void AFortPlayerPushableCart::AddPlayerToPushArea(AFortPlayerPawn* PlayerToAdd)
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's body is stripped. The pawn counts for its team's role (a third team's doesn't), once.
    if (!PlayerToAdd || PlayerToAdd->IsDead())
    {
        return;
    }
    const uint8_t Team = TeamOfPawn(PlayerToAdd);
    const FTeamRoles& Roles = TeamRoles;
    const bool bPusher = Team == Roles.PusherTeam;
    if (!bPusher && Team != Roles.DefenderTeam)
    {
        return;
    }
    TArray<TWeakObjectPtr<AFortPlayerPawn>>& Area = bPusher ? GetActivePushers() : GetActiveDefenders();
    const TWeakObjectPtr<AFortPlayerPawn> Entry(PlayerToAdd);
    if (Area.Contains(Entry))
    {
        return;
    }
    Area.Add(Entry);
    FMulticastScriptDelegate& Entered = OnPlayerEnteredPushArea;
    BroadcastPushArea(Entered, PlayerToAdd, bPusher);
    UpdatePushers();
#endif
}

void AFortPlayerPushableCart::RemovePlayerFromPushArea(AFortPlayerPawn* PlayerToRemove)
{
#if WITH_SERVER_CODE
    // The pawn may have changed role since it came in (the roles swap between rounds), so both lists are looked at.
    if (!PlayerToRemove)
    {
        return;
    }
    const TWeakObjectPtr<AFortPlayerPawn> Entry(PlayerToRemove);
    const bool bPusher = GetActivePushers().RemoveSingle(Entry) > 0;
    const bool bDefender = GetActiveDefenders().RemoveSingle(Entry) > 0;
    if (!bPusher && !bDefender)
    {
        return;
    }
    FMulticastScriptDelegate& Exited = OnPlayerExitedPushArea;
    BroadcastPushArea(Exited, PlayerToRemove, bPusher);
    UpdatePushers();
#endif
}

void AFortPlayerPushableCart::UpdatePushers()
{
    // Only living pawns count: a pawn that dies in the area leaves it when its collision goes (the shape's end overlap).
    const auto CountLiving = [](TArray<TWeakObjectPtr<AFortPlayerPawn>>& Area)
    {
        int32_t Living = 0;
        for (int32_t Index = Area.Num() - 1; Index >= 0; --Index)
        {
            AFortPlayerPawn* const Pawn = Area[Index].Get();
            if (!Pawn)
            {
                Area.RemoveAt(Index);
            }
            else if (!Pawn->IsDead())
            {
                ++Living;
            }
        }
        return static_cast<uint8_t>(FMath::Min(Living, 255));
    };
    const uint8_t Pushers = CountLiving(GetActivePushers());
    const uint8_t Defenders = CountLiving(GetActiveDefenders());
    const bool bPushersChanged = Pushers != TotalActivePushers;
    const bool bDefendersChanged = Defenders != TotalActiveDefenders;
    TotalActivePushers = Pushers;
    TotalActiveDefenders = Defenders;
    if (bPushersChanged || bDefendersChanged)
    {
        UE_LOG(LogFortPushableCart, Log, TEXT("Operation: Payload: %s has %d pushers and %d defenders (pushable: %s)"), *GetName(), static_cast<int32_t>(Pushers),
            static_cast<int32_t>(Defenders), static_cast<bool>(bIsPushable) ? TEXT("yes") : TEXT("no"));
    }
    // The server runs the OnReps itself; each broadcasts OnPushersOrDefendersChanged (12.50 0x1A26490).
    if (bPushersChanged)
    {
        ProcessEvent(FindStaticFunction_OnRep_TotalActivePushers(), nullptr);
    }
    if (bDefendersChanged)
    {
        ProcessEvent(FindStaticFunction_OnRep_TotalActiveDefenders(), nullptr);
    }
    UpdateSpeedData();
    ForceNetUpdate();
}

float AFortPlayerPushableCart::GetDesiredSpeed() const
{
    Reflection::FParams Params(FindStaticFunction_GetDesiredSpeed());
    Params.Call(const_cast<AFortPlayerPushableCart*>(this));
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : 0.0f;
}

float AFortPlayerPushableCart::GetDistanceToNextCheckPoint() const
{
    UFunction* const Function = FindStaticFunction_GetDistanceToNextCheckPoint();
    if (!Function)
    {
        return -1.0f;
    }
    Reflection::FParams Params(Function);
    Params.Call(const_cast<AFortPlayerPushableCart*>(this));
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : -1.0f;
}

float AFortPlayerPushableCart::GetCartDistanceAlongSpline() const
{
    UFunction* const Function = FindStaticFunction_GetCartDistanceAlongSpline();
    if (!Function)
    {
        return -1.0f;
    }
    Reflection::FParams Params(Function);
    Params.Call(const_cast<AFortPlayerPushableCart*>(this));
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : -1.0f;
}

float AFortPlayerPushableCart::GetSplineDistanceAtCheckPoint(int32_t CheckPointIndex) const
{
    UFunction* const Function = FindStaticFunction_GetSplineDistanceAtCheckPoint();
    if (!Function)
    {
        return -1.0f;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"CheckPointIndex", CheckPointIndex);
    Params.Call(const_cast<AFortPlayerPushableCart*>(this));
    const float* const ReturnValue = Params.Get<float>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : -1.0f;
}

float AFortPlayerPushableCart::GetRouteLength() const
{
    UObject* const Spline = SplineComponent.Get();
    UFunction* const Function = Spline ? SplineComponentFunction(L"/Script/Engine.SplineComponent:GetSplineLength") : nullptr;
    if (!Function)
    {
        return -1.0f;
    }
    Reflection::FParams Params(Function);
    Params.Call(Spline);
    const float* const Length = Params.Get<float>(L"ReturnValue");
    return Length ? *Length : -1.0f;
}

bool AFortPlayerPushableCart::GetRouteLocationAtDistance(float DistanceAlongSpline, FVector& OutLocation, FRotator& OutRotation) const
{
    UObject* const Spline = SplineComponent.Get();
    return Spline && GetSplineLocationAndRotationAtDistance(Spline, DistanceAlongSpline, OutLocation, OutRotation);
}

bool AFortPlayerPushableCart::GetTransformAtCheckPoint(FTransform& OutTransform, int32_t CheckPointIndex) const
{
    UFunction* const Function = FindStaticFunction_GetTransformAtCheckPoint();
    if (!Function || !SplineComponent.Get() || CheckPointIndex < 0 || CheckPointIndex >= SplineCheckPointIndices.Num())
    {
        return false;
    }
    Reflection::FParams Params(Function);
    Params.Set(L"CheckPointIndex", CheckPointIndex);
    Params.Call(const_cast<AFortPlayerPushableCart*>(this));
    // The parameter buffer isn't 16-byte aligned, so the transform is copied bytewise.
    const void* const Transform = Params.GetAddress(L"OutTransform");
    if (!Transform)
    {
        return false;
    }
    FMemory::Memcpy(&OutTransform, Transform, sizeof(FTransform));
    return true;
}

void AFortPlayerPushableCart::UpdateSpeedData()
{
    // Core's best guess at Epic's speed update: the intact GetDesiredSpeed as SpeedData's speed, reached at Acceleration
    // when speeding up and Deceleration when slowing, as BeginPlay (0x1A0BB60) set it up, then the movement's
    // SetTargetSpeeds as BeginPlay calls it.
    UFortMovementComp_GroundSpline* const Movement = MovementComponent;
    if (!Movement)
    {
        return;
    }
    FGroundSplineSpeedData& Speeds = GetSpeedData();
    const float NewSpeed = GetDesiredSpeed();
    const float OldSpeed = Speeds.Speed;
    const FScalableFloat& Rate = NewSpeed >= OldSpeed ? Acceleration : Deceleration;
    Speeds.Speed = NewSpeed;
    Speeds.Acceleration = Rate.GetValueAtLevel(0.0f);
    Movement->SetTargetSpeeds(Speeds);
    if (NewSpeed != OldSpeed)
    {
        UE_LOG(LogFortPushableCart, Log, TEXT("Operation: Payload: %s's target speed %.0f -> %.0f (acceleration %.0f), %s at %.0f along the route of %.0f"), *GetName(),
            OldSpeed, NewSpeed, Speeds.Acceleration, OldSpeed <= 0.0f ? TEXT("starting") : NewSpeed <= 0.0f ? TEXT("stopping") : TEXT("moving"),
            GetCartDistanceAlongSpline(), GetRouteLength());
    }
}

void AFortPlayerPushableCart::SetIsPlayerPushable(bool bNewPlayerPushable)
{
#if WITH_SERVER_CODE
    if (bIsPushable == bNewPlayerPushable)
    {
        return;
    }
    bIsPushable = bNewPlayerPushable;
    if (HasPushArea())
    {
        struct
        {
            bool bNewPlayerPushable;
        } Parameters{ bNewPlayerPushable };
        FMulticastScriptDelegate& PushableChanged = OnCartPlayerPushableChanged;
        PushableChanged.ProcessMulticastDelegate(&Parameters);
        UpdateSpeedData();
    }
    ForceNetUpdate();
#endif
}

void AFortPlayerPushableCart::SetNearCheckpoint(bool bNear)
{
#if WITH_SERVER_CODE
    // 21.40's name; 12.50's body is stripped. OnRep_bIsNearCheckpoint (intact) broadcasts OnCartApproachingCheckPoint.
    if (bIsNearCheckpoint == bNear)
    {
        return;
    }
    bIsNearCheckpoint = bNear;
    ProcessEvent(FindStaticFunction_OnRep_bIsNearCheckpoint(), nullptr);
    ForceNetUpdate();
#endif
}

DEFINE_FUNCTION(AFortPlayerPushableCart::execAddPlayerToPushArea)
{
    P_GET_OBJECT(AFortPlayerPawn, PlayerToAdd);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPushableCart*>(Context)->AddPlayerToPushArea(PlayerToAdd);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerPushableCart::execRemovePlayerFromPushArea)
{
    P_GET_OBJECT(AFortPlayerPawn, PlayerToRemove);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPushableCart*>(Context)->RemovePlayerFromPushArea(PlayerToRemove);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPlayerPushableCart::execSetNearCheckpoint)
{
    P_GET_UBOOL(bNear);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPlayerPushableCart*>(Context)->SetNearCheckpoint(bNear);
    P_NATIVE_END;
}

void AFortPlayerPushableCart::HookNatives()
{
#if WITH_SERVER_CODE
    // 12.50 only (Operation: Payload). Own natives for these UFunctions only: AddPlayerToPushArea's and
    // RemovePlayerFromPushArea's exec (0x69D880) and SetNearCheckpoint's (0x11874A0) are shared by many.
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    if (!HasPushArea())
    {
        UE_LOG(LogFortPushableCart, Warning, TEXT("Finder: AFortPlayerPushableCart's push area members not found, the cart can't be pushed"));
        return;
    }
    UFunction* const Add = FindStaticFunction_AddPlayerToPushArea();
    UFunction* const Remove = FindStaticFunction_RemovePlayerFromPushArea();
    UFunction* const Near = FindStaticFunction_SetNearCheckpoint();
    if (!Finder::StrippedBodyCall(Add, &Finder::IsStubFunction) || !Finder::StrippedBodyCall(Remove, &Finder::IsStubFunction))
    {
        UE_LOG(LogFortPushableCart, Log, TEXT("Finder: AFortPlayerPushableCart's AddPlayerToPushArea or RemovePlayerFromPushArea has a body in this build, left alone"));
        return;
    }
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        UE_LOG(LogFortPushableCart, Error, TEXT("Finder: FFrame::Step not found, AFortPlayerPushableCart's push area isn't restored"));
        return;
    }
    Add->SetNativeFunc(&execAddPlayerToPushArea);
    Remove->SetNativeFunc(&execRemovePlayerFromPushArea);
    const bool bNearStripped = Finder::StrippedBodyCall(Near, &Finder::IsStubFunction) != nullptr;
    if (bNearStripped)
    {
        Near->SetNativeFunc(&execSetNearCheckpoint);
    }
    UE_LOG(LogFortPushableCart, Log, TEXT("Finder: AFortPlayerPushableCart's push area is stripped, restored (SetNearCheckpoint %s)"), bNearStripped ? TEXT("restored") : TEXT("has a body, left alone"));
#endif
}
