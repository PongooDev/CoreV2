#pragma once

#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

// The camera of a place's introduction before its round (Operation: Infiltration).
class AFortPOICameraActor : public AActor
{
    DefineUnrealClass(AFortPOICameraActor, FortniteGame)

public:
    DefineUProperty(FGameplayTag, POITag)
};
