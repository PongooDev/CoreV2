#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "TimerManager.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortCheckPointSplineActor;
class AFortPlayerPushableCart;
class URegisterWithMutatorComponent;

// The phases of an Operation: Payload round, in 12.50's order (OnRep_CurrentRoundPhase 0x1B00320 shows each on the client).
enum class EUraniumRoundPhase : uint8_t
{
    None,
    EndOfRoundStart,
    ShowRoundEnd,
    HideRoundEnd,
    FadeOut,
    SetupForNextRound,
    ShowRoundIntro,
    ShowPOICamera,
    PerkSelect,
    RoundActive,
    FadeIn,
    EndOfRoundFinish,
    FadeBeforeReleasePlayerIntoGameplay,
    ReleasePlayersIntoGameplay,
    EndGame,
    MAX
};

enum class EUraniumRoundEndCondition : uint8_t
{
    RanOutOfTime_Or_CheckpointReached,
    RanOutOfTime_Or_LastCheckpointReached
};

enum class EUraniumCartMovementRuleOnNewRound : uint8_t
{
    NoChange,
    MoveToNextCheckpoint,
    MoveToStartOfNewSpline,
    MoveToRandomCheckPointOfNewSpline,
    MoveToNextCheckPointOfNewSpline
};

// A route the mutator knows: its POI's tag, the route's spline actor and the camera that shows it.
struct FUraniumPOIData
{
    FGameplayTag POITag;
    TWeakObjectPtr<AFortCheckPointSplineActor> SplineActor;
    TWeakObjectPtr<UObject> CameraActor;
};
static_assert(sizeof(FUraniumPOIData) == 0x18);

// One round's result, then its Blueprint-set name, sound and points (12.50: 0x30 bytes).
struct FUraniumSingleRoundInfo
{
    uint8_t RoundTeamWinner;
    uint8_t Pad_1[0x2F];
};
static_assert(sizeof(FUraniumSingleRoundInfo) == 0x30);

struct FUraniumRoundData
{
    int8_t CurrentRoundNumber;
    int8_t CurrentRoundCheckPoint;
    uint8_t Pad_2[0x6];
    TArray<FUraniumSingleRoundInfo> SingleRoundInfos;
};
static_assert(sizeof(FUraniumRoundData) == 0x18);

// 12.50's Operation: Payload mutator (Mutator_Uranium_P_C, Playlist_Uranium_P's Uranium_P_Modifier). An
// AFortAthenaMutator_GameModeBase in the game; Core declares neither, so this derives from its AFortAthenaMutator.
//
// What the build keeps: RegisterComponentWithMutator (0x1B03830, its IRegisterWithMutatorComponentManager at +0x328), which
// fills RegisteredPOIs from the route splines' and cameras' components; OnRep_PushCart (0x1B00BE0), which binds the mutator to
// the cart's OnCheckPointReached and PlayerPushableCartOnTeamsRolesChanged; their handlers; StartEndOfRoundStasis (0x1B07BA0);
// GetWinningTeamForRound (0x1AFB5F0); MulticastSetWinningTeams (slot 0x19C, 0x1AFC390); the client's halves.
// What it doesn't: BeginPlay's authority half (slot 0x65, 0x1AEBC20), OnPlaylistDataLoaded (exec 0x27E2970 calls the shared
// empty function), the round machine (HandleRoundPhase: exec 0x279C9C0, shared, calls the empty 0x6879A0),
// OnAllAdditionalPlaylistLevelsVisible (exec the shared stub 0x752DE0), OnPushCartReachedCheckPoint's server half (0x1B000B0
// only shows the client's UI) and OnGamePhaseChanged's (slot 0x196, 0x1AFE8F0: a log line, then the base's).
// TickUraniumEvents and OnPushCartPushersOrDefendersChanged share the stub exec 0x752DE0.
// Not restored yet: each round's teleport (TeleportMutator, AFortAthenaMutator_SynchronizedTeleport, itself stripped), the
// moving respawns (RespawnLocationOffset_*, StartMovingRespawnCheckPointPct_*), overtime, TickUraniumEvents' game messages.
class AFortAthenaMutator_Uranium : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Uranium, FortniteGame)
    DefineUFunction(OnPlaylistDataLoaded)
    DefineUFunction(OnRep_PushCart)
    DefineUFunction(HandleRoundPhase)
    DefineUFunction(OnAllAdditionalPlaylistLevelsVisible)
    DefineUFunction(OnPushCartReachedCheckPoint)
    DefineUFunction(StartEndOfRoundStasis)
    DefineUFunction(MulticastSetWinningTeams)
    DefineUFunction(TickUraniumEvents)

public:
    DefineUProperty(UClass*, PushCartClass)
    DefineUProperty(TWeakObjectPtr<AFortPlayerPushableCart>, PushCart)
    DefineUProperty(UClass*, StormShieldClass)
    DefineUStructProperty(FScalableFloat, bPerkSelectBeforePOICamera)
    DefineUProperty(FUraniumPOIData, CurrentPOI)
    DefineUProperty(int32_t, NumberOfRounds)
    DefineUProperty(EUraniumRoundEndCondition, RoundEndCondition)
    DefineUProperty(EUraniumCartMovementRuleOnNewRound, CartMovementRuleOnNewRound)
    DefineUStructProperty(FScalableFloat, bOnRoundEndSwitchTeamRoles)
    // float[EUraniumRoundPhase::MAX]: how long each phase lasts before the next.
    DefineUProperty(float, RoundPhaseDurations)
    DefineUProperty(FUraniumRoundData, RoundData)
    DefineUProperty(float, EndOfRoundStasisDelay)
    DefineUProperty(EUraniumRoundPhase, CurrentRoundPhase)
    DefineUStructProperty(FScalableFloat, MatchTimeAtStart)
    DefineUStructProperty(FScalableFloat, MatchTimeAddedPerCheckpoint)
    DefineUProperty(bool, bPushCartIsPushableAtStart)
    DefineUProperty(float, PushersAbandonedCartDuration)
    DefineUStructProperty(FScalableFloat, DestroyActorsOnNewRound)
    // Where each team respawns: the intact CalculateRespawnData (12.50 0x1AEF750) picks by the cart's PusherTeam and
    // scatters within RespawnRadius.
    DefineUProperty(FVector, RespawnLocation_PusherTeam)
    DefineUProperty(FVector, RespawnLocation_DefenderTeam)
    DefineUStructProperty(FScalableFloat, EventTracking_TimeBetweenTicks)
    DefineUStructProperty(FScalableFloat, EventTracking_CheckPointIsNearDistance)

    static bool IsAvailable() { return StaticClass() && Member_PushCartClass.IsAvailable() && Member_PushCart.IsAvailable(); }
    // What the round machine needs: its members and UFunctions, and room for the unreflected RegisteredPOIs and UnusedPOIs.
    static bool HasRoundMachine();

    void BeginPlay();
    void OnPlaylistDataLoaded(FName PlaylistName, const FGameplayTagContainer& PlaylistContainerTags);
    void OnRep_PushCart();
    void OnAllAdditionalPlaylistLevelsVisible();
    void HandleRoundPhase(EUraniumRoundPhase NewRoundPhase);
    void OnPushCartReachedCheckPoint(int32_t CheckPointIndex);
    void StartEndOfRoundStasis();
    void MulticastSetWinningTeams(const TArray<uint8_t>& InWinningTeams);
    // 21.40's: every EventTracking_TimeBetweenTicks of a round (TickUraniumEventsTimerHandle). Core restores the cart's
    // near-checkpoint state (EventTracking_CheckPointIsNearDistance); the game messages aren't.
    void TickUraniumEvents();
    // 21.40's AFortAthenaMutator_GameModeBase::OnGamePhaseChanged(EAthenaGamePhase), Uranium's override.
    void OnGamePhaseChanged(uint8_t NewPhase);

    // 21.40's unreflected RegisteredPOIs and UnusedPOIs, at the build's own place: right after PushCart (12.50 +0x478, +0x4C8).
    TMap<FGameplayTag, FUraniumPOIData>& GetRegisteredPOIs() const;
    TArray<FGameplayTag>& GetUnusedPOIs() const;

    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnPlaylistDataLoaded);
    DECLARE_FUNCTION(execHandleRoundPhase);
    DECLARE_FUNCTION(execOnAllAdditionalPlaylistLevelsVisible);
    DECLARE_FUNCTION(execOnPushCartReachedCheckPoint);
    DECLARE_FUNCTION(execTickUraniumEvents);
    static void BeginPlayHK(AFortAthenaMutator_Uranium* This);
    static void OnGamePhaseChangedHK(AFortAthenaMutator_Uranium* This, uint8_t NewPhase);
    static void HookRoundMachine(void** VTable);
    void SpawnPushCart();
    // Core's names for the round machine's steps (12.50 has no body to name them from).
    void SetupForNextRound();
    void ReleasePlayersIntoGameplay();
    void OnRoundTimeExpired();
    void EndRound(uint8_t WinningTeam);
    void EndMatch();
    void SetRoundPhaseTimer(EUraniumRoundPhase NextRoundPhase, float Delay);
    // Core's name: RespawnLocation_PusherTeam/DefenderTeam from the cart's checkpoints.
    void UpdateRespawnLocations();
    // 21.40's unreflected members, in 12.50's padding: RoundPhaseTimerHandle, RoundStasisTimerHandle and bRoundTimerStarted
    // after CurrentRoundPhase (+0x778, +0x780, +0x788), HighestGamePhaseProcessed after OvertimeStartTime (+0x830).
    FTimerHandle& GetRoundPhaseTimerHandle() const;
    FTimerHandle& GetRoundStasisTimerHandle() const;
    bool& GetbRoundTimerStarted() const;
    uint8_t& GetHighestGamePhaseProcessed() const;
};
