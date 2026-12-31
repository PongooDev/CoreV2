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

class UCurveFloat;
class UFortAthenaCustomTimeDilationManager;
class AFortAthenaMutator_SynchronizedTeleport;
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

enum class EUraniumGameEndedReason : uint8_t
{
    GameIsStillInProgress = 0,
    AllRoundsPlayed = 1,
    EarlyGameEnd_BlowOut = 2,
    EarlyGameEnd_OutNumbered = 3,
};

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
// TickUraniumEvents, OnPushCartPushersOrDefendersChanged and HandleTeleportComplete share the stub exec 0x752DE0;
// TeleportPlayerLoadComplete's is the stepping stub 0x69D880. Nothing sets TeleportMutator, bInOvertime or
// CheckpointTeleportComplete; OnRep_bInOvertime (exec 0x27E2C70) and OnRep_TeleportComplete (0x1B00F00: with
// CheckpointTeleportComplete's bit 0 it broadcasts OnTeleportOutComplete) are intact.
// The round's clock on the HUD is the game state's playlist timer (UraniumRoundCountdown is a ULTMCountdownWidgetBase, which
// binds the game state's FinalCountdownTick/Started/Finished, 12.50 +0x1038/+0x1048/+0x1058, broadcast by each client's
// countdown from PlaylistEndTime): Core starts it with the round (AFortGameStateAthena::StartPlaylistTimer).
// Not restored yet: TickUraniumEvents' game messages
// (GameMessages_Pushers/Defenders), bOnRoundSetUpResetPlayerAbilities, the respawn waves'
// OnWaveLaunched (RespawnWaveMutator) and TeleportPlayerLoadComplete (Core's teleport has no client load to wait for).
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
    DefineUFunction(OnPushCartPushersOrDefendersChanged)
    DefineUFunction(OnRep_bInOvertime)
    DefineUFunction(HandleTeleportComplete)
    DefineUFunction(OnRep_TeleportComplete)

public:
    // The slow motion as a round ends (UFortAthenaCustomTimeDilationManager).
    DefineUProperty(const UCurveFloat*, EndRoundTimeDilationCurve)
    DefineUProperty(float, EndRoundTimeDilationDuration)
    DefineUProperty(UFortAthenaCustomTimeDilationManager*, TimeDilationManager)
    static bool HasEndRoundTimeDilation() { return Member_EndRoundTimeDilationCurve.IsAvailable() && Member_EndRoundTimeDilationDuration.IsAvailable() && Member_TimeDilationManager.IsAvailable(); }

    DefineUProperty(UClass*, PushCartClass)
    DefineUProperty(TWeakObjectPtr<AFortPlayerPushableCart>, PushCart)
    DefineUProperty(UClass*, StormShieldClass)
    // Replicated. The safe-zone override (12.50 0x1A928F0) asks it whether a location is inside, in RoundActive only.
    DefineUProperty(AActor*, StormShield)
    DefineUStructProperty(FScalableFloat, SafeZoneRadius)
    DefineUStructProperty(FScalableFloat, bPerkSelectBeforePOICamera)
    // Each round unlocks a perk for every player (Mutator_Uranium_P_C: on; 12.50 +0x848 bit 1).
    DefineBitfieldUProperty(bPerkModeOn)
    DefineUProperty(FUraniumPOIData, CurrentPOI)
    DefineUProperty(int32_t, NumberOfRounds)
    // When the match ends before NumberOfRounds (CheckIfGameShouldEnd). Mutator_Uranium_P_C keeps the constructor's (21.40: 2, 3
    // and 0.5).
    DefineUStructProperty(FScalableFloat, EarlyEndGame_BlowOutRoundNumberMin)
    DefineUStructProperty(FScalableFloat, EarlyEndGame_BlowOutPointSpread)
    DefineUStructProperty(FScalableFloat, EarlyEndGame_OutNumberedPercent)
    DefineUProperty(EUraniumRoundEndCondition, RoundEndCondition)
    DefineUProperty(EUraniumCartMovementRuleOnNewRound, CartMovementRuleOnNewRound)
    DefineUStructProperty(FScalableFloat, bOnRoundEndSwitchTeamRoles)
    // float[EUraniumRoundPhase::MAX]: how long each phase lasts before the next.
    DefineUProperty(float, RoundPhaseDurations)
    DefineUProperty(FUraniumRoundData, RoundData)
    DefineUProperty(float, EndOfRoundStasisDelay)
    // The XP table's target tags for a round played, a round won and the match won (Athena.LTM.UraniumP.*).
    DefineUProperty(FGameplayTag, RoundCompleteAccoladeTag)
    DefineUProperty(FGameplayTag, RoundWinAccoladeTag)
    DefineUProperty(FGameplayTag, MatchWinAccoladeTag)
    static bool HasAccolades() { return Member_RoundCompleteAccoladeTag.IsAvailable() && Member_RoundWinAccoladeTag.IsAvailable() && Member_MatchWinAccoladeTag.IsAvailable(); }
    DefineUProperty(EUraniumRoundPhase, CurrentRoundPhase)
    DefineUStructProperty(FScalableFloat, MatchTimeAtStart)
    DefineUStructProperty(FScalableFloat, MatchTimeAddedPerCheckpoint)
    DefineUProperty(bool, bPushCartIsPushableAtStart)
    DefineUProperty(float, PushersAbandonedCartDuration)
    DefineUStructProperty(FScalableFloat, DestroyActorsOnNewRound)
    // What a new round clears when DestroyActorsOnNewRound is set (Mutator_Uranium_P_C: BuildingFloor, BuildingWall,
    // BuildingRoof and FortProjectileBase).
    DefineUProperty(TArray<UClass*>, ActorClassesToDestroy)
    // Overtime (21.40's layout, which 12.50's matches): while bInOvertime, the pushers may be off the cart for
    // PushersAbandonedCartOvertime seconds (a curve over 0..PushersAbandonedCartOvertimeInterval, the overtime's
    // PushersAbandonedCartOvertimeDuration seconds split in that many steps: Uranium.Escort.Time.Overtime runs from 10 s
    // down to 0.5 s over X 0..20; Payload's own row is 5 s flat) before the round is the defenders'. The clients'
    // Uranium_OvertimeCountdown counts PushersAbandonedCartStartTime + PushersAbandonedCartDuration down against the
    // server's world time; StartTime is -1 while nobody counts (the constructor's, 12.50 0x1AE55F0).
    DefineUStructProperty(FScalableFloat, PushersAbandonedCartOvertime)
    DefineUProperty(int32_t, PushersAbandonedCartOvertimeInterval)
    DefineUStructProperty(FScalableFloat, PushersAbandonedCartOvertimeDuration)
    DefineUProperty(float, PushersAbandonedCartStartTime)
    DefineBitfieldUProperty(bInOvertime)
    // The teams' respawn spots along the route. RespawnLocationOffset_* is how far from its anchor a team respawns (the
    // pushers behind it, the defenders ahead); the anchor is a checkpoint until the cart is
    // StartMovingRespawnCheckPointPct_* of the way to the next one, then (up to StopMovingRespawnCheckPointPct_*) the
    // offset is scaled by MovingRespawnOffsetMultiplier_* and, with bAlignMovingRespawnToCart, measured from the cart.
    // CurrentMovingRespawnOffset_* (12.50: MovingRespawnOffset_*) is the offset in use.
    DefineUProperty(float, RespawnRadius)
    DefineUStructProperty(FScalableFloat, RespawnLocationOffset_PusherTeam)
    DefineUStructProperty(FScalableFloat, RespawnLocationOffset_DefenderTeam)
    DefineUStructProperty(FScalableFloat, StartMovingRespawnCheckPointPct_PusherTeam)
    DefineUStructProperty(FScalableFloat, StartMovingRespawnCheckPointPct_DefenderTeam)
    DefineUStructProperty(FScalableFloat, StopMovingRespawnCheckPointPct_PusherTeam)
    DefineUStructProperty(FScalableFloat, StopMovingRespawnCheckPointPct_DefenderTeam)
    DefineUStructProperty(FScalableFloat, MovingRespawnOffsetMultiplier_PusherTeam)
    DefineUStructProperty(FScalableFloat, MovingRespawnOffsetMultiplier_DefenderTeam)
    DefineUStructProperty(FScalableFloat, bAlignMovingRespawnToCart)
    DefineRenamedUProperty(float, CurrentMovingRespawnOffset_PusherTeam, MovingRespawnOffset_PusherTeam)
    DefineRenamedUProperty(float, CurrentMovingRespawnOffset_DefenderTeam, MovingRespawnOffset_DefenderTeam)
    // The round's teleport: the playlist's Mutator_Uranium_SynchronizedTeleport_C, how high over their respawn spots the
    // teams arrive (Uranium.TeleportHeight: 5000), and what the clients are told (both replicated; bit 0 is read).
    DefineUProperty(AFortAthenaMutator_SynchronizedTeleport*, TeleportMutator)
    DefineUProperty(uint8_t, CheckpointTeleportPlayersReleased)
    DefineUProperty(uint8_t, CheckpointTeleportComplete)
    DefineUStructProperty(FScalableFloat, TeleportHeight)
    // Where each team respawns: the intact CalculateRespawnData (12.50 0x1AEF750) picks by the cart's PusherTeam and
    // scatters within RespawnRadius.
    DefineUProperty(FVector, RespawnLocation_PusherTeam)
    DefineUProperty(FVector, RespawnLocation_DefenderTeam)
    DefineUStructProperty(FScalableFloat, EventTracking_TimeBetweenTicks)
    DefineUStructProperty(FScalableFloat, EventTracking_CheckPointIsNearDistance)

    static bool IsAvailable() { return StaticClass() && Member_PushCartClass.IsAvailable() && Member_PushCart.IsAvailable(); }
    // What the round machine needs: its members and UFunctions, and room for the unreflected RegisteredPOIs and UnusedPOIs.
    static bool HasRoundMachine();
    // What overtime needs: its members (and room for 21.40's unreflected PushersAbandonedCartTimerHandle and
    // OvertimeStartTime among them), its UFunctions and the cart's OnPushersOrDefendersChanged.
    static bool HasOvertime();
    static bool HasMovingRespawns();
    static bool HasRoundTeleport();
    static bool HasStormShield();
    static bool HasPerkModeOn() { return Member_bPerkModeOn.IsAvailable(); }
    static bool HasRespawnLocations() { return Member_RespawnLocation_PusherTeam.IsAvailable() && Member_RespawnLocation_DefenderTeam.IsAvailable(); }
    static bool HasActorClassesToDestroy() { return Member_ActorClassesToDestroy.IsAvailable(); }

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
    // 21.40's: the cart's OnPushersOrDefendersChanged. In overtime the abandoned-cart count starts as the last pusher
    // leaves the cart and stops as one comes back.
    void OnPushCartPushersOrDefendersChanged();
    void OnRep_bInOvertime();
    // 21.40's: the teleport mutator's group teleport is done. The clients hide their "teleporting" message
    // (CheckpointTeleportComplete, OnRep_TeleportComplete).
    void HandleTeleportComplete();
    void OnRep_TeleportComplete();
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
    DECLARE_FUNCTION(execOnPushCartPushersOrDefendersChanged);
    DECLARE_FUNCTION(execHandleTeleportComplete);
    static void BeginPlayHK(AFortAthenaMutator_Uranium* This);
    static void OnGamePhaseChangedHK(AFortAthenaMutator_Uranium* This, uint8_t NewPhase);
    static void HookRoundMachine(void** VTable);
    // Core's names for the round machine's steps (12.50 has no body to name them from), but for EndRound, which is 21.40's.
    void SetupForNextRound();
    void OnRoundTimeExpired();
    void EndRound(uint8_t WinningTeam);
    EUraniumGameEndedReason CheckIfGameShouldEnd(int8_t JustCompletedRoundNumber, uint8_t JustCompletedRoundWinningTeam) const;
    void EndMatch();
    void SetRoundPhaseTimer(EUraniumRoundPhase NextRoundPhase, float Delay);
    // Core's name. The round's teleport: both teams' living players to TeleportHeight over their respawn spots, held
    // there by the teleport mutator until ReleasePlayersIntoGameplay.
    void BeginRoundTeleport();
    // Overtime's start and end (21.40's name), and the abandoned-cart timer's end (the defenders' round; Core's names).
    void SetInOvertime(bool bNewInOvertime);
    void ClearPushersAbandonedCart();
    void OnPushersAbandonedCartTimeExpired();
    // 21.40's unreflected members, in 12.50's padding: RoundPhaseTimerHandle, RoundStasisTimerHandle and bRoundTimerStarted
    // after CurrentRoundPhase (+0x778, +0x780, +0x788), HighestGamePhaseProcessed after OvertimeStartTime (+0x830).
    FTimerHandle& GetRoundPhaseTimerHandle() const;
    FTimerHandle& GetRoundStasisTimerHandle() const;
    bool& GetbRoundTimerStarted() const;
    // PushersAbandonedCartTimerHandle between PushersAbandonedCartStartTime and PushersAbandonedCartDuration (+0x820),
    // OvertimeStartTime after the latter (+0x82C).
    FTimerHandle& GetPushersAbandonedCartTimerHandle() const;
    float& GetOvertimeStartTime() const;
    uint8_t& GetHighestGamePhaseProcessed() const;
};
