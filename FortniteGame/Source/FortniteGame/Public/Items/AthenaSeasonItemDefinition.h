#pragma once

#include "Items/FortItemDefinition.h"
#include "UObject/AssetPtr.h"

class UDataTable;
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
    // 16.00 on (CL-15685441 +0x670): the quests characters give; UFortNPCConversationParticipantComponent::Quests before.
    DefineOptionalUProperty(UDataTable*, NPCConversationQuests)
    static bool HasNPCConversationQuests() { return StaticClass() && Member_NPCConversationQuests.IsAvailable(); }
    DefineOptionalUProperty(int32_t, SeasonNumber)

    // Core's name: the season the build is of, where no player's profile can be asked (GetActiveSeasonDefinition). Not the game
    // data's FallbackSeason, which is AthenaSeason0 (16.00 CL-15685441), a season without tables.
    static UAthenaSeasonItemDefinition* GetBuildSeason();
};
