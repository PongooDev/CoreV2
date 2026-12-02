#pragma once

#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyBase.h"
#include "Containers/Array.h"
#include "Reflection.h"

class AFortGameModeAthena;

// The player bots' mutator (8.20+): an EQS spawning policy whose items (UFortAthenaMutator_PlayerBotSpawningPolicyData)
// spawn bots through the game mode's server bot manager. Its BeginPlay (10.40 CL-9380822 0x12C58B0) has the game mode
// make that manager from ServerBotManagerClass (the call AFortGameModeAthena::CreateServerBotManager restores), then counts
// the bots its items want. How many it keeps spawned (its override 0x12D34A0) is that count, capped by the playlist's
// MaxPlayers less the players in the match.
class AFortAthenaMutator_Bots : public AFortAthenaMutator_SpawningPolicyEQS
{
    DefineUnrealClass(AFortAthenaMutator_Bots, FortniteGame)

public:
    DefineUProperty(TArray<UObject*>, BotSpawningDataItems)
    DefineUProperty(UClass*, ServerBotManagerClass)
    static bool IsAvailable() { return StaticClass() && Member_BotSpawningDataItems.IsAvailable() && Member_ServerBotManagerClass.IsAvailable(); }
    static int32_t ServerBotManagerClassOffset() { return Member_ServerBotManagerClass.GetOffsetChecked(); }

    // Core's: spawns the match's bots mutator for Phoebe (10.40+), as a playlist's would be. 10.40's paks have Phoebe's
    // Blueprints and queries (BP_PhoebeManager, BP_PlayerPawn_Athena_Phoebe, EQS_Phoebe_BaseNavigation and
    // EQS_Phoebe_SpawnAroundPOI) but no playlist, level or mutator Blueprint that places this mutator, so Core fills it with
    // them: one bot policy item for up to NumBots bots. Null when the build lacks a class, member or asset.
    static AFortAthenaMutator_Bots* SpawnPhoebeMutator(AFortGameModeAthena* GameMode, int32_t NumBots);
    // BP_Phoebe_Mutator_C, Epic's bots mutator that Chapter 2's playlists place (11.00+); null on builds without it.
    static UClass* GetPlaylistPhoebeMutatorClass();

    // 11.00 (CL-9603448): the two places Phoebe's warmup pause ends (21.40's UAthenaAIServicePlayerBots names), which 11.00
    // keeps without their game mode part (Finder::ResolvePhoebeWarmupUnpauseLive): OnAllBotsSpawned (slot 0x164), which
    // the server bot manager asks as bots come in and which marks the spawning done once it has every wanted bot, and
    // UnpauseWarmupFailSafe, the FTimerManager callback the spawning update arms in the warmup
    // (Phoebe.UnpauseWarmupFailSafeTime, 60 s). Both restored: the build's body, then the game mode's warmup goes on.
    static void HookWarmupUnpause();

private:
    static void OnAllBotsSpawnedHK(AFortAthenaMutator_Bots* This);
    static void UnpauseWarmupFailSafeHK(AFortAthenaMutator_Bots* This);
    static inline void (*OnAllBotsSpawnedOG)(AFortAthenaMutator_Bots* This) = nullptr;
};
