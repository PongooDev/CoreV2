#pragma once

#include "Containers/Array.h"
#include "Reflection.h"
#include "UObject/Object.h"

class USCS_Node;

// The components a Blueprint adds, one USCS_Node each.
class USimpleConstructionScript : public UObject
{
    DefineUnrealClass(USimpleConstructionScript, Engine)

public:
    DefineUProperty(TArray<USCS_Node*>, AllNodes)
};
