#pragma once

#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Object.h"

// A character of the island (from 15.00).
class UFortTandemCharacterData : public UObject
{
    DefineUnrealClass(UFortTandemCharacterData, FortniteGame)

public:
    DefineUProperty(FGameplayTag, GameplayTag)
    // The places it can be met at.
    DefineUProperty(FGameplayTagContainer, POILocations)
};
