#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"

// The number over a waiting passenger's head: the fare's worth.
class ANitrogenFareValueIndicator : public AActor
{
    DefineUnrealClass(ANitrogenFareValueIndicator, NitrogenRuntime)

public:
    DefineUProperty(uint8_t, IndicatorValue)

    static bool IsAvailable() { return StaticClass() && Member_IndicatorValue.IsAvailable(); }
};
