#pragma once

#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

// A character of the island (from 15.00).
class UFortTandemCharacterData : public UObject
{
    DefineUnrealClass(UFortTandemCharacterData, FortniteGame)

public:
    DefineUProperty(FGameplayTag, GameplayTag)
    // Its picture in a quest's notice.
    DefineUProperty(FSoftObjectPtr, ToastIcon)
    static bool HasToastIcon() { return StaticClass() && Member_ToastIcon.IsAvailable(); }
    // The places it can be met at.
    DefineUProperty(FGameplayTagContainer, POILocations)
};
