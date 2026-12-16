#include "pch.h"
#include "Athena/FortPlayerPushableCart.h"
#include "Athena/FortCheckPointSplineActor.h"
#include "Math/UnrealMathUtility.h"
#include "Pawns/FortMovementComp_GroundSpline.h"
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

    // The binding BeginPlay's stripped call likely made (12.50 0x1A0BB60: `if (MovementComponent) <stub>(MovementComponent)`).
    if (UFunction* const Reached = FindStaticFunction_OnSplinePointReached())
    {
        FMulticastScriptDelegate& OnCrossed = Movement->OnCrossedSplinePoint;
        OnCrossed.AddUniqueDynamic(this, Reached->GetFName());
    }
    const float Distance = GetDistanceAlongSplineAtSplinePoint(Spline, Indices[CurrentCheckPoint]);
    Movement->SetSpline(Spline, Distance);
    if (UFunction* const SplineSet = FindStaticFunction_OnSplineSet())
    {
        ProcessEvent(SplineSet, nullptr);
    }
    ForceNetUpdate();
    UE_LOG(LogFortPushableCart, Log, TEXT("Operation: Payload: %s on %s at checkpoint %d of %d (%.0f along it)"), *GetName(), *reinterpret_cast<UObject*>(SplineActor)->GetName(),
        static_cast<int32_t>(CurrentCheckPoint), Indices.Num(), Distance);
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
