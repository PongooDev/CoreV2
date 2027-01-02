#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

// From 15.30's GameFeatures plugin: a plugin's components for the actors of a world (its GameFeatureData's ComponentList).
class UGameFeatureAction_AddComponents : public UObject
{
    DefineUnrealClass(UGameFeatureAction_AddComponents, GameFeatures)

public:
    // AddToWorld takes the entries a server has (bServerComponent), not a client's.
    static void Hook();
};
