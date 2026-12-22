#include "pch.h"
#include "Items/FortSchematicItemDefinition.h"
#include "ReflectionParams.h"

UFortWorldItemDefinition* UFortSchematicItemDefinition::GetResultWorldItemDefinition() const
{
    Reflection::FParams Params(StaticFunction_GetResultWorldItemDefinition());
    return Params.Call(const_cast<UFortSchematicItemDefinition*>(this)) ? Params.Take<UFortWorldItemDefinition*>(L"ReturnValue") : nullptr;
}

FRecipe* UFortSchematicItemDefinition::GetRecipe(Reflection::FParams& Recipe) const
{
    return Recipe.Call(const_cast<UFortSchematicItemDefinition*>(this)) ? static_cast<FRecipe*>(Recipe.GetAddress(L"ReturnValue")) : nullptr;
}

int32_t UFortSchematicItemDefinition::GetQuantityProduced() const
{
    Reflection::FParams Params(StaticFunction_GetQuantityProduced());
    return Params.Call(const_cast<UFortSchematicItemDefinition*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}
