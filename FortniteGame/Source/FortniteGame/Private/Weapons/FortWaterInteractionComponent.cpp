#include "pch.h"
#include "Weapons/FortWaterInteractionComponent.h"
#include "ReflectionParams.h"

bool UFortWaterInteractionComponent::IsInWater() const
{
    Reflection::FParams Params(FindStaticFunction_IsInWater());
    return FindStaticFunction_IsInWater() && Params.Call(const_cast<UFortWaterInteractionComponent*>(this)) && Params.Take<bool>(L"ReturnValue");
}
