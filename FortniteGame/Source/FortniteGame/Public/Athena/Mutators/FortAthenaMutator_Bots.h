#pragma once

#include "Athena/Mutators/FortAthenaMutator_SpawningPolicyBase.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class AFortGameModeAthena;
class AFortAthenaAIBotController;
class UBotELOSpawningInfo;

// The match's spawning infos of the bots mutator (11.00+), which InitializeMMRInfos fills; with none no bot spawns.
// 11.00-12.10 reflect it as FMMRSpawingInfo; 12.21 (CL-12353830) renames it FMMRSpawningBotsRuntimeInfo (same
// ELOSpawningInfos at +0x18; 21.40 has neither name).
struct FMMRSpawningBotsRuntimeInfo
{
    DefineRenamedUnrealStruct(FMMRSpawningBotsRuntimeInfo, FMMRSpawingInfo, FortniteGame)
    DefineUProperty(TArray<UObject*>, ELOSpawningInfos)
    static bool HasELOSpawningInfos() { return Member_ELOSpawningInfos.IsAvailable(); }
};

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
    // 8.20 to 11.30; 11.31 (CL-10800459) moved it to AFortGameModeAthena::ServerBotManagerClass.
    DefineOptionalUProperty(UClass*, ServerBotManagerClass)
    static bool IsAvailable() { return StaticClass() && Member_BotSpawningDataItems.IsAvailable(); }
    static bool HasServerBotManagerClass() { return Member_ServerBotManagerClass.IsAvailable(); }
    static int32_t ServerBotManagerClassOffset() { return Member_ServerBotManagerClass.GetOffsetChecked(); }
    // 11.00+: the bot customization SpawnBot reuses (made on its first call, PawnClass set on every call).
    DefineOptionalUProperty(UObject*, CacheBotData)
    // 11.00+: the bots leave the warmup in the air with the players (BP_Phoebe_Mutator_DM_SpawnInAir, the Chapter 2 intro's
    // playlists): UFortServerBotManagerAthena::SetPlayerBotsRestartLeft. False on builds without it.
    DefineOptionalUProperty(bool, bSpawnInAir)
    // 11.00+: the bots fight only the players (the players against bots playlists).
    DefineOptionalUProperty(bool, bBotHostileToHumanPlayersOnly)
    DefineUStructProperty(FMMRSpawningBotsRuntimeInfo, CachedMMRSpawningInfo)
    // 11.00+ (CL-9562734 0x1401230, intact): spawns BotPawnClass through the game mode's server bot manager's SpawnBot
    // with CacheBotData, at InSpawnLocation (InSpawnLocator's when given; a random yaw without a rotation), then hands the
    // bot to the mutator as its spawning policy does with the bots it spawns (vtable +0xB20).
    DefineUFunction(SpawnBot)

    // Core's: spawns the match's bots mutator for Phoebe (10.40+), as a playlist's would be. 10.40's paks have Phoebe's
    // Blueprints and queries (BP_PhoebeManager, BP_PlayerPawn_Athena_Phoebe, EQS_Phoebe_BaseNavigation and
    // EQS_Phoebe_SpawnAroundPOI) but no playlist, level or mutator Blueprint that places this mutator, so Core fills it with
    // them: one bot policy item for up to NumBots bots. Null when the build lacks a class, member or asset.
    // 11.00+: once the match's playlist is in, as a playlist's modifier would place it. Its BeginPlay takes the players
    // the match was assigned and builds its spawning infos from them and the playlist's size; it never reads them again.
    static AFortAthenaMutator_Bots* SpawnPhoebeMutator(AFortGameModeAthena* GameMode, int32_t NumBots);
    // BP_Phoebe_Mutator_C, Epic's bots mutator that Chapter 2's playlists place (11.00+); null on builds without it.
    static UClass* GetPlaylistPhoebeMutatorClass();
    // Core's, once per process as a match's world starts: the asset registry learns of Phoebe's tables. ApplyTableOverrides
    // (11.00+, named by its log; 11.11 CL-10082788 0x1402E10) puts the playlist's override tables over Phoebe's own
    // (PhoebeSpawning_Override_Solo: Phoebe_GamePhaseSkillSet_Override_Solo) and finds each through
    // UAssetManager::GetAssetDataForPath (0x311EE80), so through the asset registry. The client's doesn't list what only
    // the server had, the override was refused ("Unable to override table ...") and Solo's bots played with the default's
    // aggressiveness of 75 % from the first circle instead of Solo's 25 %: most were dead three minutes after the drop
    // (#917). Epic's server had a registry of its own.
    static void RegisterTables();
    // Core's, as the match's assignment arrives (AFortGameModeAthena::OnGivenMatchAssignment; -CoreBotMatch's playlist,
    // with no MatchOptions): the match's average MMR, which InitializeMMRInfos picks the bots' skill bracket with. Epic's
    // server took it from the matchmaking assignment; the client builds Core runs keep only Epic's test override, the
    // cvars Phoebe.OverrideMMR/OverrideMMRValue (12.00 0x18FDCF0 -> 0x18A3150/0x189E110, 12.10 0x...F18AE60), so without
    // them every match fell back to the failsafe (0x...F198890): every bot at the spawning data's own Skill (1400) for the
    // whole match, against the lowest bracket's 1000-1100 rising to 1300 (#1036). Core-Backend sends the match's MMR,
    // its players' rating by the host's Bot skill, as AssignMatch's match.option.averageMMR (🟡 Core's name: no MMR key is left in the
    // client), in matchOptionsV2, the JSON object OnGivenMatchAssignment is given (12.10 0x...F506130 reads its other
    // options with TryGetStringField). Without it (an older backend, -CoreBotMatch) the average is the top of the lowest
    // bracket of the mutator's MMRSpawnSpec, the lobby Epic gave its lowest-MMR players. A value set by anyone else
    // (hotfix, command line) is left alone.
    static void ApplyMatchAverageMMR(const class FJsonObject* MatchOptions);

    // Core's: the build's console variables for the match's average MMR, by whichever name it has them; null without them.
    static class IConsoleVariable* FindOverrideMMRValue(class IConsoleVariable** OutOverrideMMR);
    // Core's: whether this is the mutator SpawnPhoebeMutator placed on a playlist Epic gave no bots (11.00+).
    bool IsForced() const;
    // Core's: whether World's match has such a mutator.
    static bool HasForced(class UWorld* World);
    // Core's: hands the forced mutator (if any) to the game mode's spawning policy manager, as its
    // OnGameplayMutatorRegistered would; a no-op when there is none or it already has it.
    static void RegisterForcedMutatorWith(class AFortAthenaSpawningPolicyManager* PolicyManager);
    // Core's: what a forced mutator of 11.00+ will spawn, or why it spawns nothing, for the log.
    FString DescribeSpawningInfos() const;

    // 11.00 (CL-9603448): the two places Phoebe's warmup pause ends (21.40's UAthenaAIServicePlayerBots names), which 11.00
    // keeps without their game mode part (Finder::ResolvePhoebeWarmupUnpauseLive): OnAllBotsSpawned (slot 0x164), which
    // the server bot manager asks as bots come in and which marks the spawning done once it has every wanted bot, and
    // UnpauseWarmupFailSafe, the FTimerManager callback the spawning update arms in the warmup
    // (Phoebe.UnpauseWarmupFailSafeTime, 60 s). Both restored: the build's body, then the game mode's warmup goes on.
    static void HookWarmupUnpause();
    // 13.00 (CL-13649278): the spawning policy's own spawn (0x1F26AB0) calls OnAllBotsSpawned's slot after each actor, but
    // this class's spawn override (slot 0x1A2, 0x1EB5FB0) spawns a FortAthenaAISpawnerData's bots with
    // UFortServerBotManagerAthena::SpawnAI and returns without it, so only the fail safe ended the warmup's wait and the
    // bots stood still for its 60 s. Epic's server most likely makes the same call after SpawnAI there; the override is
    // intact, so Core makes it for each such bot from the stripped getter its affiliation component asks
    // (UFortServerBotManagerAthena::GetServerBotManagerForAffiliation), the tick after, once SpawnAI is through.
    // The same override drops the UBotELOSpawningInfo it spawns for: the generic path hands the bot to the info's
    // PostActorSpawn, which configures it with the skill of its MMR bracket (PhoebeMMRSpawning), but SpawnAI's bots all kept
    // the 1400 of BP_AISpawnerComp_SkillSet_Phoebe, whatever the match's average MMR. 21.40 gives it to them after the spawn
    // (UAthenaAIServicePlayerBots::OnPlayerBotSpawned -> AFortAthenaAIBotController::OverrideSkill), so this does too.
    void OnBotSpawnedBySpawnAI(AFortAthenaAIBotController* LastPlayerBot);

private:
    // The info the running spawning update spawns for (Core's name): the one it stamped last in NextSpawnTime.
    UBotELOSpawningInfo* GetSpawningInfoBeingSpawned() const;
    static inline TWeakObjectPtr<AFortAthenaMutator_Bots> ForcedMutator;
    static void OnAllBotsSpawnedHK(AFortAthenaMutator_Bots* This);
    static void UnpauseWarmupFailSafeHK(AFortAthenaMutator_Bots* This);
    // 13.40: the spawning update marks the spawning done where it has no bots to spawn (Natives::..._SpawningDoneCalls),
    // which clears the fail safe's timer, so the warmup has to go on from there too: ShouldPauseWarmupTime (0x200F500) asks
    // for the pause only until then. No bots come later, and it runs once: +0x428 ends the update from then on.
    static void SpawningDoneCall(AFortAthenaMutator_Bots* This);
    static inline void (*OnAllBotsSpawnedOG)(AFortAthenaMutator_Bots* This) = nullptr;
};
