#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

// Marks players on the map, the compass and over their heads. Score Royale's (/Score/Mutator_Score_MarkerUtilities) shows
// every map where the best teams' players are, with an icon for each place.
class AFortAthenaMutator_MarkerUtilities : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_MarkerUtilities, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, NumTopScoringTeamsToShowOnMap)
    DefineUStructProperty(FScalableFloat, TopScoringPlayerSpecialActorRepInterval)
    DefineUProperty(FGameplayTag, TopScoringPlayerSpecialActorTag)

    static void HookNatives();

    // Bound by the intact BeginPlay (15.10 0x228D7B0) as the shared empty function to the delegate the game mode broadcasts
    // for each team whose score or place changed, once its members' player states have both (0x20B5CA0).
    void UpdateTopScoringTeams();
};
