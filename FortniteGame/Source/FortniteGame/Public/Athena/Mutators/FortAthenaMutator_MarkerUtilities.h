#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

// 15.50+: a team's place, from 1; the client's GetPlacementForTeam (15.50 0x24E1820) picks a player's icon by it.
struct FMarkerUtilitiesTeamPlacement
{
    int32_t TeamId = 0;
    int32_t Placement = 0;
};

// Marks players on the map, the compass and over their heads. Score Royale's (/Score/Mutator_Score_MarkerUtilities) shows
// every map where the best teams' players are, with an icon for each place.
class AFortAthenaMutator_MarkerUtilities : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_MarkerUtilities, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, NumTopScoringTeamsToShowOnMap)
    DefineUStructProperty(FScalableFloat, TopScoringPlayerSpecialActorRepInterval)
    DefineUProperty(FGameplayTag, TopScoringPlayerSpecialActorTag)
    DefineUProperty(TArray<FMarkerUtilitiesTeamPlacement>, ReplicatedTeamPlacements)
    DefineUFunction(UpdateRankedTeams)

    static void HookNatives();

    // Bound by the intact BeginPlay (15.10 0x228D7B0) as the shared empty function to the delegate the game mode broadcasts
    // for each team whose score or place changed, once its members' player states have both (0x20B5CA0). 15.50 binds it only
    // with bUseAthenaTeamScoreForRanking.
    void OnTeamScoreUpdated(uint8_t TeamId, int32_t NewScore);
    // 15.50+ has it as a UFunction, for a mode that ranks its teams itself.
    void UpdateRankedTeams();

private:
    DECLARE_FUNCTION(execUpdateRankedTeams);
};
