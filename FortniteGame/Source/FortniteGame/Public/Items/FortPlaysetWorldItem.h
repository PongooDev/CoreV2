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
    // 12.50: the slot's prefab is placed as its playset's volume (the phone's playset preview), not as copied actors. The
    // client's own item takes it from ClientAddToQuickBarComplete and sends it as ServerAddItemToMoveTool's bUseVolume.
    DefineUProperty(bool, bUseVolumeToSpawn)
    static bool HasUseVolumeToSpawn() { return Member_bUseVolumeToSpawn.IsAvailable(); }
};
