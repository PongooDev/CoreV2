#include "pch.h"
#include "Athena/FortCheckPointSplineActor.h"
#include "ReflectionParams.h"

UObject* AFortCheckPointSplineActor::GetSplineComponent() const
{
    UFunction* const Function = FindStaticFunction_GetSplineComponent();
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    Params.Call(const_cast<AFortCheckPointSplineActor*>(this));
    UObject** const ReturnValue = Params.Get<UObject*>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : nullptr;
}

TArray<FVector> AFortCheckPointSplineActor::GetCheckPointLocations() const
{
    UFunction* const Function = FindStaticFunction_GetCheckPointLocations();
    if (!Function)
    {
        return TArray<FVector>();
    }
    Reflection::FParams Params(Function, true);
    Params.Call(const_cast<AFortCheckPointSplineActor*>(this));
    TArray<FVector>* const ReturnValue = Params.Get<TArray<FVector>>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : TArray<FVector>();
}
