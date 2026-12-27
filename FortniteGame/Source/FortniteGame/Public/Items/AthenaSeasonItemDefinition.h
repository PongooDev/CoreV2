#pragma once

#include "Items/FortItemDefinition.h"
#include "UObject/AssetPtr.h"

class UFortCollectionsDataTable;

// A Battle Royale season (AthenaSeason<N>). 11.00 (Chapter 2) adds Supercharged XP: RestedXpMultiplier is what the XP the
// match earns is worth while the player has rested XP left (AthenaSeason11: 3.75).
class UAthenaSeasonItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UAthenaSeasonItemDefinition, FortniteGame)

public:
    DefineOptionalUProperty(float, RestedXpMultiplier)
    static bool HasRestedXpMultiplier() { return Member_RestedXpMultiplier.IsAvailable(); }
    // 15.00 on; the game data's before (UFortGameData).
    DefineUProperty(TAssetPtr<UFortCollectionsDataTable>, CollectionsDataTable)
    static bool HasCollectionsDataTable() { return StaticClass() && Member_CollectionsDataTable.IsAvailable(); }
};
