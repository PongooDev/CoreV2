#include "pch.h"
#include "Athena/FortCheckPointSplineActor.h"
#include "ReflectionParams.h"

// Both getters are BlueprintImplementableEvents: Epic's thunk (21.40 GetSplineComponent 0x147E59450) calls
// ProcessEvent(FindFunctionChecked(NAME_...)), which finds the route Blueprint's override (BP_UraniumPayloadSplineActor_C
// returns its Spline component and its CheckPointArray's locations). AFortCheckPointSplineActor's own UFunction has no
// script, so calling it ran nothing: no route, and the cart stayed at the world origin (CoreV2 #1191).
UObject* AFortCheckPointSplineActor::GetSplineComponent() const
{
    UFunction* const Event = FindStaticFunction_GetSplineComponent();
    UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr;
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
    UFunction* const Event = FindStaticFunction_GetCheckPointLocations();
    UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr;
    if (!Function)
    {
        return TArray<FVector>();
    }
    Reflection::FParams Params(Function, true);
    Params.Call(const_cast<AFortCheckPointSplineActor*>(this));
    TArray<FVector>* const ReturnValue = Params.Get<TArray<FVector>>(L"ReturnValue");
    return ReturnValue ? *ReturnValue : TArray<FVector>();
}
