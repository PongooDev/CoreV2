#include "pch.h"
#include "Components/ActorComponent.h"
#include "ReflectionParams.h"

void UActorComponent::SetComponentTickEnabled(bool bEnabled)
{
    Reflection::FParams Params(FindStaticFunction_SetComponentTickEnabled(), true);
    Params.Set(L"bEnabled", bEnabled);
    Params.Call(this);
}
