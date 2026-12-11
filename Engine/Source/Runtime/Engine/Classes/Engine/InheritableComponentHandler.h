#pragma once

#include "Reflection.h"
#include "StructArray.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

class UActorComponent;

// The component of a parent Blueprint a record changes, by the parent's variable name.
struct FComponentKey
{
    DefineUnrealStruct(FComponentKey, Engine)

public:
    DefineUProperty(FName, SCSVariableName)
};

struct FComponentOverrideRecord
{
    DefineUnrealStruct(FComponentOverrideRecord, Engine)

public:
    DefineUProperty(UActorComponent*, ComponentTemplate)
    DefineUStructProperty(FComponentKey, ComponentKey)
};

// A Blueprint's changes to the components its parent Blueprints add: each record's template replaces the parent's.
class UInheritableComponentHandler : public UObject
{
    DefineUnrealClass(UInheritableComponentHandler, Engine)

public:
    DefineUStructArrayProperty(FComponentOverrideRecord, Records)
};
