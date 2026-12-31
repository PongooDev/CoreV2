#pragma once

#include "Athena/Mutators/FortAthenaMutator_CustomStormMovement.h"
#include "Athena/Mutators/FortAthenaMutator_GameModeBase.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "StructArray.h"

class AController;
class AFortAthenaMutator_PlayerSpawnPod;
class AFortAthenaSupplyDrop;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class UCurveFloat;
class UFortAbilitySet;
class UFortAthenaCustomTimeDilationManager;

// 15.10's order. The clients' round screens (OnRep_PhosphorusPhase) and what the build still answers for the mode go by it:
// a respawn is allowed from RoundSetup to PodsLaunched, damage is dealt in RoundInProgress alone.
enum class EPhosphorusPhase : uint8_t
{
    PreMatch,
    RoundSetup,
    PrePodLaunch,
    PodsLaunched,
    RoundInProgress,
    RoundEnd,
    RoundEndUI,
    MatchEnd,
    // From 15.50.
    MatchEndUI
};

struct FPhosphorusTeamData
{
    DefineUnrealStruct(FPhosphorusTeamData, PhosphorusRuntime)
    DefineUProperty(uint8_t, TeamNum)
    DefineUProperty(uint8_t, NumRoundsWon)

    static bool IsAvailable() { return Member_TeamNum.IsAvailable() && Member_NumRoundsWon.IsAvailable(); }
};

// Shockwave's rounds (15.10; the playlists' class is its child AFortAthenaMutator_PhosphorusWipeout): the teams come down in
// pods round a place of the island, the last one standing wins the round, and NumRoundsToWin rounds the match. 15.10 keeps
// the questions the game asks the mode, its look-ups and the clients' half; the flow from phase to phase is stripped.
class AFortAthenaMutator_Phosphorus : public AFortAthenaMutator_GameModeBase
{
    DefineUnrealClass(AFortAthenaMutator_Phosphorus, PhosphorusRuntime)
    DefineUFunction(OnRep_PhosphorusPhase)
    DefineUFunction(OnRep_CurrentRound)

public:
    DefineUProperty(UFortAbilitySet*, EjectAbilitySet)
    DefineUProperty(UFortAbilitySet*, LeaderAbilitySet)
    static bool HasAbilitySets() { return Member_EjectAbilitySet.IsAvailable() && Member_LeaderAbilitySet.IsAvailable(); }
    DefineUProperty(EPhosphorusPhase, PhosphorusPhase)
    DefineUProperty(AFortAthenaMutator_CustomStormMovement*, StormMutator)
    DefineUStructArrayProperty(FPhosphorusTeamData, TeamDataArray)
    DefineUStructProperty(FScalableFloat, InnerLandRadiusPercent)
    DefineUStructProperty(FScalableFloat, OuterLandRadiusPercent)
    DefineUStructProperty(FScalableFloat, TeamLandWedgeAngleRandPercent)
    DefineUProperty(AFortAthenaMutator_PlayerSpawnPod*, PlayerSpawnPodMutator)
    DefineUStructProperty(FScalableFloat, AdvanceRoundDelay)
    DefineUStructProperty(FScalableFloat, EndRoundUIDuration)
    DefineUStructProperty(FScalableFloat, PreFirstRoundFadeOutDuration)
    DefineUProperty(int32_t, CurrentRound)
    DefineUProperty(const UCurveFloat*, EndRoundTimeDilationCurve)
    DefineUStructProperty(FScalableFloat, EndRoundTimeDilationDuration)
    DefineUProperty(UFortAthenaCustomTimeDilationManager*, TimeDilationManager)
    static bool HasEndRoundTimeDilation() { return Member_EndRoundTimeDilationCurve.IsAvailable() && Member_TimeDilationManager.IsAvailable(); }
    // From 15.50: how long RoundEnd lasts, which was the slow motion's length before. MatchEndUI came with it.
    DefineUStructProperty(FScalableFloat, EndRoundDuration)
    DefineUStructProperty(FScalableFloat, NumRoundsToWin)
    DefineUProperty(uint8_t, RoundWinningTeamNum)
    DefineUStructProperty(FScalableFloat, DesiredSupplyDrops)
    DefineUStructProperty(FScalableFloat, SupplyDropPercentSafeZoneRadiusToUse)
    DefineUStructProperty(FScalableFloat, SupplyDropMinTimeUntilSpawn)
    DefineUStructProperty(FScalableFloat, SupplyDropMaxTimeUntilSpawn)
    // From 15.20.
    DefineUProperty(TArray<AFortAthenaSupplyDrop*>, SupplyDrops)
    static bool HasSupplyDrops() { return Member_SupplyDrops.IsAvailable(); }

    static bool IsAvailable();

    void OnGamePhaseChanged(uint8_t NewPhase);
    // Epic's name (a virtual whose body is stripped): the next round begins.
    void AdvanceRound();
    // Epic's names, their UFunctions' bodies stripped.
    void OnPrePodLaunch();
    void OnAllPodsLaunched();
    void OnAllPodsLanded();
    void OnPawnEjectedFromPod(AFortPlayerPawnAthena* Pawn);

    static void HookVTables();

private:
    // Core's names.
    static bool HookPlayerRemoval();
    void SetPhosphorusPhase(EPhosphorusPhase NewPhase);
    void SetPhaseTimer(void (AFortAthenaMutator_Phosphorus::*Next)(), float Delay);
    bool SelectRoute();
    void HoldStorm();
    void StartStorm();
    void TeleportPlayersToPods();
    // To the pawn's OnFortPlayerDied, whose signature execCoreOnPawnDied has.
    void ListenForDeath(AFortPlayerPawnAthena* Pawn);
    DECLARE_FUNCTION(execCoreOnPawnDied);
    void CheckForEndOfRound();
    void EndRound(uint8_t WinningTeam);
    void ShowRoundEnd();
    void FinishRound();
    void SpawnSupplyDrop();
    FPhosphorusTeamData* GetTeamData(uint8_t Team) const;
    bool IsLeadingTeam(uint8_t Team) const;

    static void OnGamePhaseChangedHK(AFortAthenaMutator_Phosphorus* This, uint8_t NewPhase);
    static uint8_t ShouldRemoveFromAlivePlayersHK(AFortAthenaMutator_Phosphorus* This, bool& bShouldRemove);
    static uint8_t ShouldDeferPlayerTeamPlacementOnPawnDiedHK(AFortAthenaMutator_Phosphorus* This, bool& bOutShouldDefer, AController* Controller);
};
