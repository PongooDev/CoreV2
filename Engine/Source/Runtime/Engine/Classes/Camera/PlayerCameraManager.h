#pragma once

#include "GameFramework/Actor.h"
#include "ReflectionParams.h"

class APlayerCameraManager : public AActor
{
    DefineUnrealClass(APlayerCameraManager, Engine)

public:
    // LimitViewRoll's bounds in ProcessViewRotation (engine default -89.9 / 89.9, 9.00 ctor 0x2F15C70).
    DefineOptionalUProperty(float, ViewRollMin)
    DefineOptionalUProperty(float, ViewRollMax)
    static bool HasViewRollLimits() { return Member_ViewRollMin.IsAvailable() && Member_ViewRollMax.IsAvailable(); }

    DefineUFunction(GetCameraLocation)
    DefineUFunction(GetCameraRotation)
    static bool HasCameraView() { return FindStaticFunction_GetCameraLocation() && FindStaticFunction_GetCameraRotation(); }

    // APlayerCameraManager::GetCameraLocation. On a server, a remote player's is the cache its client's ServerUpdateCamera
    // fills. Zero where the build lacks the UFunction.
    FVector GetCameraLocation()
    {
        UFunction* const Function = FindStaticFunction_GetCameraLocation();
        Reflection::FParams Params(Function, true);
        return Function && Params.Call(this) ? Params.Take<FVector>(L"ReturnValue") : FVector();
    }

    // APlayerCameraManager::GetCameraRotation, from the same cache. Zero where the build lacks the UFunction.
    FRotator GetCameraRotation()
    {
        UFunction* const Function = FindStaticFunction_GetCameraRotation();
        Reflection::FParams Params(Function, true);
        return Function && Params.Call(this) ? Params.Take<FRotator>(L"ReturnValue") : FRotator();
    }
};
