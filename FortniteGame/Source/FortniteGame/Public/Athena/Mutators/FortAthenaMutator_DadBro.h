#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AFortAIPawn;
class UFortAIEncounterInfo;
class UFunction;

// 11.10's Storm King (Playlist_DADBRO_Squads, _12 and _8, all id 1069: one team, MutatorControlled win). The mutator is the
// build's own (CL-9901083): SpawnDadBro (0x144E730) at phase step BusFlying, or at the SafeZones phase at the latest;
// HandleAISpawned (0x143FAD0); HandleAIDied (0x143FA00, the game mode's win for the teams left, 0x1301A30); its
// CheckWinConditionOnPlayerRemoval (0x1436600, the end without a winner once no one is left). Core adds the Damage quest
// events of his weak points, and a log line at each step.
class AFortAthenaMutator_DadBro : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_DadBro, FortniteGame)

public:
    DefineUProperty(FVector, DadBroSpawnLocation)
    DefineUProperty(UFortAIEncounterInfo*, DadBroEncounterInstance)
    DefineUProperty(AFortAIPawn*, DadBroPawn)
    // Broadcast with the pawn as it spawned (HandleAISpawned).
    DefineUProperty(FMulticastScriptDelegate, OnDadBroSpawnedDelegate)
    // Seconds; negative until he died (HandleAIDied).
    DefineUProperty(float, TimeTakenToDefeatDadBro)

    // The match's Storm King mutator, null in any other mode.
    static AFortAthenaMutator_DadBro* GetCurrent(const AFortGameModeAthena* GameMode);

    // The match's playlist is in (AFortGameModeAthena::HandleCurrentPlaylistLoaded): hears of the Storm King's spawn.
    void StartListening();
    // Logs where the fight stands at a game phase's change.
    void ReportPhase(uint8_t GamePhase) const;

    static void HookNatives();

private:
    // Core's handlers. The weak points (BGA_DADBRO_WeakPoint_C) carry Building.Quests.TrackDamage, for which the damaged
    // building (0x14CB970) has its dealer's pawn record the damage, as for a pawn (AFortPawn::RecordDamage, slot 0x19F). What
    // sends the records as Damage quest events is stripped (UFortQuestManager::HandlePawnDidDamage), and the dealer's
    // OnDidDamage is for pawns only, so the weak points' own OnDamaged (the same parameters) stands in here.
    void HandleDadBroSpawned(AFortAIPawn* DadBro);
    void HandleWeakPointDamaged(AActor* WeakPoint, float Damage, AController* InstigatedBy, AActor* DamageCauser);
    // Logs whether his summons find a place, and the rifts and fiends as they come.
    void ReportSummons(AFortAIPawn* DadBro);
    DECLARE_FUNCTION(execHandleDadBroSpawned);
    DECLARE_FUNCTION(execHandleWeakPointDamaged);
    static inline UFunction* HandleDadBroSpawnedFunction = nullptr;
    static inline UFunction* HandleWeakPointDamagedFunction = nullptr;
};
