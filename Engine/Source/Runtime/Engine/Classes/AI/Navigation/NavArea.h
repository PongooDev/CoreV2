#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class UNavArea : public UObject
{
    DefineMovedUnrealClass(UNavArea, NavigationSystem, Engine)

public:
    DefineOptionalUProperty(float, DefaultCost)
    DefineOptionalUProperty(float, FixedAreaEnteringCost)
};
