#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "Engine/NetSerialization.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Missions/FortMissionStormShield.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class UCurveFloat;
class UFortAthenaCustomTimeDilationManager;
class AController;
class AFortAthenaMutator_Cobalt;
class AFortPlayerController;
class AFortPlayerPawnAthena;
class AFortAthenaMutator_SynchronizedTeleport;
class AFortGameStateAthena;
class AFortPlayerStateAthena;

// One place a round's storm shield may stand (FortAthenaMutator_Cobalt's POIList; 0x80 on 12.21).
struct FTaggedPOI
{
    DefineUnrealStruct(FTaggedPOI, FortniteGame)
    DefineUProperty(FGameplayTag, POITag)
    DefineUStructProperty(FScalableFloat, Enabled)
    DefineUProperty(FVector, SpawnOffset)
    DefineUStructProperty(FScalableFloat, SelectFromAvailableShrinkLocation)
    DefineUProperty(TArray<FVector2D>, AvailableShrinkLocations)
};

// One fight of a round: the two teams (one for a bye), their shield and its place, and the round's scores, which the
// mutator's intact kill handler (AwardTeamScore, 12.21 0x19AAE00) and damage handler write by the team's index in Teams.
struct FCobaltCombatStormShieldDataEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FCobaltCombatStormShieldDataEntry, FortniteGame)
    DefineUProperty(bool, bStormShieldActive)
    DefineUProperty(TArray<uint8_t>, Teams)
    DefineUProperty(AActor*, StormShieldActor)
    DefineUProperty(FVector, StormShieldPOILocation)
    DefineUProperty(FGameplayTag, POITag)
    DefineUProperty(int8_t, RoundIndex)
    DefineUProperty(TArray<int32_t>, TeamScores)
    // 12.20+: the fight has had its first elimination.
    DefineUProperty(bool, bAwardedFirstEliminationOfRound)
    DefineUProperty(uint8_t, LeadingTeam)
    DefineUProperty(uint8_t, TieBreakerTeam)
    DefineUProperty(TArray<float>, TotalDamageDealt)
    DefineUProperty(TArray<float>, TotalDamageTaken)
    DefineUProperty(FVector2D, Team0RespawnPoint)
    DefineUProperty(FVector2D, Team1RespawnPoint)
    DefineUProperty(float, NextSupplyDropSpawnTime) // 13.40+

public:
    static bool HasNextSupplyDropSpawnTime() { return Member_NextSupplyDropSpawnTime.IsAvailable(); }
    static ptrdiff_t GetAwardedFirstEliminationOffset() { return Member_bAwardedFirstEliminationOfRound.IsAvailable() ? Member_bAwardedFirstEliminationOfRound.GetOffsetChecked() : -1; }
};

struct FCobaltCombatStormShieldArray : public FFastArraySerializer
{
    DefineUnrealStruct(FCobaltCombatStormShieldArray, FortniteGame)
    DefineUStructArrayProperty(FCobaltCombatStormShieldDataEntry, Entries)
};

// 12.50+: a fight as the clients' versus screen shows it.
struct FCobaltWidgetMatchData
{
    DefineUnrealStruct(FCobaltWidgetMatchData, FortniteGame)
    DefineUProperty(TArray<uint8_t>, Teams)
    DefineUProperty(FGameplayTag, POITag)
};

struct FCobaltWidgetRoundData
{
    DefineUnrealStruct(FCobaltWidgetRoundData, FortniteGame)
    DefineUProperty(int8_t, RoundNumber)
    DefineUProperty(int8_t, FirstRound)
    DefineUStructArrayProperty(FCobaltWidgetMatchData, CurrentRoundMatches)
    DefineUProperty(TArray<uint8_t>, PreviousRoundWinners)
};

// A fight's storm shield (CobaltStormShield_C). Its StormShieldShrinkTimerComplete (12.21 0x17F2070, intact) shrinks it
// to the mutator's StormShieldShrinkRadius at its StormShieldShrinkRate and moves it to CachedShrinkLocation; what set
// that location and the timer is stripped with the mutator's round flow.
class AAthenaCobaltStormShield : public AFortMissionStormShield
{
    DefineUnrealClass(AAthenaCobaltStormShield, FortniteGame)
    DefineUFunction(StormShieldShrinkTimerComplete)

public:
    DefineUProperty(AFortAthenaMutator_Cobalt*, CachedMutator)
    DefineUProperty(FTimerHandle, ShrinkTimerHandle)
    DefineUProperty(float, ClientStormShieldShrinkTimerValue)

    static bool IsAvailable();
    // 21.40's CachedShrinkLocation: unreflected on 12.21, right after CachedMutator (+0x4D0, which the shrink reads).
    FVector& GetCachedShrinkLocation() const;
    void StormShieldShrinkTimerComplete();
    // 21.40's: sets bStormShieldActive, the unreflected first bit after AFortMissionStormShield (12.21 +0x468, 21.40
    // +0x5A0). The mutator's intact safe-zone override (12.21 Cobalt vtable slot 256, 0x19B2840) counts a pawn as inside
    // only within an active shield's radius, so a shield left inactive is storm for everyone in it.
    void SetCobaltStormShieldActive(bool bInStormShieldActive);
};

// Spy Games' Operation: Knockout (12.20+, Playlist_Cobalt_Squads_P_Respawn; CobaltMutator_P_Respawn_C): squads paired in
// a bracket, each pair fighting in its own storm shield at a POI for RoundDuration, the squad with more eliminations
// going on. 12.21 (CL-12353830) keeps the mutator's data, its scoring (kills, damage), its respawn answers (in its fight's
// shield; none for a team in TeamLosers) and its CheckWinConditionOnPlayerRemoval (slot 0xE8, 0x19B22F0: with respawns on
// it always overrides the game's last-team check, so the mutator ends the match). The round flow is stripped: its
// OnGamePhaseChanged (slot 0x18E, 0x19BC750) is a lone jmp to AFortAthenaMutator_GameModeBase's (0x19EA320), and
// SetupStormShieldsForNextRound_*, BeginRoundTimer and IncrementActiveRound have no body left. Core restores the flow
// from that override (HookVTables), with FTimerManager timers for the round's delays.
class AFortAthenaMutator_Cobalt : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Cobalt, FortniteGame)

public:
    // The slow motion as a round ends (UFortAthenaCustomTimeDilationManager).
    DefineUProperty(const UCurveFloat*, EndRoundTimeDilationCurve)
    DefineUProperty(float, EndRoundTimeDilationDuration)
    DefineUProperty(UFortAthenaCustomTimeDilationManager*, TimeDilationManager)
    static bool HasEndRoundTimeDilation() { return Member_EndRoundTimeDilationCurve.IsAvailable() && Member_EndRoundTimeDilationDuration.IsAvailable() && Member_TimeDilationManager.IsAvailable(); }

    DefineUProperty(UClass*, StormShieldClass)
    DefineUStructArrayProperty(FTaggedPOI, POIList)
    DefineUStructProperty(FScalableFloat, MinimumDistanceBetweenPOIs)
    DefineUStructProperty(FScalableFloat, StormShieldRadius)
    // 13.00 (CL-13649278) replaced StormShieldRadius with these two (13.00's curve rows: 4375 per player, 0.175).
    DefineUStructProperty(FScalableFloat, StormShieldRadiusMultiplierPerPlayer)
    DefineUStructProperty(FScalableFloat, StormShieldMinRadiusMultiplier)
    DefineUStructProperty(FScalableFloat, DelayBeforeStormShrink)
    DefineUStructProperty(FScalableFloat, StormShieldShrinkLocationMinOffset)
    DefineUStructProperty(FScalableFloat, StormShieldShrinkLocationMaxOffset)
    DefineUStructProperty(FScalableFloat, DelayBeforeNextRound)
    DefineUStructProperty(FScalableFloat, DelayBeforePushToSpectateMode)
    DefineUStructProperty(FScalableFloat, RadiusRatioForRespawn)
    DefineUStructProperty(FScalableFloat, HeightOfSpawnIntoNewStormShield)
    DefineUProperty(float, RespawnFallbackHeight)
    static bool HasRespawnFallbackHeight() { return Member_RespawnFallbackHeight.IsAvailable(); }
    DefineUStructProperty(FScalableFloat, DistanceBetweenPlayersOfSameTeamDuringRespawn)
    DefineUStructProperty(FScalableFloat, RoundDuration)
    DefineUStructProperty(FScalableFloat, MinimumVersusScreenDuration)
    DefineUProperty(bool, bTeleportComplete)
    DefineUProperty(bool, bRoundStartWidgetSequenceRunning)
    DefineUStructProperty(FCobaltCombatStormShieldArray, CombatStormShieldArray)
    DefineUProperty(int8_t, ActiveRound)
    DefineUProperty(bool, bIsCobaltFinished)
    DefineUProperty(int8_t, FirstRound)
    DefineUProperty(TArray<uint8_t>, TeamWinners)
    DefineUProperty(TArray<uint8_t>, TeamLosers)
    DefineUProperty(bool, bClientPlaylistTimerStarted)
    // The XP table's target tags for a round played to its end and a round won (Athena.LTM.CobaltRespawn.*).
    DefineUProperty(FGameplayTag, RoundCompleteAccoladeTag)
    DefineUProperty(FGameplayTag, RoundWinAccoladeTag)
    DefineUProperty(FGameplayTag, FirstEliminationAccoladeTag)
    static bool HasRoundAccolades() { return Member_RoundCompleteAccoladeTag.IsAvailable() && Member_RoundWinAccoladeTag.IsAvailable(); }
    static bool HasFirstEliminationAccolade() { return Member_FirstEliminationAccoladeTag.IsAvailable() && Member_CombatStormShieldArray.IsAvailable(); }

    // What a player loses between two rounds.
    DefineUStructProperty(FScalableFloat, ResetPlayerInventoryBetweenRounds)
    DefineUProperty(TArray<EFortItemType>, ItemTypesToRemove)
    static bool HasInventoryReset() { return Member_ResetPlayerInventoryBetweenRounds.IsAvailable() && Member_ItemTypesToRemove.IsAvailable(); }
    // 13.40+: the seconds between two supply drops in a fight.
    DefineUStructProperty(FScalableFloat, MinSupplyDropSpawnTime)
    DefineUStructProperty(FScalableFloat, MaxSupplyDropSpawnTime)
    static bool HasSupplyDrops() { return Member_MinSupplyDropSpawnTime.IsAvailable() && Member_MaxSupplyDropSpawnTime.IsAvailable() && FCobaltCombatStormShieldDataEntry::HasNextSupplyDropSpawnTime(); }

    // 14.10+: the pairs keep to the bracket's tree.
    DefineUStructProperty(FScalableFloat, bUseStrictBracketStructure)
    bool UsesStrictBracketStructure() const { return Member_bUseStrictBracketStructure.IsAvailable() && bUseStrictBracketStructure.GetValueAtLevel(0.0f) != 0.0f; }
    DefineOptionalUProperty(AFortAthenaMutator_SynchronizedTeleport*, TeleportMutator)
    DefineUProperty(bool, bRespawnEnabled)
    bool RespawnsPlayers() const { return Member_bRespawnEnabled.IsAvailable() && bRespawnEnabled; }

    // 12.50+: the round for the clients' versus screen. Its OnRep (14.20 0x216C090) is all that shows the screen there.
    DefineUStructProperty(FCobaltWidgetRoundData, WidgetRoundData)
    // 12.60+: the clients' round result has been up long enough. Its OnRep hides the result, and until it is set the
    // mutator's intact answer (14.20 slot 0x120, 0x215B210) holds back AAthenaHUDMenu::StartPostGame (0x55DB710).
    DefineOptionalUProperty(bool, bIsFinishedDisplayingRoundEndUI)

    static bool IsAvailable();
    // Core's: the match's Knockout mutator, 14.10's CobaltHighTower too; null in any other mode.
    static AFortAthenaMutator_Cobalt* GetCurrent(const UObject* WorldContextObject);

    // 21.40's AFortAthenaMutator_GameModeBase::OnGamePhaseChanged(EAthenaGamePhase), which the base's BeginPlay binds to
    // the game state's GamePhaseChanged: the bracket starts as the match reaches the safe zones.
    void OnGamePhaseChanged(uint8_t NewPhase);

    // 21.40's names. The round's fights, the teleport into them, the round's timer and its end.
    void SetupStormShieldsForNextRound_Bracket();
    void TeleportPlayersToStormShields();
    void BeginRoundTimer();
    void OnRoundTimerComplete();
    void IncrementActiveRound();
    // The build's own, intact: the team's score in its fight of this round. False where the build's isn't found.
    bool AwardTeamScore(int32_t Score, uint8_t Team);
    // Core's names: the stripped code behind ResetPlayerInventoryBetweenRounds and NextSupplyDropSpawnTime.
    void ResetPlayerInventory(AController* Controller) const;
    static void ClearClientPowerCancelTag(AFortPlayerController* PlayerController);
    static void HandlePunchProjectileDestroyed(AActor* Projectile);
    static void BindPowerCancelTagClearing(UWorld* World);
    void ScheduleSupplyDrop(FCobaltCombatStormShieldDataEntry& Entry);
    void SpawnSupplyDrop(AAthenaCobaltStormShield* Shield);
    int32_t GetFinalRoundIndex() const;
    TArray<AFortPlayerStateAthena*> GetPlayerStatesForTeam(uint8_t Team) const;
    // Core's: the shield of the team's fight in this round, null once the round is decided.
    AAthenaCobaltStormShield* GetStormShieldForTeam(uint8_t Team) const;
    // Core's: Place, or as far toward it from the shield's middle as the map's invisible walls let a player go.
    FVector KeepInsideWalls(const FVector& Middle, const FVector& Place) const;
    // The radius of a fight's storm shield for the teams in it: StormShieldRadius up to 12.61, from the per-player
    // multipliers on 13.00.
    float GetStormShieldRadiusForTeams(const TArray<uint8_t>& FightTeams) const;

    static void HookVTables();

protected:
    // The same for a child class, whose vtable is its own (14.10's AFortAthenaMutator_CobaltHighTower).
    static void HookVTables(UClass* Class);

private:
    DECLARE_FUNCTION(execHandlePunchProjectileDestroyed);
    // Core's names: WidgetRoundData from ActiveRound's fights as the versus screen comes up, and closed as it goes down.
    void UpdateWidgetRoundData();
    void CloseWidgetRoundData();
    // Marvel Knockout's TeleportMutator, which holds the players over their fight while the versus screen is up; null in the
    // other Knockouts, whose players drop at once.
    AFortAthenaMutator_SynchronizedTeleport* GetHoldingTeleportMutator();
};
