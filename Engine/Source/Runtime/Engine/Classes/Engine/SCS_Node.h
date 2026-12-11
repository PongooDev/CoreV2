#pragma once

#include "Reflection.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

class UActorComponent;

// One component a Blueprint adds: the template its actors' copies are made from, under the Blueprint's variable name.
class USCS_Node : public UObject
{
    DefineUnrealClass(USCS_Node, Engine)

public:
    DefineUProperty(UActorComponent*, ComponentTemplate)
    DefineUProperty(FName, InternalVariableName)
};
