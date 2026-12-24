#pragma once

#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "Reflection.h"
#include "UObject/Object.h"

class UFortWorldItemDefinition;

struct FFortAbilitySetHandle
{
    DefineUnrealStruct(FFortAbilitySetHandle, FortniteGame)
    // 14.10+: the items given for the set's AdditionalItemsToAdd.
    DefineUProperty(TArray<FGuid>, ItemGuidsForAdditionalItems)
    static bool HasItemGuidsForAdditionalItems() { return Member_ItemGuidsForAdditionalItems.IsAvailable(); }
};

class UFortAbilitySet : public UObject
{
    DefineUnrealClass(UFortAbilitySet, FortniteGame)

public:
    // TSubclassOf<UFortGameplayAbility>
    DefineUProperty(TArray<UClass*>, GameplayAbilities)
    // 14.10+: items that come and go with the set (the Marvel modes' powers name their jump's gadget).
    DefineUProperty(TArray<UFortWorldItemDefinition*>, AdditionalItemsToAdd)
    static bool HasAdditionalItemsToAdd() { return Member_AdditionalItemsToAdd.IsAvailable(); }
};
