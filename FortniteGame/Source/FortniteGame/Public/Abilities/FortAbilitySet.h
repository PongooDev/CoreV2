#pragma once

#include "Containers/Array.h"
#include "GameplayAbilitySpec.h"
#include "Misc/Guid.h"
#include "Reflection.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

class UAbilitySystemComponent;
class UFortWorldItemDefinition;

struct FFortAbilitySetHandle
{
    DefineUnrealStruct(FFortAbilitySetHandle, FortniteGame)
    DefineUProperty(TWeakObjectPtr<UAbilitySystemComponent>, TargetAbilitySystemComponent)
    DefineUProperty(TArray<FGameplayAbilitySpecHandle>, GrantedAbilityHandles)
    static bool HasGrantedAbilityHandles() { return Member_TargetAbilitySystemComponent.IsAvailable() && Member_GrantedAbilityHandles.IsAvailable(); }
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
