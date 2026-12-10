#pragma once

#include "Items/FortItem.h"

class UFortItemDefinition;

// The item of a Creative quickbar slot that holds a prefab, device or prop of the menu (11.20+, the item class of
// UCreativeQuickbarComponent::QuickbarSlotPlaysetItemDefinition): PlaysetToSpawn is what the phone places from the slot.
class UFortPlaysetWorldItem : public UFortWorldItem
{
    DefineUnrealClass(UFortPlaysetWorldItem, FortniteGame)

public:
    DefineUProperty(UFortItemDefinition*, PlaysetToSpawn)
};
