#pragma once

#include "UObject/Object.h"

class AActor;

// Never made by Core: its size is the build's, so it is only filled in where the engine made one.
struct FGameplayEventData
{
    DefineUnrealStruct(FGameplayEventData, GameplayAbilities)
    DefineUProperty(AActor*, Instigator)
    DefineUProperty(AActor*, Target)
};
