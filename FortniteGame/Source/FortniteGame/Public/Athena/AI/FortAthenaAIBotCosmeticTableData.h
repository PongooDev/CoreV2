#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/PrimaryAssetId.h"

// One row of a Phoebe cosmetic table (FFortBotCosmeticItemDataTableRow's PrimaryAssetId and Weight), as the cosmetic
// picks read it from the build's table or Core's copy.
struct FBotCosmeticItemRow
{
    FPrimaryAssetId PrimaryAssetId;
    float Weight = 0.0f;
};

// Core's copy of the Phoebe cosmetic tables the 13.00 cosmetic libraries point at (Basic and Default, the two
// cosmeticlibrary.weight.default draws, and Pheobe_Cosmetic_Emotes). The picks (PickWeightedCosmetic(s)) read the
// build's table first and this copy only when that table doesn't load.
namespace FortAthenaAIBotCosmeticTableData
{
    // The baked rows of the table at TablePath (its soft object path, case ignored; a dated Basic library, as 14.00's
    // Basic14_00, gets Basic's); null when Core has no copy of it.
    const TArray<FBotCosmeticItemRow>* FindBakedTable(const FString& TablePath);
}
