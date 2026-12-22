#pragma once

#include "Items/FortItemDefinition.h"

struct FRecipe;

namespace Reflection
{
    class FParams;
}

class UFortSchematicItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortSchematicItemDefinition, FortniteGame)
    // UFortAccountItemDefinition's: the highest level this tier's schematic reaches.
    DefineUProperty(int32_t, MaxLevel)
    static bool HasMaxLevel() { return Member_MaxLevel.IsAvailable(); }
    DefineUFunction(GetResultWorldItemDefinition)
    DefineUFunction(GetRecipe)
    DefineUFunction(GetQuantityProduced)

public:
    UFortWorldItemDefinition* GetResultWorldItemDefinition() const;
    // The recipe stays in Recipe's frame, as UFortSchematicItem::GetSchematicRecipe's does.
    FRecipe* GetRecipe(Reflection::FParams& Recipe) const;
    int32_t GetQuantityProduced() const;
};
