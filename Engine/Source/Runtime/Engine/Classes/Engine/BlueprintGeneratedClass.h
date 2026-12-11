#pragma once

#include "Reflection.h"
#include "UObject/Class.h"

class UInheritableComponentHandler;
class USimpleConstructionScript;

// A Blueprint's class. Its components come from SimpleConstructionScript (the ones the Blueprint adds) and
// InheritableComponentHandler (its changes to the ones a parent Blueprint adds).
class UBlueprintGeneratedClass : public UClass
{
    DefineUnrealClass(UBlueprintGeneratedClass, Engine)

public:
    DefineUProperty(USimpleConstructionScript*, SimpleConstructionScript)
    DefineUProperty(UInheritableComponentHandler*, InheritableComponentHandler)
};
