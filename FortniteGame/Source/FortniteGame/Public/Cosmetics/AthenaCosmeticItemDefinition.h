#pragma once

#include "GameplayTagContainer.h"
#include "Items/FortItemDefinition.h"

// A Battle Royale cosmetic (from 1.8): the outfits, back bling, pickaxes, gliders, contrails, emotes...
class UAthenaCosmeticItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UAthenaCosmeticItemDefinition, FortniteGame)

public:
    // 9.30+ (CL-7095426): the tags the item gives who wears it (Cosmetics.QuestsMetaData.*).
    DefineUProperty(FGameplayTagContainer, MetaTags)
    static bool HasMetaTags() { return StaticClass() && Member_MetaTags.IsAvailable(); }
};
