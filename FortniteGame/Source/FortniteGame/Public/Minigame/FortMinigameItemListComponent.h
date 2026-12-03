#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"

class UFortWorldItemDefinition;

// The item list of a Creative device (the Capture Area's PickupItemList, its item filter).
class UFortMinigameItemListComponent : public UActorComponent
{
    DefineUnrealClass(UFortMinigameItemListComponent, FortniteGame)
    DefineUFunction(GetContainedItems)

public:
    TArray<UFortWorldItemDefinition*> GetContainedItems() const;
};
