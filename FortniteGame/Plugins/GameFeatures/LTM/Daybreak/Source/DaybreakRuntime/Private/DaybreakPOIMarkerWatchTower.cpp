#include "pch.h"
#include "DaybreakPOIMarkerWatchTower.h"
#include "ReflectionParams.h"

bool ADaybreakPOIMarkerWatchTower::IsLocationWithinRegionalVolume(const FVector& TestLocation)
{
    Reflection::FParams Params(StaticFunction_IsLocationWithinRegionalVolume());
    Params.Set(L"TestLocation", TestLocation);
    Params.Call(reinterpret_cast<UObject*>(this));
    return Params.Take<bool>(L"ReturnValue");
}
