#pragma once

#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

class AFortPlayerStart : public AActor
{
    DefineUnrealClass(AFortPlayerStart, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, StartPointTags)
};
