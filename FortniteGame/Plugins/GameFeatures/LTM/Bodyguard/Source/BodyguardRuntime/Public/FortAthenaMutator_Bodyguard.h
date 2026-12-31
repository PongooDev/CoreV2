#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AController;
class AFortPlayerController;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;

struct FBodyguardVIPPlayerData
{
    DefineUnrealStruct(FBodyguardVIPPlayerData, BodyguardRuntime)
    DefineUProperty(AFortPlayerStateAthena*, PlayerState)
    DefineUProperty(float, CurrentHealth)
    DefineUProperty(float, MaxHealth)
    DefineUProperty(bool, bIsDBNO)
    DefineUProperty(bool, bIsBeingRevived)
    DefineUProperty(bool, bAllowItemPickup)
    DefineUProperty(bool, bIsDead)

    static bool IsAvailable()
    {
        return Member_PlayerState.IsAvailable() && Member_CurrentHealth.IsAvailable() && Member_MaxHealth.IsAvailable() && Member_bIsDBNO.IsAvailable()
            && Member_bIsBeingRevived.IsAvailable() && Member_bAllowItemPickup.IsAvailable() && Member_bIsDead.IsAvailable();
    }
};

struct FBodyguardVIPDeathState
{
    DefineUnrealStruct(FBodyguardVIPDeathState, BodyguardRuntime)
    DefineUProperty(uint8_t, TeamNum)
    DefineUProperty(bool, bIsDead)

    static bool IsAvailable() { return Member_TeamNum.IsAvailable() && Member_bIsDead.IsAvailable(); }
};

// 15.50's Bodyguard (Playlist_Bodyguard_Duos, _Trios, _Squads): one of each squad is its VIP, with a pistol and a revive grenade
// alone, and the squad is out with its VIP. 21.40 doesn't have it, so names come from 15.50's reflection and log strings.
//
// What the build keeps (CL-15526472): the markers, the pickup and interaction bans, the VIP's looks and health bar, the OnReps.
// What it doesn't, and Core restores: who is VIP (AssignPlayerRolesForSquads, its virtual 0x1ED empty), the players' components,
// their items, the VIP's state (MonitorVIPPlayerStateChanges 0x114DB00 keeps its loop alone), the squad's end, the accolades.
class AFortAthenaMutator_Bodyguard : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Bodyguard, BodyguardRuntime)
    DefineUFunction(AssignPlayerRolesForSquads)
    DefineUFunction(NotifySquadmatesOnVIPTookDamage)
    DefineUFunction(NotifyVIPOnTeammateDBNO)
    DefineUFunction(UpdateSquadmatesIsReviving)

public:
    // All three replicated.
    DefineUStructArrayProperty(FBodyguardVIPPlayerData, VIPPlayerDataList)
    DefineUStructArrayProperty(FBodyguardVIPDeathState, VIPDeathStateList)
    DefineUProperty(uint8_t, RevealPlayerRole)
    DefineUStructArrayProperty(FItemAndCount, VIPItemList)
    DefineUStructArrayProperty(FItemAndCount, BodyguardItemList)
    DefineUProperty(FGameplayTagContainer, VIPLostDeathReasonTagContainter)
    DefineUStructProperty(FScalableFloat, VIPMultikillAccoladeThreshold)
    DefineUProperty(FGameplayTag, VIPKillAccoladeTag)
    DefineUProperty(FGameplayTag, VIPMultiKillAccoladeTag)
    DefineUProperty(FGameplayTag, BodyguardReviveAccoladeTag)
    DefineUProperty(FGameplayTag, VIPReviveAccoladeTag)
    DefineUProperty(FGameplayTag, VIPSurviveAccoladeTag)

    static bool IsAvailable();
    static AFortAthenaMutator_Bodyguard* GetCurrent(UWorld* World);

    static void HandleInitNewPlayerForAll(AFortPlayerController* NewPlayer);
    void HandleInitNewPlayer(AController* NewPlayer);
    void OnGamePhaseChanged(uint8_t NewPhase);
    void AssignPlayerRolesForSquads();
    // The items of the player's role, with a new pawn.
    void FortGameModeAthena_GetInventoryOverride(AController* NewPlayer);
    void AFortGameModeAthena_OnPawnDeathBeforeRespawning(AFortPlayerPawnAthena* Pawn);
    void AFortGameModeAthena_OnPawnDeathNoRespawning(AFortPlayerPawnAthena* Pawn);
    // Core's name, for a bot's death too, which the game asks no mutator about.
    void OnPlayerDied(AController* Player);
    // The VIP left alive: another of the squad takes over.
    void AFortGameModeAthena_OnLogout(AController* ExitingController);
    void NotifySquadmatesOnVIPTookDamage(uint8_t VIPTeam);
    void NotifyVIPOnTeammateDBNO(uint8_t VIPTeam);
    void UpdateSquadmatesIsReviving(uint8_t VIPTeam);
    // Core's names for what the player component tells.
    void OnPlayerPlaced(AFortPlayerController* PlayerController, AFortPlayerStateAthena* PlayerState, int32_t NewPlace);
    void OnTeammateRevived(AFortPlayerController* Reviver, bool bWasVIP);

    // Nothing on a build without the mode.
    static void HookVTables();

private:
    DECLARE_FUNCTION(execAssignPlayerRolesForSquads);
    DECLARE_FUNCTION(execNotifySquadmatesOnVIPTookDamage);
    DECLARE_FUNCTION(execNotifyVIPOnTeammateDBNO);
    DECLARE_FUNCTION(execUpdateSquadmatesIsReviving);
    static void OnGamePhaseChangedHK(AFortAthenaMutator_Bodyguard* This, uint8_t NewPhase);
    static uint8_t OnPawnDeathBeforeRespawningHK(AFortAthenaMutator_Bodyguard* This, AFortPlayerPawnAthena* Pawn);
    static uint8_t OnPawnDeathNoRespawningHK(AFortAthenaMutator_Bodyguard* This, AFortPlayerPawnAthena* Pawn);
    static void* MonitorVIPPlayerStateCall(AFortPlayerStateAthena* PlayerState);

    // Core's names.
    void AssignRole(AController* Player, bool bVIP);
    void AddVIP(AFortPlayerStateAthena* PlayerState);
    void MonitorVIP(AFortPlayerStateAthena* PlayerState);
    void OnVIPEliminated(AFortPlayerStateAthena* VIP);
    void EliminateSquad(uint8_t Team, AFortPlayerStateAthena* VIP);
    FBodyguardVIPPlayerData* FindVIPData(uint8_t Team);
};
