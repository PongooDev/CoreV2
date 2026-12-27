#include "pch.h"
#include "FortAthenaMutator_Score.h"
#include "Algo/AnyOf.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortTeamInfo.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogScore, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogScore)

static uint8_t (*ScoreOnInteractionEventOccurred)(AFortAthenaMutator_Score* This, AFortPlayerStateAthena* PlayerState, const FGameplayTagContainer* EventTags) = nullptr;

// What the mutator reflects no member for.
struct FScoreMatchState
{
    FWeakObjectPtr Mutator;
    FTimerHandle BonusWindowTimer;
    // The windows have begun, and one of them is under way (its announcement is over).
    bool bBonusWindowsStarted = false;
    bool bBonusWindowActive = false;
    EScoreLTMBonusWindowCategory LastCategory = EScoreLTMBonusWindowCategory::None;
};
static FScoreMatchState ScoreMatchState;

static FScoreMatchState& MatchStateOf(const AFortAthenaMutator_Score* Mutator)
{
    if (ScoreMatchState.Mutator.Get() != reinterpret_cast<const UObject*>(Mutator))
    {
        ScoreMatchState = FScoreMatchState();
        ScoreMatchState.Mutator = reinterpret_cast<const UObject*>(Mutator);
    }
    return ScoreMatchState;
}

static AFortGameStateAthena* GameStateOf(const AFortAthenaMutator_Score* Mutator)
{
    UWorld* const World = Mutator->GetWorld();
    return World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
}

static float RandomBetween(float Min, float Max)
{
    return Min + (Max - Min) * FMath::FRand();
}

bool AFortAthenaMutator_Score::IsAvailable()
{
    static const bool bAvailable = StaticClass() && Member_ScoreEventDataArray.IsAvailable() && Member_TeamDataArray.IsAvailable() && FScoreLTMScoreEventData::IsAvailable()
        && FScoreLTMTeamDataArray::IsAvailable() && FScoreLTMTeamDataEntry::IsAvailable() && AFortPlayerStateAthena::HasTotalPlayerScore();
    // The team score's offset comes with the TDM mutator's override.
    return bAvailable && (Natives::AFortTeamInfoAthena_CurrentTeamScore > 0 || (AFortAthenaMutator_TDM::HasOnPostEarnedKill() && Natives::AFortTeamInfoAthena_CurrentTeamScore > 0));
}

bool AFortAthenaMutator_Score::HasBonusWindows()
{
    static const bool bAvailable = Member_CurrentBonusWindow.IsAvailable() && Member_BonusWindowCategoryDataArray.IsAvailable() && Member_MinBonusWindowTime.IsAvailable()
        && Member_MaxBonusWindowTime.IsAvailable() && Member_MinTimeBetweenBonusWindows.IsAvailable() && Member_MaxTimeBetweenBonusWindows.IsAvailable()
        && Member_BonusWindowPreviewTime.IsAvailable() && Member_BonusWindowStartingSafeZoneIndex.IsAvailable() && Member_BonusWindowStartingDelay.IsAvailable()
        && Member_bAllowBackToBackBonusWindowRepeats.IsAvailable() && FScoreLTMBonusWindow::IsAvailable() && FScoreLTMBonusWindowCategoryData::IsAvailable()
        && FindStaticFunction_OnSafeZoneUpdated() && FindStaticFunction_StartBonusWindowPreview() && FindStaticFunction_ActivateBonusWindow() && FindStaticFunction_OnActiveBonusWindowEnded();
    return bAvailable;
}

AFortAthenaMutator_Score* AFortAthenaMutator_Score::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* const GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* const MutatorList = GameState && IsAvailable() ? GameState->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return nullptr;
    }
    for (UObject* const Mutator : *MutatorList)
    {
        if (AFortAthenaMutator_Score* const Score = Cast<AFortAthenaMutator_Score>(Mutator))
        {
            return Score;
        }
    }
    return nullptr;
}

bool AFortAthenaMutator_Score::IsMatchOver() const
{
    AFortGameStateAthena* const GameState = GameStateOf(this);
    return !GameState || GameState->GamePhase >= EAthenaGamePhase::GetEndGame();
}

float AFortAthenaMutator_Score::GetBonusMultiplier(EScoreLTMScoreEvent ScoreEvent) const
{
#if WITH_SERVER_CODE
    if (!HasBonusWindows() || !MatchStateOf(this).bBonusWindowActive)
    {
        return 1.0f;
    }
    const FScoreLTMBonusWindow& Window = CurrentBonusWindow;
    const TStructArray<FScoreLTMBonusWindowCategoryData>& Categories = BonusWindowCategoryDataArray;
    for (int32_t Index = 0; Index < Categories.Num(); ++Index)
    {
        const TArray<EScoreLTMScoreEvent>& Events = Categories[Index].ScoreEvents;
        if (Categories[Index].Category == static_cast<EScoreLTMBonusWindowCategory>(Window.Category) && Events.Contains(ScoreEvent))
        {
            return static_cast<const FScalableFloat&>(Categories[Index].ScoreMultiplier).GetValueAtLevel(0.0f);
        }
    }
#endif
    return 1.0f;
}

void AFortAthenaMutator_Score::AwardScore(AFortPlayerStateAthena* PlayerState, FScoreLTMScoreEventData& EventData, int32_t Count)
{
#if WITH_SERVER_CODE
    AFortTeamInfo* const TeamInfo = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
    AFortTeamInfoAthena* const Team = TeamInfo ? Cast<AFortTeamInfoAthena>(reinterpret_cast<UObject*>(TeamInfo)) : nullptr;
    const EScoreLTMScoreEvent ScoreEvent = EventData.ScoreEvent;
    const float Multiplier = GetBonusMultiplier(ScoreEvent);
    const int32_t Points = FMath::RoundToInt(static_cast<const FScalableFloat&>(EventData.ScoreAwarded).GetValueAtLevel(0.0f) * Multiplier) * Count;
    if (!Team || Points == 0 || Role != ROLE_Authority || IsMatchOver())
    {
        return;
    }
    // The game mode ranks the teams by it and ends the match at the playlist's goal score.
    int32_t& CurrentTeamScore = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(Team) + Natives::AFortTeamInfoAthena_CurrentTeamScore);
    CurrentTeamScore += Points;
    PlayerState->TotalPlayerScore = static_cast<int32_t>(PlayerState->TotalPlayerScore) + Points;
    PlayerState->ForceNetUpdate();

    const int32_t TeamId = static_cast<uint8_t>(PlayerState->TeamIndex);
    FScoreLTMTeamDataArray& TeamData = TeamDataArray;
    TStructArray<FScoreLTMTeamDataEntry>& Entries = TeamData.Entries;
    int32_t Index = 0;
    while (Index < Entries.Num() && Entries[Index].TeamID != TeamId)
    {
        ++Index;
    }
    FScoreLTMTeamDataEntry& Entry = Index < Entries.Num() ? Entries[Index] : Entries.AddDefaulted();
    Entry.TeamID = TeamId;
    Entry.LatestScoreEvent = ScoreEvent;
    Entry.LatestScoringPlayer = PlayerState;
    Entry.LatestScoreAwarded = Points;
    Entry.bWasLatestScoreBonus = Multiplier > 1.0f;
    Entry.TeamScore = CurrentTeamScore;
    TeamData.MarkItemDirty(Entry);
    ForceNetUpdate();
    UE_LOG(LogScore, Log, TEXT("Score Royale: %d points for %s (event %d%s), team %d has %d"), Points, *PlayerState->GetPlayerName(), static_cast<int32_t>(ScoreEvent), Multiplier > 1.0f ? TEXT(", bonus") : TEXT(""), TeamId, CurrentTeamScore);
#endif
}

bool AFortAthenaMutator_Score::AwardScoreForTags(AFortPlayerStateAthena* PlayerState, const FGameplayTagContainer& EventTags)
{
    TStructArray<FScoreLTMScoreEventData>& Events = ScoreEventDataArray;
    for (int32_t Index = 0; Index < Events.Num(); ++Index)
    {
        if (EventTags.HasAny(Events[Index].EventInclusionTags))
        {
            AwardScore(PlayerState, Events[Index], 1);
            return true;
        }
    }
    return false;
}

void AFortAthenaMutator_Score::OnPlayerEliminations(AFortPlayerStateAthena* PlayerState, int32_t NumEliminations)
{
    TStructArray<FScoreLTMScoreEventData>& Events = ScoreEventDataArray;
    for (int32_t Index = 0; NumEliminations > 0 && Index < Events.Num(); ++Index)
    {
        if (Events[Index].ScoreEvent == EScoreLTMScoreEvent::Elimination)
        {
            AwardScore(PlayerState, Events[Index], NumEliminations);
            return;
        }
    }
}

void AFortAthenaMutator_Score::OnAIPawnKilled(APawn* KilledAIPawn, AController* Killer, const FGameplayTagContainer& InTags)
{
    AFortPlayerStateAthena* const KillerState = KilledAIPawn && Killer ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Killer->PlayerState))) : nullptr;
    if (KillerState)
    {
        AwardScoreForTags(KillerState, InTags);
    }
}

void AFortAthenaMutator_Score::NotifyAIPawnKilled(APawn* KilledAIPawn, AController* Killer)
{
    if (AFortAthenaMutator_Score* const Score = KilledAIPawn ? GetCurrent(KilledAIPawn->GetWorld()) : nullptr)
    {
        FGameplayTagContainer Tags;
        UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(KilledAIPawn), Tags);
        Score->OnAIPawnKilled(KilledAIPawn, Killer, Tags);
    }
}

void AFortAthenaMutator_Score::OnSafeZoneUpdated()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = HasBonusWindows() && Role == ROLE_Authority ? GameStateOf(this) : nullptr;
    FScoreMatchState& State = MatchStateOf(this);
    if (!GameState || State.bBonusWindowsStarted || static_cast<float>(static_cast<uint8_t>(GameState->SafeZonePhase)) < BonusWindowStartingSafeZoneIndex.GetValueAtLevel(0.0f))
    {
        return;
    }
    State.bBonusWindowsStarted = true;
    GetWorld()->GetTimerManager().SetTimer(State.BonusWindowTimer, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Score::StartBonusWindowPreview),
        FMath::Max(BonusWindowStartingDelay.GetValueAtLevel(0.0f), 0.01f), false);
#endif
}

void AFortAthenaMutator_Score::StartBonusWindowPreview()
{
#if WITH_SERVER_CODE
    AFortGameStateAthena* const GameState = HasBonusWindows() && Role == ROLE_Authority ? GameStateOf(this) : nullptr;
    if (!GameState || IsMatchOver())
    {
        return;
    }
    FScoreMatchState& State = MatchStateOf(this);
    const bool bAllowRepeats = bAllowBackToBackBonusWindowRepeats.GetValueAtLevel(0.0f) > 0.0f;
    TStructArray<FScoreLTMBonusWindowCategoryData>& Categories = BonusWindowCategoryDataArray;
    TArray<EScoreLTMBonusWindowCategory> Choices;
    for (int32_t Index = 0; Index < Categories.Num(); ++Index)
    {
        const EScoreLTMBonusWindowCategory Category = Categories[Index].Category;
        if (bAllowRepeats || Category != State.LastCategory)
        {
            Choices.Add(Category);
        }
    }
    if (Choices.Num() == 0)
    {
        return;
    }
    State.LastCategory = Choices[FMath::RandHelper(Choices.Num())];
    const float PreviewTime = FMath::Max(BonusWindowPreviewTime.GetValueAtLevel(0.0f), 0.01f);
    FScoreLTMBonusWindow& Window = CurrentBonusWindow;
    Window.Category = State.LastCategory;
    Window.ServerPreviewEndTime = GameState->GetServerWorldTimeSeconds() + PreviewTime;
    Window.ServerEndTime = static_cast<float>(Window.ServerPreviewEndTime) + RandomBetween(MinBonusWindowTime.GetValueAtLevel(0.0f), MaxBonusWindowTime.GetValueAtLevel(0.0f));
    ForceNetUpdate();
    GetWorld()->GetTimerManager().SetTimer(State.BonusWindowTimer, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Score::ActivateBonusWindow), PreviewTime, false);
    UE_LOG(LogScore, Log, TEXT("Score Royale: bonus window %d announced"), static_cast<int32_t>(State.LastCategory));
#endif
}

void AFortAthenaMutator_Score::ActivateBonusWindow()
{
#if WITH_SERVER_CODE
    if (!HasBonusWindows() || Role != ROLE_Authority || IsMatchOver())
    {
        return;
    }
    FScoreMatchState& State = MatchStateOf(this);
    const FScoreLTMBonusWindow& Window = CurrentBonusWindow;
    State.bBonusWindowActive = true;
    GetWorld()->GetTimerManager().SetTimer(State.BonusWindowTimer, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Score::OnActiveBonusWindowEnded),
        FMath::Max(static_cast<float>(Window.ServerEndTime) - static_cast<float>(Window.ServerPreviewEndTime), 0.01f), false);
    UE_LOG(LogScore, Log, TEXT("Score Royale: bonus window %d begins"), static_cast<int32_t>(State.LastCategory));
#endif
}

void AFortAthenaMutator_Score::OnActiveBonusWindowEnded()
{
#if WITH_SERVER_CODE
    if (!HasBonusWindows() || Role != ROLE_Authority)
    {
        return;
    }
    FScoreMatchState& State = MatchStateOf(this);
    State.bBonusWindowActive = false;
    FScoreLTMBonusWindow& Window = CurrentBonusWindow;
    Window.Category = EScoreLTMBonusWindowCategory::None;
    ForceNetUpdate();
    if (!IsMatchOver())
    {
        GetWorld()->GetTimerManager().SetTimer(State.BonusWindowTimer, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_Score::StartBonusWindowPreview),
            FMath::Max(RandomBetween(MinTimeBetweenBonusWindows.GetValueAtLevel(0.0f), MaxTimeBetweenBonusWindows.GetValueAtLevel(0.0f)), 0.01f), false);
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Score::execOnSafeZoneUpdated)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Score*>(Context)->OnSafeZoneUpdated();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Score::execStartBonusWindowPreview)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Score*>(Context)->StartBonusWindowPreview();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Score::execActivateBonusWindow)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Score*>(Context)->ActivateBonusWindow();
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortAthenaMutator_Score::execOnActiveBonusWindowEnded)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Score*>(Context)->OnActiveBonusWindowEnded();
    P_NATIVE_END;
}

uint8_t AFortAthenaMutator_Score::OnInteractionEventOccurredHK(AFortAthenaMutator_Score* This, AFortPlayerStateAthena* PlayerState, const FGameplayTagContainer* EventTags)
{
#if WITH_SERVER_CODE
    if (This->Role == ROLE_Authority && PlayerState && EventTags && This->AwardScoreForTags(PlayerState, *EventTags))
    {
        // The game state asks no further mutator.
        return 2;
    }
#endif
    return ScoreOnInteractionEventOccurred(This, PlayerState, EventTags);
}

void AFortAthenaMutator_Score::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !IsAvailable())
    {
        return;
    }
    bHooked = true;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    if (!Default || !Finder::ResolveScoringEventLive() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        UE_LOG(LogScore, Warning, TEXT("Finder: the player state's scoring of an event or FFrame::Step not found, Score Royale has no points"));
        return;
    }
    // The scoring of an event (15.10 0x21D0520) first has the game state ask its mutators (0x211CE30) through a virtual that
    // is an empty function in this class: slot 0x13A. Its name isn't in the build; Epic's is likely that of the player state's
    // UFunction OnInteractionEventOccurred, which runs the same scoring. It walks them with the game's mutator loop; the
    // other callee with one virtual call (15.10 0x21C1DA0, slot 0xEA of another class) doesn't.
    void** const VTable = *reinterpret_cast<void***>(Default);
    const uintptr_t NextMutator = Finder::ResolveMutatorIteratorLive() ? reinterpret_cast<uintptr_t>(Natives::FFortMutatorIterator_Next) : 0;
    TArray<int32_t> Slots;
    for (const auto& [Call, Target] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(Natives::AFortPlayerStateAthena_HandleScoringEvent)))
    {
        const auto Callees = Finder::DecodedDirectCalls(Target);
        if (NextMutator && !Algo::AnyOf(Callees, [NextMutator](const auto& Callee) { return Callee.second == NextMutator; }))
        {
            continue;
        }
        const auto Displacements = Finder::DecodedVirtualCallDisplacements(Target);
        if (Displacements.size() == 1 && Displacements.front() > Natives::AFortAthenaMutator_BeginPlayIndex * 8 && Displacements.front() % 8 == 0
            && Displacements.front() < 0x1000 && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Displacements.front() / 8])))
        {
            Slots.AddUnique(Displacements.front() / 8);
        }
    }
    if (Slots.Num() != 1)
    {
        UE_LOG(LogScore, Warning, TEXT("Finder: AFortAthenaMutator_Score's scoring slot not found (%d candidates), Score Royale has no points"), Slots.Num());
        return;
    }
    ScoreOnInteractionEventOccurred = reinterpret_cast<decltype(ScoreOnInteractionEventOccurred)>(VTable[Slots[0]]);
    // The playlists' mutator is a Blueprint child, which shares the native class's vtable.
    Hooks::SwapVTable(L"AFortAthenaMutator_Score::OnInteractionEventOccurred", VTable, Slots[0], reinterpret_cast<void*>(&OnInteractionEventOccurredHK));
    const bool bBonusWindows = HasBonusWindows() && Finder::ExecRunsStub(FindStaticFunction_StartBonusWindowPreview());
    if (bBonusWindows)
    {
        // Their exec is the build's shared empty one: each gets a native of its own. BeginPlay binds OnSafeZoneUpdated.
        FindStaticFunction_OnSafeZoneUpdated()->SetNativeFunc(&execOnSafeZoneUpdated);
        FindStaticFunction_StartBonusWindowPreview()->SetNativeFunc(&execStartBonusWindowPreview);
        FindStaticFunction_ActivateBonusWindow()->SetNativeFunc(&execActivateBonusWindow);
        FindStaticFunction_OnActiveBonusWindowEnded()->SetNativeFunc(&execOnActiveBonusWindowEnded);
    }
    UE_LOG(LogScore, Log, TEXT("Finder: AFortAthenaMutator_Score's scoring is slot 0x%X, bonus windows %d"), Slots[0], bBonusWindows ? 1 : 0);
#endif
}
