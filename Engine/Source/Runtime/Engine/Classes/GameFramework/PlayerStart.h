#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"
#include "UObject/NameTypes.h"

class APlayerStart : public AActor
{
    DefineUnrealClass(APlayerStart, Engine)

public:
    DefineUProperty(FName, PlayerStartTag)
};
