#include "pch.h"
#include "DaybreakPOIMarkerWatchTower.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

bool ADaybreakPOIMarkerWatchTower::IsLocationWithinRegionalVolume(const FVector& TestLocation)
{
    // The Blueprint's own function: the native class's has no body.
    Reflection::FParams Params(reinterpret_cast<UObject*>(this)->FindFunction(StaticFunction_IsLocationWithinRegionalVolume()->GetFName()));
    Params.Set(L"TestLocation", TestLocation);
    Params.Call(reinterpret_cast<UObject*>(this));
    return Params.Take<bool>(L"ReturnValue");
}
