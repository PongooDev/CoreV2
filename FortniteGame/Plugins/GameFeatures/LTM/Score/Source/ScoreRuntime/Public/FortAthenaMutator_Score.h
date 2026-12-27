#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Engine/NetSerialization.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortPlayerStateAthena;
class APawn;

// 15.10's order.
enum class EScoreLTMScoreEvent : uint8_t
{
    None,
    Elimination,
    ChestOpened,
    AmmoCanOpened,
    SupplyDropOpened,
    SupplyLlamaOpened,
    ForagedItemConsumed,
    CollectedCoinBronze,
    CollectedCoinSilver,
    CollectedCoinGold,
    CaughtItemInFishingPool,
    CaughtItemInOpenWater,
    BoxOpened,
    SafeOpened,
    BossEliminated,
    GuardEliminated,
    SharkEliminated
};

// None of its values is named here but the one without a window: the categories come from the mutator's data.
enum class EScoreLTMBonusWindowCategory : uint8_t
{
    None
};

struct FScoreLTMScoreEventData
{
    DefineUnrealStruct(FScoreLTMScoreEventData, ScoreRuntime)
    DefineUProperty(EScoreLTMScoreEvent, ScoreEvent)
    DefineUProperty(FGameplayTagContainer, EventInclusionTags)
    DefineUStructProperty(FScalableFloat, ScoreAwarded)

    static bool IsAvailable() { return Member_ScoreEvent.IsAvailable() && Member_EventInclusionTags.IsAvailable() && Member_ScoreAwarded.IsAvailable(); }
};

struct FScoreLTMBonusWindowCategoryData
{
    DefineUnrealStruct(FScoreLTMBonusWindowCategoryData, ScoreRuntime)
    DefineUProperty(EScoreLTMBonusWindowCategory, Category)
    DefineUProperty(TArray<EScoreLTMScoreEvent>, ScoreEvents)
    DefineUStructProperty(FScalableFloat, ScoreMultiplier)

    static bool IsAvailable() { return Member_Category.IsAvailable() && Member_ScoreEvents.IsAvailable() && Member_ScoreMultiplier.IsAvailable(); }
};

// Server world times: the client announces the window until ServerPreviewEndTime and shows it until ServerEndTime (15.10
// OnRep_CurrentBonusWindow 0xFAC750).
struct FScoreLTMBonusWindow
{
    DefineUnrealStruct(FScoreLTMBonusWindow, ScoreRuntime)
    DefineUProperty(EScoreLTMBonusWindowCategory, Category)
    DefineUProperty(float, ServerPreviewEndTime)
    DefineUProperty(float, ServerEndTime)

    static bool IsAvailable() { return Member_Category.IsAvailable() && Member_ServerPreviewEndTime.IsAvailable() && Member_ServerEndTime.IsAvailable(); }
};

// EventToScoreMap, a TMap, doesn't replicate and nothing left in the build reads it: Core leaves it empty.
struct FScoreLTMTeamDataEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FScoreLTMTeamDataEntry, ScoreRuntime)
    DefineUProperty(int32_t, TeamID)
    DefineUProperty(EScoreLTMScoreEvent, LatestScoreEvent)
    DefineUProperty(AFortPlayerStateAthena*, LatestScoringPlayer)
    DefineUProperty(int32_t, LatestScoreAwarded)
    DefineUProperty(bool, bWasLatestScoreBonus)
    DefineUProperty(int32_t, TeamScore)

    static bool IsAvailable()
    {
        return Member_TeamID.IsAvailable() && Member_LatestScoreEvent.IsAvailable() && Member_LatestScoringPlayer.IsAvailable() && Member_LatestScoreAwarded.IsAvailable()
            && Member_bWasLatestScoreBonus.IsAvailable() && Member_TeamScore.IsAvailable();
    }
};

struct FScoreLTMTeamDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FScoreLTMTeamDataArray, ScoreRuntime)
    DefineUStructArrayProperty(FScoreLTMTeamDataEntry, Entries)

    static bool IsAvailable() { return Member_Entries.IsAvailable(); }
};

// Score Royale's mutator (15.10 ScoreRuntime). The points of an event are its own since then: the playlists' ScoreDataList,
// which AFortPlayerStateAthena counted by, is empty. What the build keeps: BeginPlay (0xFAB420), the respawns and their end,
// the coins' kind and the clients' halves. What it doesn't, restored here: the points, the teams' list and the bonus windows.
// The win is the build's: the playlists are FirstToGoalScore, by the team's CurrentTeamScore (0x20B5CA0).
class AFortAthenaMutator_Score : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Score, ScoreRuntime)
    DefineUFunction(OnSafeZoneUpdated)
    DefineUFunction(StartBonusWindowPreview)
    DefineUFunction(ActivateBonusWindow)
    DefineUFunction(OnActiveBonusWindowEnded)

public:
    DefineUStructArrayProperty(FScoreLTMScoreEventData, ScoreEventDataArray)
    DefineUStructProperty(FScoreLTMTeamDataArray, TeamDataArray)
    DefineUStructProperty(FScoreLTMBonusWindow, CurrentBonusWindow)
    DefineUStructArrayProperty(FScoreLTMBonusWindowCategoryData, BonusWindowCategoryDataArray)
    DefineUStructProperty(FScalableFloat, MinBonusWindowTime)
    DefineUStructProperty(FScalableFloat, MaxBonusWindowTime)
    DefineUStructProperty(FScalableFloat, MinTimeBetweenBonusWindows)
    DefineUStructProperty(FScalableFloat, MaxTimeBetweenBonusWindows)
    DefineUStructProperty(FScalableFloat, BonusWindowPreviewTime)
    DefineUStructProperty(FScalableFloat, BonusWindowStartingSafeZoneIndex)
    DefineUStructProperty(FScalableFloat, BonusWindowStartingDelay)
    DefineUStructProperty(FScalableFloat, bAllowBackToBackBonusWindowRepeats)

    static bool IsAvailable();
    static bool HasBonusWindows();
    // The match's, null in every other mode.
    static AFortAthenaMutator_Score* GetCurrent(UWorld* World);

    // The mode's data has a row for eliminations but no tag: the player state's SetKillScore gives them.
    void OnPlayerEliminations(AFortPlayerStateAthena* PlayerState, int32_t NumEliminations);
    // The build's UFunction of this name has an empty body and no caller left: a boss, a guard or a shark died.
    void OnAIPawnKilled(APawn* KilledAIPawn, AController* Killer, const FGameplayTagContainer& InTags);
    static void NotifyAIPawnKilled(APawn* KilledAIPawn, AController* Killer);

    void OnSafeZoneUpdated();
    void StartBonusWindowPreview();
    void ActivateBonusWindow();
    void OnActiveBonusWindowEnded();

    // Swaps the stripped virtual and gives the stripped UFunctions their own natives. Nothing on a build without the class.
    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnSafeZoneUpdated);
    DECLARE_FUNCTION(execStartBonusWindowPreview);
    DECLARE_FUNCTION(execActivateBonusWindow);
    DECLARE_FUNCTION(execOnActiveBonusWindowEnded);
    static uint8_t OnInteractionEventOccurredHK(AFortAthenaMutator_Score* This, AFortPlayerStateAthena* PlayerState, const FGameplayTagContainer* EventTags);

    // Core's names.
    bool AwardScoreForTags(AFortPlayerStateAthena* PlayerState, const FGameplayTagContainer& EventTags);
    void AwardScore(AFortPlayerStateAthena* PlayerState, FScoreLTMScoreEventData& EventData, int32_t Count);
    float GetBonusMultiplier(EScoreLTMScoreEvent ScoreEvent) const;
    bool IsMatchOver() const;
};
