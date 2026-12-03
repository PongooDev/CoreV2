#include "pch.h"
#include "Minigame/FortMinigameItemListComponent.h"
#include "ReflectionParams.h"

TArray<UFortWorldItemDefinition*> UFortMinigameItemListComponent::GetContainedItems() const
{
    Reflection::FParams Params(StaticFunction_GetContainedItems());
    return Params.Call(const_cast<UFortMinigameItemListComponent*>(this)) ? Params.Take<TArray<UFortWorldItemDefinition*>>(L"ReturnValue") : TArray<UFortWorldItemDefinition*>();
}
