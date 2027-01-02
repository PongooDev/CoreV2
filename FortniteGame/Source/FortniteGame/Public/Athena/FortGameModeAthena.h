#pragma once

#include "FortGameModeZone.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "GameplayEffect.h"
#include "Containers/Map.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "UObject/Stack.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

class AController;
class AFortSafeZoneIndicator;
class AActor;
class ABuildingSMActor;
class AFortPlayerController;
class AFortPlayerControllerAthena;
class AFortPlayerState;
class AFortPlayerStateAthena;
class APlayerController;
class AFortTeamInfo;
class UFortAccoladeItemDefinition;
class AFortAthenaMutator_Bots;
class AFortPawn;
class APawn;
class UObject;
struct FDateTime;
struct FFortPlayerDeathReport;
class UDataTable;
class UFortMutatorListComponent;

// A playlist's data tables (from 1.11; Athena_GameMode_C's PlaylistDataTables): the tables whose rows
// ApplyPlaylistDataTables copies over the default ones (AthenaLootTierData_Client, AthenaLootPackages_Client and the rest)
// while the match's playlist is PlaylistId. From 3.0 the entry is only FortAthenaPlaylistClass, an AFortAthenaPlaylistBase
// class whose default object has the PlaylistId and the tables.
struct FAthenaPlaylistDataTableSet
{
    DefineUnrealStruct(FAthenaPlaylistDataTableSet, FortniteGame)
    DefineUProperty(int32_t, PlaylistId)
    DefineUProperty(UDataTable*, LootTierData)
    DefineUProperty(UDataTable*, LootPackages)
    DefineUProperty(UClass*, FortAthenaPlaylistClass)

    static bool HasPlaylistId() { return Member_PlaylistId.IsAvailable(); }
    static bool HasFortAthenaPlaylistClass() { return Member_FortAthenaPlaylistClass.IsAvailable(); }
};

// 6.10 on: whether a team that is out of the match is kicked from spectating (AFortGameModeAthena::ForceKickAfterDeathMode,
// UFortPlaylistAthena's from 7.20).
class EForceKickAfterDeathMode
{
    DefineUnrealEnum(EForceKickAfterDeathMode, FortniteGame)
    DefineUEnumValue(Disabled)
    DefineUEnumValue(KickAll)
    DefineUEnumValue(KickPrivate)
};

// Battle Royale's game mode (from 1.7.2; Athena_GameMode_C on Athena_Terrain). Its flow (warmup, aircraft, safe zones,
// end game) is native; what the shipping exe stripped from it is restored here (Core-Docs Athena-Gameplay-1.7.2.md).
// What AFortGameModeAthena::ClearArea clears: the upright capsule at Location. Epic's struct and member names (21.40);
// the defaults are the callers'.
struct FClearAreaParams
{
    FVector Location;
    float CapsuleHalfHeight = 5000.0f;
    float CapsuleRadius = 256.0f;
    // A building with one of these stays.
    FGameplayTagContainer IgnoreTags;
};
static_assert(offsetof(FClearAreaParams, IgnoreTags) == 0x18);

class AFortGameModeAthena : public AFortGameModeZone
{
    DefineUnrealClass(AFortGameModeAthena, FortniteGame)

public:
    DefineUProperty(int32_t, SafeZonePhase)
    DefineUProperty(AFortSafeZoneIndicator*, SafeZoneIndicator)
    // Seconds a Creative server gives its players as it shuts down.
    DefineOptionalUProperty(int32_t, CreativeModeGracefulShutdownTime)
    static ptrdiff_t SafeZoneIndicatorOffset() { return Member_SafeZoneIndicator.IsAvailable() ? Member_SafeZoneIndicator.GetOffsetChecked() : -1; }
    // Each safe zone's center, picked when the storm starts (index: the phase).
    DefineUProperty(TArray<FVector>, SafeZoneLocations)
    // Whether they are made (the mutators are asked for them first, FortGameModeAthena_InitializeSafeZoneLocations).
    DefineUProperty(bool, bSafeZoneLocationsInitialized)
    static ptrdiff_t SafeZoneLocationsInitializedOffset() { return Member_bSafeZoneLocationsInitialized.IsAvailable() ? Member_bSafeZoneLocationsInitialized.GetOffsetChecked() : -1; }
    // Whether the storm circle is there (the game mode spawned it, SafeZonePhase 0), and whether its phases are held.
    DefineUProperty(bool, bSafeZoneActive)
    DefineUProperty(bool, bSafeZonePaused)
    static bool HasSafeZoneActive() { return Member_bSafeZoneActive.IsAvailable() && Member_bSafeZonePaused.IsAvailable(); }
    // The storm's damage (GE_OutsideSafeZoneDamage_C: infinite, every second the target's MaxHealth times AthenaGameData's
    // Default.SafeZone.Damage at the effect's level, held off while the pawn has Gameplay.InsideSafeZone). The pawn's
    // possession puts it on the pawn's ability system (AFortPlayerPawnAthena::PossessedBy, 6.10 0xC91EA0), and each new
    // circle raises it to SafeZonePhase (StartNewSafeZonePhase, 0xC327B0).
    DefineUProperty(UClass*, GE_OutsideSafeZone)
    static bool HasOutsideSafeZoneEffect() { return Member_GE_OutsideSafeZone.IsAvailable(); }
    // From 4.1: what StartNewSafeZonePhase broadcasts at its end (no parameters; 6.00 0xC386D0), the storm circle's
    // times and next place set for the new SafeZonePhase.
    DefineUProperty(FMulticastScriptDelegate, OnSafeZoneUpdated)
    static bool HasSafeZoneUpdated() { return Member_OnSafeZoneUpdated.IsAvailable(); }
    // Set as the game mode's last mutator registers (12.50 0x1927140), right before it broadcasts OnAllGameplayModifiersRegistered.
    DefineUProperty(bool, bAllGameplayModifiersRegistered)
    static bool HasAllGameplayModifiersRegistered() { return Member_bAllGameplayModifiersRegistered.IsAvailable(); }
    // OnAllGameplayModifiersRegistered (21.40's FNotifyGameplayModifiersRegistered, no parameters) isn't reflected. 12.50 keeps it
    // in the 0x10 between OnSafeZoneUpdated (+0xAA0) and bAllGameplayModifiersRegistered (+0xAC0); null where that gap isn't there.
    FMulticastScriptDelegate* GetOnAllGameplayModifiersRegistered() const
    {
        if (!HasSafeZoneUpdated() || !HasAllGameplayModifiersRegistered())
        {
            return nullptr;
        }
        const int32_t Delegate = Member_OnSafeZoneUpdated.GetOffsetChecked() + static_cast<int32_t>(sizeof(FMulticastScriptDelegate));
        return Member_bAllGameplayModifiersRegistered.GetOffsetChecked() - Delegate == static_cast<int32_t>(sizeof(FMulticastScriptDelegate))
            ? reinterpret_cast<FMulticastScriptDelegate*>(reinterpret_cast<uint8_t*>(const_cast<AFortGameModeAthena*>(this)) + Delegate)
            : nullptr;
    }
    // Up to 4.2; 4.4 reads its playlist's MaxTeamSize instead.
    DefineUProperty(bool, bSquadPlay)
    static bool HasSquadPlay() { return Member_bSquadPlay.IsAvailable(); }
    // Core's: whether the match is a team game (bSquadPlay, else the playlist's MaxTeamSize).
    bool IsSquadPlay(AFortGameStateAthena* GameState);
    // Whether a pawn's death drops nothing (Athena_GameMode_FaceOff sets it; 3.0 to 11.50, maybe earlier).
    DefineUProperty(bool, bNeverSpawnPickupsOnPawnDeath)
    static bool HasNeverSpawnPickupsOnPawnDeath() { return Member_bNeverSpawnPickupsOnPawnDeath.IsAvailable(); }
    // Whether a dead player goes on to spectate (SpectateOnDeath).
    DefineUProperty(bool, bAllowSpectateAfterDeath)
    // 6.10 on (config; the match's options in InitGame, 7.20 0xD0A6C2, and from 7.20 the playlist's own when it sets one,
    // HandleCurrentPlaylistLoaded 0xD0E15B): EForceKickAfterDeathMode, and the seconds a team that is out spectates
    // before its players are kicked (QueueTeamForServerRemoval).
    DefineUProperty(uint8_t, ForceKickAfterDeathMode)
    DefineUProperty(float, ForceKickAfterDeathTime)
    static bool HasForceKickAfterDeath() { return Member_ForceKickAfterDeathMode.IsAvailable() && Member_ForceKickAfterDeathTime.IsAvailable(); }
    // 9.20 and 9.21 (config, 9.20 +0xB92): whether StartAircraftPhase starts the match abandon process (from 9.30
    // UFortRuntimeOptions' bEnableMatchAbandonProcess).
    DefineUProperty(bool, bEnableMatchAbandonProcess)
    // 9.20 on: a player's answer to the match abandon dialog (AFortPlayerControllerAthena::ServerRespondToAbandonMatch),
    // while StartMatchAbandonProcess has their team CanAbandon.
    void RespondToAbandonMatch(AFortPlayerControllerAthena* PlayerController, bool bAbandon);
    // 6.30 (CL-4573096): whether the warmup island hurts. A config bit (DefaultGame.ini sets it true); the game's
    // FinishRestartPlayer (6.30 0xC9F370) turns a warmup pawn's bCanBeDamaged off only while it is false, where earlier
    // builds always did (3.1 0x9B3FD7). A warmup death is no elimination: the player comes back on the island.
    DefineBitfieldUProperty(bAllowDamageInWarmup)
    static bool AllowsDamageInWarmup(const AFortGameModeAthena* GameMode) { return GameMode && Member_bAllowDamageInWarmup.IsAvailable() && GameMode->bAllowDamageInWarmup; }
    // Who PreLogin lets in ("Match is full" at it, 1.9 0x4319F0): the assigned players (OnGivenMatchAssignment,
    // 0x42D2B0).
    DefineUProperty(int32_t, MaxPlayerCount)
    // The warmup's length, and the shorter one it changes to once enough of MaxPlayerCount is in (UpdateWarmupPhase,
    // 1.9 0x43D9A0). Config values; no match option sets them.
    DefineUProperty(float, WarmupCountdownDuration)
    DefineUProperty(float, WarmupEarlyCountdownDuration)
    // Whether the map info's FlightInfos (one aircraft path, or one per team with OpposingAirCraftForEachTeam) are built:
    // OnPlaylistDataLoaded (4.1 0xA2F500) and StartAircraftPhase (0xA3B530) build them (AFortAthenaMapInfo, 0xA2B8F0)
    // only while it is false, and set it. 4.2 builds them only in OnPlaylistDataLoaded (0xA1BE40).
    DefineUProperty(bool, bFlightPathInitialized)
    static bool HasFlightPathInitialized() { return Member_bFlightPathInitialized.IsAvailable(); }
    static ptrdiff_t FlightPathInitializedOffset() { return Member_bFlightPathInitialized.IsAvailable() ? Member_bFlightPathInitialized.GetOffsetChecked() : -1; }
    // Where StartAircraftPhase no longer builds the aircraft paths (4.2): OnPlaylistDataLoaded's build of them, while
    // bFlightPathInitialized is false and the map info is valid for an aircraft (AFortAthenaMapInfo::
    // InitializeFlightPath with the game state). For a match whose playlist never loads (the bots-only test match), and
    // when the match's playlist replaces the world's. True when it built them.
    bool InitializeFlightPath();
    // 1.11 to 3.3; from 3.5 the playlist is a data asset, AFortGameStateAthena's CurrentPlaylistData.
    DefineUStructArrayProperty(FAthenaPlaylistDataTableSet, PlaylistDataTables)
    static bool HasPlaylistDataTables() { return Member_PlaylistDataTables.IsAvailable(); }
    // 13.20+ (TArray<TSoftObjectPtr<UDataTable>>): the GameFeatures plugins' loot tables, which GetLootTierDataTables
    // and GetLootPackageDataTables (14.00 0x1F05560, 0x1F052A0) add to the playlist's.
    DefineUProperty(FScriptArray, GameFeatureLootTierData)
    DefineUProperty(FScriptArray, GameFeatureLootPackageData)
    static bool HasGameFeatureLootData() { return Member_GameFeatureLootTierData.IsAvailable() && Member_GameFeatureLootPackageData.IsAvailable(); }
    // The game's own, then the part for the GameFeatures plugins the client build lacks.
    void ApplyPlaylistDataTables();
    // The players still in the match (AddToAlivePlayers adds them, RemoveFromAlivePlayers takes them off).
    DefineUProperty(TArray<AFortPlayerControllerAthena*>, AlivePlayers)
    static bool HasAlivePlayers() { return Member_AlivePlayers.IsAvailable(); }
    // The same for Epic's bots (reflected from 10.40): AddToAliveBots adds them, RemoveFromAliveBots takes them off.
    DefineUProperty(TArray<class AFortAthenaAIBotController*>, AliveBots)
    static bool HasAliveBots() { return Member_AliveBots.IsAvailable(); }
    // Core's: whether another of the controller's team is among them, on the ground or still in the bus.
    bool HasTeammateInMatch(const AController* Controller);
    // How many of them.
    int32_t CountTeammatesInMatch(const AController* Controller);
    // The alive players on each team (3.2's int32 TeamAlivePlayers[100], index: the team less HumanPvP_Team1), as
    // AddToAlivePlayers and RemoveFromAlivePlayers count them; TeamsLeft follows its teams above 0.
    // From 14.20 (CL-14354056) a TArray<int32> with the same index (AddToAlivePlayers 0x1FE13F0), which InitializeTeams
    // (0x1FFD020) makes as long as the playlist has teams.
    static bool HasTeamAlivePlayers() { return Member_TeamAlivePlayers.IsAvailable() || Member_TeamAlivePlayersArray.IsAvailable(); }
    int32_t GetNumTeamAlivePlayers() const;
    int32_t GetTeamAlivePlayers(int32_t TeamIndex) const;
    // False, and nothing added, for a team the build keeps no count for.
    bool AddTeamAlivePlayers(int32_t TeamIndex, int32_t Count);
private:
    static inline Reflection::FMemberInfo Member_TeamAlivePlayers{ &StaticReflectionOwner, TEXT("TeamAlivePlayers"), sizeof(int32_t), Reflection::EMemberKind::Value };
    static inline Reflection::FMemberInfo Member_TeamAlivePlayersArray{ &StaticReflectionOwner, TEXT("TeamAlivePlayers"), sizeof(TArray<int32_t>), Reflection::EMemberKind::Value };
    int32_t* GetTeamAlivePlayersData() const;
public:
    // 11.00+, with Epic's own bots in a large team game: the game state's TeamXPlayersLeft (the HUD's "yours : theirs") is
    // TeamAlivePlayers. AddToAlivePlayers and RemoveFromAlivePlayers (CL-9603448 0x12CFFC0, 0x12F5DD0) count a player into
    // both, but AddToAliveBots and RemoveFromAliveBots (0x12CFE90, 0x12F5BF0) count a bot only into TeamAlivePlayers,
    // TeamsLeft and PlayerBotsLeft: no large team playlist of 11.00 has bots. Where Epic later counts them wasn't seen (21.40
    // has AFortGameStateAthena::AddTeamXPlayersLeftIfNeeded). Both bodies are intact, so this follows them instead: after a
    // bot's configure and the tick after a bot's death.
    void UpdateTeamXPlayersLeft();
    // 11.00+: the build's own (Natives::AFortGameModeAthena_PlaceBotOnTeam): the bot's controller joins Team, its player
    // state gets SquadId. False where the build's isn't found.
    bool PlaceBotOnTeam(AFortPlayerStateAthena* PlayerState, AFortTeamInfo* Team, uint8_t SquadId);
    // Core's: PlayerState's player has changed teams outside the playlist's own team switching (the SwitchTeam cheat), which
    // leaves SquadId as it was: they join a squad with room on the new team, else one of their own. False when the squad
    // is one of their own although the team has others.
    bool JoinSquadOfNewTeam(AFortPlayerStateAthena* PlayerState);
    // For the log: ", 20 : 20 on the teams", or nothing outside a large team game.
    FString DescribeTeamXPlayersLeft() const;
    // The playlist's (3.2's Teams of 20: teams of several squads), and 50v50's squads. A large
    // team game's new pawns have bTeamMembersAlwaysRelevant (FinishRestartPlayer, 3.2 0x9B6310), unless it is 50v50.
    DefineUProperty(bool, bIsLargeTeamGame)
    DefineUProperty(bool, bFiftyFiftySquadPlay)
    static bool HasLargeTeamGame() { return Member_bIsLargeTeamGame.IsAvailable() && Member_bFiftyFiftySquadPlay.IsAvailable(); }

    static bool HasMaxPlayerCount() { return Member_MaxPlayerCount.IsAvailable(); }
    // AFortGamePvPBase's teams, the players the warmup waits for before its countdown, how long an assignment may take
    // (config) and the match's AI (UAthenaAISettings), which OnGivenMatchAssignment sets.
    DefineUProperty(uint8_t, NumTeams)
    DefineUProperty(int32_t, WarmupRequiredPlayerCount)
    // Gone in 7.20 (CL-4727874), with the failed assignment's handler ("Failed match assignment, restarting session.").
    DefineUProperty(float, FailedMatchAssignmentTimeout)
    static bool HasFailedMatchAssignmentTimeout() { return Member_FailedMatchAssignmentTimeout.IsAvailable(); }
    // Config: HandleMatchHasStarted (11.00 CL-9603448 slot 0x107, 0x12E51C0) arms OnCheckForOrphanedServer after it when
    // the match starts with no players and it is above 0; the check then ends the match ("Server detected to have been
    // orphaned").
    DefineUProperty(float, OrphanedServerCheckTime)
    // Config (true in 13.00's DefaultGame.ini; 13.20 +0xB78): a server collects no garbage during a match.
    // GCSettingsOverrideList turns it round per playlist when the playlist loads (13.20 0x1DC96B4), EndPlay turns it back.
    DefineOptionalUProperty(bool, bDisableGCOnServerDuringMatch)
    DefineUProperty(UObject*, AISettings)
    static bool HasAISettings() { return Member_AISettings.IsAvailable(); }
    static ptrdiff_t AISettingsOffset() { return HasAISettings() ? Member_AISettings.GetOffsetChecked() : -1; }

    // 21.40's name (5.21 CL-4288479 0xBD80F0): the match's AI settings, the playlist's AISettings (a UAthenaAISettings;
    // 6.20's Deimos playlists, the Fortnitemares Cube Monsters, have Athena_AI_Settings), which OnGivenMatchAssignment
    // gives the game mode with the playlist. 5.30 strips it with that part of OnGivenMatchAssignment
    // (AFortGameStateAthena::SetCurrentPlaylistId's steps, Core's restoration).
    void OverrideAISettings(UObject& NewAISettings);

    // The matchmaking service's assignment of a match to the server (the game session's delegate, on its vtable slot):
    // AFortGameMode's (the match options), then the game state's playlist, the match's player count and its warmup's
    // required players. 5.30 strips it (Core's restoration; 5.21 0xBD59E0 is the game's own).
    void OnGivenMatchAssignment(bool bSuccess, const void* MatchOptions);
    // How long an ended match waits before its players go to the lobby (HandleMatchHasEnded 0x42A205C starts the timer of
    // OnEndGameKickPlayers 0x42A99D4, GetEndGameKickPlayersDelay 0x429C81C its time, 16.00), where they may ready up for the next from
    // the end screen (in-game matchmaking, in 7.40 already). By 14.20 two delays, with and without it.
    DefineOptionalUProperty(float, EndGameKickPlayersDelay)
    DefineOptionalUProperty(float, EndGameKickPlayersDelay_IGMM)
    // The delay with in-game matchmaking, 0 in a build without it.
    float GetInGameMatchmakingKickDelay() const;
    static bool HasInGameMatchmaking();
    // Core's: the match is over, so the backend may send those who queue from its end screen to this server's next session before the
    // server has restarted (Core-Backend, matchmaking/service.js handOver). Once it agrees, connections wait until that session's match is
    // assigned and its playlist is in (UWorld::bHoldConnections), where the world would turn them away. Epic's players got another server.
    void HoldNextMatchPlayers();
    void LetNextMatchPlayersIn(bool bPlaylistLoaded);

    // The most players a match here can have (the playlist's teams x their size; 0 when unknown), and the players
    // connected now (from their login on). Battle Royale's player bots fill the difference (FCoreAthenaBotManager).
    int32_t GetMatchCapacity();
    int32_t GetNumConnectedPlayers();
    // The playlist's team size and number of teams (the reservation beacon's NumPlayersPerTeam and NumTeams; 0 without one).
    int32_t GetPlayersPerTeam();
    int32_t GetNumTeams();
    // The players the match has places for, by team: each reservation's players (the reservation beacon's, the assigned
    // parties' and the late ones Core reserved) with their EFortTeam (HumanPvP_Team1 for beacon team 0) and account id,
    // those still loading in included. Empty without a beacon.
    TArray<TPair<uint8_t, FString>> GetTeamReservations();
    static bool HasWarmupLength() { return Member_WarmupCountdownDuration.IsAvailable() && Member_WarmupEarlyCountdownDuration.IsAvailable(); }

    // Where a Battle Royale server starts: the Battle Royale zone theme's map and playlist
    // ("/Game/Athena/Maps/Athena_Terrain?playlistId=2" on 1.7.2), or empty when the build has none.
    static FString DefaultMatchURL();

    // The world's game mode when it is Battle Royale's, else null (Save the World and the builds before Battle Royale).
    static AFortGameModeAthena* GetCurrent(const UObject* WorldContextObject);

    // A dedicated server's Battle Royale session is AFortGameSessionDedicatedAthena from 5.0, the session that registers
    // with the matchmaking service; before 5.0 AFortGameMode's (AFortGameSessionDedicated) does.
    TSubclassOf<AGameSession> GetGameSessionClass() const;

    // Server: AFortGameSessionDedicated::CheckForPossibleIdleRestart asks (after a hotfix, a data asset update or a graceful
    // shutdown request) before it restarts a session that hasn't started and has nobody in its zone.
    bool ShouldWaitToRestart() const;

    // The loot tier group Battle Royale rolls in place of a container's or building's own (None: no loot).
    FName RedirectLootTierGroup(FName TierGroup);

    // Adds the match's playlist tag (Athena.Playlist.Solo, Duo, Squad or FiftyFifty, with its parents) to Tags unless
    // it is there, and says whether it added it.
    bool AddPlaylistContextTag(FGameplayTagContainer& Tags);

    APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot);
    // AGameMode's override (11.00 strips it, Finder::StrippedAthenaReadyToStartMatchIndex): the match starts once the world
    // is ready, the playlist's data and additional levels are in, no island is loading and WarmupRequiredPlayerCount
    // players are ready.
    bool ReadyToStartMatch_Implementation();

    // The mutators that change the game mode's answers (from 5.21), spawned by the playlist's modifiers: the game mode
    // hears of each as a mutator observer (it registers in InitGameState, 6.02 0xBCF6F0; 0xBD3470 adds the mutator) and
    // its own code walks the list for each answer (Tick, PlayerCanRestart, FinishRestartPlayer, IsRespawningAllowed).
    DefineUProperty(TArray<UObject*>, GameplayMutators)
    static ptrdiff_t GameplayMutatorsOffset() { return Member_GameplayMutators.IsAvailable() ? Member_GameplayMutators.GetOffsetChecked() : -1; }
    // 7.20 (CL-4727874) has no GameplayMutators: the game mode's mutators are in its mutator list component (a default
    // subobject, UFortMutatorListComponent::Mutators). GetGameplayMutatorList is whichever of the two lists the build
    // has (null with neither).
    DefineUProperty(UFortMutatorListComponent*, MutatorListComponent)
    static bool HasMutatorListComponent() { return Member_MutatorListComponent.IsAvailable(); }
    TArray<UObject*>* GetGameplayMutatorList() const;
    // Whether a mutator of the game mode has the place of a team that just went out wait for the match's end
    // (AFortAthenaMutator::FortGameModeAthena_ShouldDeferPlayerTeamPlacementOnPawnDied). The name is Core's.
    bool ShouldDeferPlayerTeamPlacementOnPawnDied(AController* Controller) const;
    // The game state's phase is EndGame or later. The name is Core's.
    bool IsInEndGamePhase() const;
    // Core's, for the modes whose end is stripped (Payload, Knockout): the winners take place 1 and every other team still
    // without one place 2, as the build's own modes do with StartEndGamePhaseTeam and GrantLossToAllRemainingTeams, then
    // the end game phase starts. Nothing in a match that has ended (StartEndGamePhase has no guard and would replace the
    // winner). No winners: nobody wins. False when the match didn't end here.
    bool EndMatchForTeams(const TArray<uint8_t>& WinningTeams);
    // Core's: Placement for each team with a player still here and no place yet. A team whose players all left alive gets none.
    void PlaceRemainingTeams(int32_t Placement);
    // RemoveFromAlivePlayers' own first question (12.50+; 21.40 0x148FD7850, 12.61 0xFFFF80099A97DA70): unless the cause
    // is Banhammer, RemovedFromGame, LoggedOut, TeamSwitchSuicide or WonMatch, the game mode's mutators, active or not,
    // the first 2 answer (AFortAthenaMutator::FortGameModeAthena_ShouldRemoveFromAlivePlayers); true by default and on
    // builds without the question. The name is Core's: Epic's is inline.
    bool ShouldRemoveFromAlivePlayers(uint8_t DeathCause) const;
    // The game mode's call from AFortPlayerControllerAthena::PawnPendingDestroy (21.40 0x149114940 -> 0x148FAFFA0; 12.61
    // 0xFFFF80099AA0A35A), for a player still marked alive whose pawn goes in the safe zones phase without a respawn: they
    // leave the alive players. Stripped by 9.41 (the shared empty function); 9.00 makes the call inside it itself, so
    // there the finder finds nothing. Its other caller, AFortPlayerControllerAthena::FixupInvalidRespawnStats (21.40
    // 0x1490F39C0, 12.61 0xFFFF80099A9FC2BC; 9.41 to 12.61), is redirected here too (AFortPlayerControllerAthena::
    // HookVTables): a player without a pawn whose respawn the invalidation watcher finds no longer allowed, or who still
    // waits on one at EndGame (HandleGamePhaseChanged).
    void CleanupLatePlayerRespawnAttempt(AFortPlayerControllerAthena* PC);
    static void CleanupLatePlayerRespawnAttemptCall(AFortGameModeAthena* GameMode, AFortPlayerControllerAthena* PC);
    // 16.00 on: EndGamePhaseShared's revive of the winners who are down, where the build has no trace of it left.
    static void HookEndGamePhaseSharedCalls();
    // Core's: the player's team is out and nobody can bring them back: each member's medals, before EndGame reaches their
    // client and it makes its end-of-match screen (UFortPlayerControllerAthenaXPComponent::SendEndOfMatchMedals).
    void SendTeamEndOfMatchMedals(const class AFortPlayerStateAthena* PlayerState);
    // Core's: the match was decided in this very tick, so what decided it may still be under way (IsXPGamePhase). A pawn's
    // way out (15.10 0x219E230) first has the controller's OnPawnDied (slot 0x2A3), whose RemoveFromAlivePlayers ends the
    // match and sets EndGame at once (0x20BC2B0, 0x20CAA00), and only then HandleDeath (slot 0x159), which sends DownOrElim
    // and, through AFortPawn's (0x2B6FDF0), the game mode's Killed: the eliminator's and the assists' events.
    bool IsMatchEndUnderWay() const;

    // The player bot manager (8.20+, a UFortServerBotManagerAthena), which AFortAthenaMutator_Bots' BeginPlay has the game
    // mode make (CreateServerBotManager).
    DefineUProperty(UObject*, ServerBotManager)
    UFortServerBotManagerAthena* GetServerBotManager() const { return Member_ServerBotManager.IsAvailable() ? static_cast<UFortServerBotManagerAthena*>(static_cast<UObject*>(ServerBotManager)) : nullptr; }
    static bool HasServerBotManager() { return Member_ServerBotManager.IsAvailable(); }
    static int32_t ServerBotManagerOffset() { return Member_ServerBotManager.GetOffsetChecked(); }
    // 11.31+ (CL-10800459 +0x1018): the manager's class, which earlier builds kept on AFortAthenaMutator_Bots.
    DefineOptionalUProperty(UClass*, ServerBotManagerClass)
    static bool HasServerBotManagerClass() { return Member_ServerBotManagerClass.IsAvailable(); }
    // Stripped (8.30, 10.40): AFortAthenaMutator_Bots::BeginPlay calls it with its ServerBotManagerClass and itself
    // (10.40 CL-9380822 0x12C58E3, a call to the shared empty function), then reads ServerBotManager. The name is Core's:
    // the manager's class is gone by 21.40 and the build keeps no name for the call.
    // 11.30 (CL-10708866): BeginPlay calls it with the class only and takes the manager back, its body cut to "return
    // ServerBotManager"; BeginPlay then hands itself to the manager (SetBotMutator, intact there), so InBotMutator is null.
    UObject* CreateServerBotManager(UClass* InServerBotManagerClass, AFortAthenaMutator_Bots* InBotMutator);
    // The manager itself, into ServerBotManager, with nothing started (Core's name). Null where it can't be made.
    UFortServerBotManagerAthena* NewServerBotManager(UClass* InServerBotManagerClass);
    // Builds with the Marauders (13.00+), as the match's playlist is about to load: the manager exists before the
    // playlist's modifiers spawn, and CreateServerBotManager starts it once the playlist's bots mutator is known. Waiting
    // until then.
    void CreateServerBotManagerForPlaylist();
    bool IsServerBotManagerWaitingForPlaylist() const;
    // 11.00 (CL-9603448): the actor that ticks the spawning policies (Phoebe's spawning). Epic's server spawns it into
    // SpawningPolicyManager; 11.00's client build has no writer of the member but the constructor, so nothing spawns it
    // and no bot ever spawns. Core spawns it with the server bot manager, in 21.40's CreateSpawningPolicyManager
    // (0x148FB1540, private there and empty).
    DefineUProperty(UObject*, SpawningPolicyManager)
    UObject* GetSpawningPolicyManager() const { return Member_SpawningPolicyManager.IsAvailable() ? static_cast<UObject*>(SpawningPolicyManager) : nullptr; }
    void CreateSpawningPolicyManager();
    // AFortGameModeAthena::HandleMatchHasStarted (11.00 0x12E51C0) asks the mutators' ShouldPauseWarmupTime once and keeps
    // the answer in an unreflected bit (+0xCA0 & 2) that holds UpdateWarmupPhase; Phoebe's mutator pauses until its bots
    // are in. Nothing in 11.00 clears it: the bots mutator's OnAllBotsSpawned and UnpauseWarmupFailSafe lost that part
    // (21.40 has UAthenaAIServicePlayerBots::UnpauseWarmupFailSafe). Clears the bit (Finder::GameModePauseWarmupBit).
    void UnPauseWarmup();
    static void CreateServerBotManagerCall(AFortGameModeAthena* GameMode, UClass* InServerBotManagerClass, AFortAthenaMutator_Bots* InBotMutator);
    static UObject* CreateServerBotManagerReturnCall(AFortGameModeAthena* GameMode, UClass* InServerBotManagerClass);

    // Makes room for what a mode puts down: the buildings in Area die, one every 0.05 s, but Keep and what was put down before
    // it while the clearing goes on. 9.00's own (CL-6337466 0x100EEF0, its timer's 0x100FA80), stripped by 10.40, where Disco
    // Domination's dance floors came down inside the trees and houses of their spot. The name is the one it traces with.
    void ClearArea(const FClearAreaParams& Area, AActor* Keep);
    static void ClearAreaCall(AFortGameModeAthena* GameMode, const FClearAreaParams& Area, AActor* Keep);

    // 4.2 0xA19780: whether the match's playlist brings its players back after they die (EAthenaRespawnType), and with
    // InfiniteRespawnExceptStorm not one the storm killed (PlayerState's DeathInfo). The pawn's death handler (4.2
    // AFortPlayerPawnAthena 0xA81B50, after its controller's) then has the controller's RespawnPlayerAfterDeath run once
    // the death penalty's respawn countdown is over, and ChoosePlayerStart (0xA0AE70) and PlayerCanRestart (0xA1E6F0)
    // let it restart in the safe zones phase. False before 3.5.
    // From 6.00 it is the build's own virtual (6.02 0xBD08A0, 6.00 0xFFFF80091AE35CC0, slot 0x135), the one the pawn's
    // death handler asks (6.02 AFortPlayerPawnAthena 0xC486D0): the game mode's mutators answer first (Disco
    // Domination's while the storm is no further than its last respawn circle, AFortAthenaMutator_Disco 0xC78130;
    // AFortAthenaMutator_Barrier's by team), then the game state's bAllowRespawning (6.00: the game mode's own flag,
    // unreflected), then the playlist's RespawnType as before. The build's own storm rule is the stored death's location
    // against the safe zone, for a death stored as the game stores one (DeathInfo.bInitialized,
    // AFortPlayerStateAthena::SetDeathInfo), and a death stored so goes by it alone; Core's reading of the death cause
    // stands in only before 6.00 and for a death not stored that way.
    bool IsRespawningAllowed(AFortPlayerState* PlayerState);
    // Whether PlayerState's pawn is knocked down before it is out, as the game mode decides it for a player's pawn
    // (21.40's GetDBNOEnabled is the mode's own answer; 6.31's, 0xC9B300, takes the player, which AFortPlayerPawnAthena's
    // knock asks). The build's own where Finder::ResolveDBNOEnabledLive found it. Elsewhere Core reads the playlist's
    // DBNOType the same way: Off is no, NotWhenRespawning is no while IsRespawningAllowed says yes. Core's player bots ask
    // it before they go down (6.31's Team Rumble: NotWhenRespawning, so nobody is knocked).
    bool GetDBNOEnabled(AFortPlayerState* PlayerState);
    // How far over DeathLocation, where they died, a respawning player (or player bot) starts skydiving: the match's
    // playlist's RespawnHeight where the playlist has one (from 5.41) and it comes to more than 1000, else
    // DefaultRespawnHeight. Before 5.41 the playlist has only RespawnLocation Air, and the player comes back as high as
    // the bus flies (the map info's GetAircraftFlightHeight), where that is more than 1000 over DeathLocation, else
    // DefaultRespawnHeight. 21.40's is AFortGameMode's virtual GetRespawnHeight(AFortPlayerState*, const UFortPlaylist*);
    // Core's takes DeathLocation instead, which the pre-5.41 rule needs, and the builds' own reader went with the
    // stripped server code.
    float GetRespawnHeight(const FVector& DeathLocation);
    // TeleportToSkyDive's height above a spot (AFortPlayerPawnAthena 4.2 0xA98690: 10000 for any height up to 1000).
    static constexpr float DefaultRespawnHeight = 10000.0f;

    // Battle Royale's changes to a dead player's death report, after AFortPlayerControllerZone::PrepareDeathReport
    // filled it (AFortPlayerControllerAthena's override calls it; 1.9.1 and 1.10 strip it).
    void ModifyDeathReport(APlayerController* Player, FFortPlayerDeathReport& DeathReport);

    // Every player still in the match outlived the one who is out (a player, or a player bot, CoreV2 #233): an
    // EFortQuestObjectiveStatEvent::AthenaOutlive event for each, as 1.8's game mode sends one per death (0x599DA0).
    void SendOutliveStatEvents(AFortPawn* DeadPawn);
    // Core's: every player still in the match hears that the count of players left changed (a PlacementUpdate event:
    // 11.00's Survivor medals), after a player or player bot is out.
    void SendPlacementUpdateStatEvents();
    // A tournament's match (9.20 on): asks Core-Backend for the event window the player who logs in plays for, and tells
    // their client (AFortPlayerStateAthena::ClientNotifyMatchEntered).
    void NotifyMatchEntered(AFortPlayerController* Player, const FString& AccountId);
    // Core's late joining, from Core's AFortGameModeZone::Login before the game's: a joining late player's reservation
    // is made again if the beacon dropped it, and the late players are looked at on the next tick, after PostLogin.
    void UpdateLatePlayersOnLogin();
    // Tells each tournament player the placement tiers their team has reached since the last call (10.30 on).
    void ReportTournamentPlacement();
    // Core's: a player's match is over (their team has a place): their AthenaRank event (11.00's Medal_FirstMatchOfTheDay),
    // flushed; the backend counts the placement challenges from the results (IsCountedFromResults holds them back).
    void SendRankStatEvent(AFortPlayerControllerAthena* Controller);
    // Core's: the source tags the player dies with, for a placement that is only known later (their team plays on).
    void NoteDeathSourceTags(AFortPlayerControllerAthena* Controller, AFortPlayerStateAthena* PlayerState, AFortPawn* DeadPawn);
    // Core's: the player's match ended while they were in it (UFortPlayerControllerAthenaXPComponent::SendEndOfMatchQuests),
    // so its report goes out even if they leave before their team has a place. bOut false: they are back in it (rebooted).
    // 11.00+.
    void NotePlayerOut(AFortPlayerControllerAthena* Controller, bool bOut = true);
    // Core's: the game session and match, as every report names them (",\"sessionId\":...", for the end of a JSON object):
    // the backend tells by them another server's or an earlier match's reports of the same player.
    static FString MatchSourceJson();
    // Core's: what else a player's match gives their profiles (its catches, its challenge progress), kept as the match's
    // results are and sent again until the backend has it. SendPlayerProgress sends it; KeepPlayerProgress takes over what
    // the game sent at Sent and got no answer to, and is false for a backend that would count it twice.
    static void SendPlayerProgress(const FString& What, const FString& Url, const FString& Body);
    static bool KeepPlayerProgress(const FString& What, const FString& Url, const FString& Body, const FDateTime& Sent);
    // Core's: each minute of the match, every player still in it gets a TimeElapsed event (11.00's AccoladeId_054_Playtime,
    // "Survival Time"), from a looping world timer started as the bus leaves.
    void SendTimeElapsedStatEvents();
    // A player's Creative match is over as they leave the server: their EFortQuestObjectiveStatEvent::AthenaRank event
    // (complete_athena_creative_mode, "Start or join a Creative server", CoreV2 #676, #696), sent as their pawn dies
    // leaving the game, while they are still registered.
    void SendCreativeRankStatEvent(AFortPlayerControllerAthena* Controller);
    // Core's: an XP event a player earned in Creative goes to the backend as it is earned (the playtime medals).
    void ReportCreativeXP(AFortPlayerControllerAthena* Controller, UFortAccoladeItemDefinition* Definition, const FString& TemplateId, int32_t Xp, int32_t RestedXp);
    // Core's: a death on the warmup island where it hurts (bAllowDamageInWarmup), kept out of the match's results (#452).
    void NoteWarmupDeath(AFortPlayerStateAthena* PlayerState);
    // Core's: a death the playlist brings the player back from (Team Rumble, Playground), or that of the pawn a player who
    // left the match has left standing. It isn't the player's
    // elimination out of the match in the match's results. When KillerPlayerState (a player of another team) did it, it
    // is one more of their kills.
    void NoteRespawnDeath(AFortPlayerStateAthena* PlayerState, AFortPlayerStateAthena* KillerPlayerState);
    // Core's: a player still in the match dies. An elimination the match's results have of an earlier life (they were
    // rebooted, or the mode kept them in) stays its eliminator's, and this death's eliminator can be told.
    void NoteEliminatedAgain(AFortPlayerStateAthena* PlayerState);
    // Core's: KillerPlayerState (a player of another team) eliminated a player out of the match. Before 9.00 the death info
    // has only the finisher, who need not be the one the elimination counts for.
    void NoteEliminatedBy(AFortPlayerStateAthena* PlayerState, AFortPlayerStateAthena* KillerPlayerState);
    // 21.40's AFortGameModeAthena::QueueTeamForServerRemoval (server code: no build has the body; 7.20 keeps its three
    // log lines, 0x3CDEAB0, 0x3CDED10, 0x3CDEE00). A team that is out of the match: with ForceKickAfterDeathMode KickAll
    // (7.20's tournament playlists to 14.00's Arena ones, 60 s) each of its players is kicked from spectating
    // ForceKickAfterDeathTime seconds later. Team is an EFortTeam.
    void QueueTeamForServerRemoval(uint8_t Team);
    // How long after an elimination the killer's next one still adds to their KillStreak (11.00; the constructor's 4.5 s,
    // CL-9562734 0x12C97EA, no curve: Athena_GameMode doesn't set it).
    DefineUStructProperty(FScalableFloat, KillStreakTime)
    static bool HasKillStreakTime() { return Member_KillStreakTime.IsAvailable(); }

    // Removes the placed chests and ammo boxes this match doesn't keep, from the map info's spawn percents (#205): once the
    // bus is under way on builds whose playlists bring their own game data (from 1.11, #238), at once before them. From
    // 7.20 the map's placed vehicles too (ShouldSpawnVehiclePostPlaylistLoad, #498).
    void ApplyContainerSpawnPercents();

    // Whether a vehicle of VehicleClass spawns in this match (from 7.20; the build's own, intact: 7.20 0xD19C10). It
    // looks VehicleClass up in the game state's map info's VehicleClassDetails (exactly that class) and rolls between
    // its VehicleMinSpawnPercent and VehicleMaxSpawnPercent (AthenaGameData's Default.<Vehicle>.Min/MaxSpawnPercent rows,
    // which a playlist's own game data replaces); a class with no entry, or no map info, doesn't spawn. Its caller went
    // with the stripped server code. True where the build has no such function.
    DefineUFunction(ShouldSpawnVehiclePostPlaylistLoad)
    static bool HasShouldSpawnVehiclePostPlaylistLoad() { return FindStaticFunction_ShouldSpawnVehiclePostPlaylistLoad() != nullptr; }
    bool ShouldSpawnVehiclePostPlaylistLoad(UClass* VehicleClass);
    // Its 7.30 name (7.30 0xD2FB60, 8.51 0xFB3D90, intact): the same check, but true while the game state's
    // bPlaylistDataIsLoaded is false. The map's placed vehicle spawners (Athena_VehicleSpawner_C::SpawnVehicle) call it
    // before they spawn, and the ones waiting on OnMapInfoInitialized call it while that gate is still open (#648).
    // 9.40 (CL-7315705) drops the UFunction with its body (server code); there Core's copy of 9.30's runs
    // (AFortAthenaVehicleSpawner::HasNativeSpawnVehicle). Elsewhere true where the build has no such function.
    DefineUFunction(ShouldSpawnVehicle)
    static bool HasShouldSpawnVehicle() { return FindStaticFunction_ShouldSpawnVehicle() != nullptr; }
    bool ShouldSpawnVehicle(UClass* VehicleClass);
    // The build's own, intact (12.50 exec 0x28AA400, body 0x1923770): from the warmup it starts the aircraft phase
    // without an aircraft, from the aircraft phase it destroys the aircrafts; then the safe zones start
    // (StartSafeZonesPhase 0x1925240) and every controller without a pawn that PlayerCanRestart then allows is restarted. The mutators of
    // the modes without a bus call it (AFortAthenaMutator_Infiltration::OnGamePhaseChanged 0x1AD6300, at Aircraft).
    DefineUFunction(JumpToSafeZonePhase)
    static bool HasJumpToSafeZonePhase() { return FindStaticFunction_JumpToSafeZonePhase() != nullptr; }
    void JumpToSafeZonePhase();
    // The class a spawner of DefaultVehicleClass spawns in this match: the playlist's override (the vehicle swap
    // mutator's), or null for none. Intact; the spawners' Blueprint calls it.
    DefineUFunction(GetVehicleClassOverride)
    TSubclassOf<AActor> GetVehicleClassOverride(TSubclassOf<AActor> DefaultVehicleClass) const;
    // What AFortGameStateAthena::InitializeMapInfo broadcasts at its end (8.51 0xFE3870 -> 0xF9E020, 9.40 0x1190DE0 ->
    // 0x1142050, which then sets bMapInfoInitialized); the placed vehicle spawners bind SpawnVehicle to it at BeginPlay.
    DefineUProperty(FMulticastScriptDelegate, OnMapInfoInitialized)
    DefineUProperty(bool, bMapInfoInitialized)
    static bool HasMapInfoInitialized() { return Member_OnMapInfoInitialized.IsAvailable(); }

    // Epic's (21.40 0x148FEA890, protected there; stripped from 12.x, whose ApplyPlaylistDataTables has no caller and
    // no loot update after it): once the playlist's tables are applied, each of the world's BGA consumable spawners
    // (ABGAConsumableSpawner, from 4.0's Hop Rocks, #278) rolls and places its building gameplay actors
    // (AthenaPostApplyPlaylistDataTables), then the map info rolls the placed vending machines' rarities and what they
    // sell (AFortAthenaMapInfo::UpdateVendingMachines, from 3.5, #257). The machines want the match's playlist's tables:
    // where the world still has the map URL's, they wait for the game state's playlist (HandleCurrentPlaylistLoaded,
    // #291) or the bus. Builds without spawners or machines skip that part.
    void UpdateLootForBuildingContainers();

    // Binds the match's events Core works from (FinishWorldInitialization, once the game state is there): the game
    // state's GamePhaseChanged (HandleGamePhaseChanged) and, from 4.4, its OnCurrentPlaylistLoaded
    // (HandleCurrentPlaylistLoaded). Each player's pawn and player state are bound as the player gets a pawn
    // (OnPlayerPossessedPawn).
    void BindMatchEvents();

    // The game state's GamePhaseChanged (from 1.7.2; AFortGameStateAthena::OnRep_GamePhase broadcasts it, and the server's
    // SetGamePhase calls that on each change: 1.8.1 0x4251A0, 3.2 0x9BD5B0, 5.40 0xBEDB40): the phase-driven work, the
    // tick after (outside the game mode's StartWarmupPhase or StartAircraftPhase). When the bus is under way the chests' and ammo boxes' spawn percents (ApplyContainerSpawnPercents) and the Supply
    // Llamas (AFortAthenaMapInfo::SpawnLlamas, from 3.3, #243), whose call went with the stripped server code, and the
    // vending machines still waiting for the match's playlist; the warmup's report, room and length (StartWarmupReports);
    // and the match's results (StartMatchResults).
    void HandleGamePhaseChanged();

    // The game state's GamePhaseStepChanged (from 3.0), which its Tick broadcasts on the server too each time the step
    // it works out changes, and the game mode's OnSafeZoneUpdated (from 4.1), which StartNewSafeZonePhase broadcasts:
    // the server's log says what the timer under the minimap has to work from then (ReportGamePhaseStep; CoreV2 #412).
    void HandleGamePhaseStepChanged();
    void HandleSafeZoneUpdated();

    // From 4.4: the game state's OnCurrentPlaylistLoaded, which AFortGameStateAthena::OnPlaylistDataLoadCompleted
    // (5.40 0xBF32A0, "Server AND Client") broadcasts after the game mode's OnPlaylistDataLoaded. Once the match's
    // assignment gives the world another playlist, applies that playlist's tables (from 3.5 with the default loot rows
    // of the tier groups and packages they have none of, #292) and, when its loot tables are other ones, rolls the
    // world's loot again, as long as the match hasn't left its warmup. PlaylistContextTags, the broadcast's own
    // parameter (null where the build's signature has none), become the quest events' context (SetPlaylistContextTags).
    void HandleCurrentPlaylistLoaded(const FGameplayTagContainer* PlaylistContextTags);

    // The match's playlist's context tags (AFortGameStateAthena::GetAthenaPlaylistContextTags) in the game mode's
    // GameContextTags, in place of the previous playlist's: the context every quest stat event of the match carries.
    void SetPlaylistContextTags(const FGameplayTagContainer& PlaylistContextTags);

    // A pawn of the match died (AFortPawn::OnDied, which the pawn's death broadcasts on the server; Epic's own
    // AFortTeamInfo::AddSpottedActor binds it too): its team may be out, and the game may have moved its player to
    // another team. Looked at the tick after, once the death handler has given the places.
    void HandlePawnDied();

    // AGameModeBase's event for a player leaving (Logout), before the game's own Logout takes one still in the match out of
    // it: their team's place if they were its last, their result, and the win check kept from running over the bots.
    void K2_OnLogout(AController* ExitingController);

    // The Logout that K2_OnLogout prepared kills the leaver's pawn instead of just taking them out: OnPawnDied does it all.
    void NoteKilledLeaving(AFortPlayerControllerAthena* Controller);
    // Core's: one of the build's player bots is out of the match. With it its team, once none of its players or bots is
    // left: its players, out before the bot, get the team's place now.
    void OnTeamBotOut(class AFortAthenaAIBotController* Bot, AFortPlayerStateAthena* BotState);
    // Core's: RemoveFromAliveBots for a dead bot with who finished it, where the build's own passes the win check none.
    void RemoveFromAliveBotsWithFinisher(class AFortAthenaAIBotController* BotController, APawn* FinisherPawn);

    // The builds that keep the pawn-death handler (up to 1.9), from the stripped call it makes before it takes the player
    // out of the match: the win check over Core's bots that OnPawnDied does on the later ones.
    void PrepareAlivePlayerRemoval(AFortPlayerControllerAthena* Player);

    // That player's controller is destroyed (AActor::OnDestroyed), Logout done.
    void HandlePlayerDestroyed(AActor* DestroyedActor);

    // A player's player state is going away (AActor::OnDestroyed: APlayerState::Destroyed, after the game mode's Logout
    // has taken the player out of the match): the player's place, kills and time alive as they leave.
    void HandlePlayerStateDestroyed(AActor* DestroyedActor);

    // A player's pawn is destroyed (AActor::OnDestroyed, which AActor::Destroyed broadcasts): a dead one's name and
    // address go to the log, beside the address of each pawn a respawn spawns, so that a log shows whether a new pawn
    // took a dead pawn's address (#411: the replication graph keeps each connection's per-actor info by the actor's
    // address, a dead pawn's with its tear-off flag).
    void HandlePawnDestroyed(AActor* DestroyedActor);

    // AFortPlayerController::Possess on the server: the player's pawn and player state tell the match when the pawn dies
    // or is destroyed and when the player leaves, and a player the game moved to another team comes back in its squad.
    void OnPlayerPossessedPawn(AFortPlayerController* Player, APawn* Pawn);

    // Asks the mutators around the pawn, its island game's first, for the effect they give it (15.10's
    // FortGameModeAthena_TryToApplyGameplayEffect, which no code of the build calls and 21.40's names no caller of). Best
    // guess: for each pawn a restarted player gets (OnPlayerPossessedPawn), and as an island game's start, which in Core
    // moves the same pawn, puts its players at their starts. An effect the player still has isn't given twice: it is on the
    // player state's ability system, which outlives the pawn.
    void TryToApplyGameplayEffect(AFortPlayerPawn* Pawn);

    // Reports each player's place, kills and time alive to Core-Backend once their team is out of the match or has won,
    // for Battle Royale's stats (Core-Backend #59): looked at when a pawn of the match dies, a player leaves and the game
    // phase changes.
    void StartMatchResults();

    // Keeps the warmup at the admin panel's length and, with late joining on, takes more players during it
    // (Core-Backend #122): reports to the backend from the world's start, again each time it answers and at each phase
    // change, until the bus has left.
    void StartWarmupReports();

    // Has the server and its players fetch the event calendar again (AFortGameState::Client_RefreshEventCalendar) as soon
    // as the admin panel changes it (Core-Backend's calendar revision), so that a running match sees an admin's event
    // change (4.5's rocket launch) at once, not at the calendar's cacheExpire. Asks again a while after each answer.
    // Builds without the function do nothing.
    void AskEventCalendarRevision();

    // The game's own ApplyPlaylistDataTables (from 1.11), once per game mode, before the world's first loot roll: it
    // restores the default loot tables and copies the playlist's over them (the playlist the map URL gave, until the
    // match is assigned). Builds without it keep their tables.
    void ApplyPlaylistDataTablesOnce();
    // True when this game mode's world rolls from its playlist's tables (ApplyPlaylistDataTablesOnce took them), and the
    // match's playlist will be applied once it is in (HandleCurrentPlaylistLoaded, or the bus as the last moment).
    bool RollsFromPlaylistDataTables() const;

    static void HookVTables();
    static void HookCallSites();
    // 16.00 (CL-15685441), only where AFortSafeZoneIndicator::bPhaseTimesMissing: what lost the indicator's setters with the empty
    // function, Exec's SKIPSHRINKSAFEZONE and STARTSHRINKSAFEZONE and GracefulShutdownInitiated's shrink.
    static void HookSafeZoneCommands();
    static void HookBuildingVTables();
    // Restores OnGivenMatchAssignment in the Battle Royale game modes whose slot is the shared empty function (5.30).
    static void HookMatchAssignmentVTables();

private:
    // Core's natives the game's Blueprint delegates call (UClass::AddNativeFunction at boot, with each delegate's
    // signature): GamePhaseChanged, OnCurrentPlaylistLoaded, a pawn's OnDied and OnDestroyed and a player state's
    // OnDestroyed, all bound to the game mode. None where the build has no such delegate or Core can't add a native.
    static void AddDelegateHandlers();
    DECLARE_FUNCTION(execHandleGamePhaseChanged);
    DECLARE_FUNCTION(execHandleGamePhaseStepChanged);
    DECLARE_FUNCTION(execHandleSafeZoneUpdated);
    DECLARE_FUNCTION(execHandleCurrentPlaylistLoaded);
    DECLARE_FUNCTION(execHandlePawnDied);
    DECLARE_FUNCTION(execHandlePlayerStateDestroyed);
    DECLARE_FUNCTION(execHandlePawnDestroyed);
    DECLARE_FUNCTION(execK2_OnLogout);
    DECLARE_FUNCTION(execHandlePlayerDestroyed);

    static void OnGivenMatchAssignmentHK(AFortGameModeAthena* This, bool bSuccess, const void* MatchOptions);
    static APawn* SpawnDefaultPawnFor_ImplementationHK(AFortGameModeAthena* This, AController* NewPlayer, AActor* StartSpot);
    static bool ReadyToStartMatch_ImplementationHK(AFortGameModeAthena* This);
    // The arguments are AFortPlayerController::ActivateSlot's; the 1.7.2 call it also takes passes only the controller.
    static void AircraftPhasePlayerCleanupCall(AController* Controller, uint8_t InQuickBar, int32_t Slot, float ActivateDelay, bool bUpdatePreviousFocusedSlot);
    static void ScoreBuildingConstructionHK(AFortGameModeAthena* This, AController* Builder, ABuildingSMActor* Building);
};
