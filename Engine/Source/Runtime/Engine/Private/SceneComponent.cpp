#include "pch.h"
#include "Components/SceneComponent.h"
#include "ReflectionParams.h"

FVector USceneComponent::GetComponentLocation() const
{
    UFunction* Function = FindStaticFunction_K2_GetComponentLocation();
    Reflection::FParams Params(Function);
    return Function && Params.Call(const_cast<USceneComponent*>(this)) ? Params.Take<FVector>(L"ReturnValue") : FVector(0.0f, 0.0f, 0.0f);
}

FRotator USceneComponent::GetComponentRotation() const
{
    UFunction* Function = FindStaticFunction_K2_GetComponentRotation();
    Reflection::FParams Params(Function);
    return Function && Params.Call(const_cast<USceneComponent*>(this)) ? Params.Take<FRotator>(L"ReturnValue") : FRotator();
}

bool USceneComponent::IsSimulatingPhysics(FName BoneName) const
{
    UFunction* Function = FindStaticFunction_IsSimulatingPhysics();
    Reflection::FParams Params(Function);
    if (!Function)
    {
        return false;
    }
    Params.Set(L"BoneName", BoneName);
    return Params.Call(const_cast<USceneComponent*>(this)) && Params.Take<bool>(L"ReturnValue");
}

bool USceneComponent::SetRelativeTransform(const FTransform& NewTransform)
{
    UFunction* const Function = FindStaticFunction_K2_SetRelativeTransform();
    Reflection::FParams Params(Function, true);
    if (!Function || !Params.Set(L"NewTransform", NewTransform))
    {
        return false;
    }
    Params.Set(L"bTeleport", true);
    return Params.Call(this);
}

bool USceneComponent::SetWorldTransform(const FTransform& NewTransform)
{
    UFunction* const Function = FindStaticFunction_K2_SetWorldTransform();
    Reflection::FParams Params(Function, true);
    return Function && Params.Set(L"NewTransform", NewTransform) && Params.Call(this);
}

void USceneComponent::SetMobility(EComponentMobility::Type NewMobility)
{
    Reflection::FParams Params(FindStaticFunction_SetMobility(), true);
    Params.Set(L"NewMobility", static_cast<uint8_t>(NewMobility));
    Params.Call(this);
}
