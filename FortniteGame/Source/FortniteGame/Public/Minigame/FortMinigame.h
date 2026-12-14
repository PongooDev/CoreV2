#pragma once

#include "Containers/ScriptMap.h"
#include "Engine/NetSerialization.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameplayTagContainer.h"
#include "GameFramework/Info.h"
#include "Internationalization/Text.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AActor;
class AController;
class AFortPlayerController;
class AFortPlayerControllerAthena;
struct FGameplayTagContainer;
class AFortPlayerPawn;
class AFortPlayerState;
class AFortPlayerStateAthena;
class AFortVolume;
class APawn;
class UFunction;
class UFortWorldItemDefinition;
class UWorld;

// A Creative game's state (7.10: PreGame, Warmup, InProgress, PostGameEnd, PostGameAbandon).
class EFortMinigameState
{
    DefineUnrealEnum(EFortMinigameState, FortniteGame)
    DefineUEnumValue(PreGame)
    DefineUEnumValue(Warmup)
    DefineUEnumValue(InProgress)
    DefineUEnumValue(PostGameEnd)
    DefineUEnumValue(PostGameAbandon)
    // 8.20 (CL-5625478): PreGame, Setup, Transitioning, WaitingForCameras, Warmup, InProgress, PostGameEnd,
    // PostGameAbandon, PostGameReset. Read these only where HasTransitioning() says the build has them.
    DefineUEnumValue(Setup)
    DefineUEnumValue(Transitioning)
    DefineUEnumValue(PostGameReset)
    // 11.00 (CL-9603448): a round's end with more rounds to play; the game's end is PostGameEnd or PostGameAbandon.
    DefineUEnumValue(PostRoundEnd)
    static bool HasTransitioning() { return StaticEnumInfo().FindValue(L"Transitioning") != Reflection::InvalidEnumValue; }
};

// My Island's "Join in Progress" (10.20+: Spectate, JoinImmediately "Spawn", JoinOnNextRound "Spawn On Next Round").
class EJoinInProgress
{
    DefineUnrealEnum(EJoinInProgress, FortniteGame)
    // Looked up without the missing-enum error older builds would log.
    static bool HasJoinOnNextRound();
};

// My Island's "Revert Class To Default When" (11.00+: Round Ended, Game Ended, the default, or Player Eliminated).
class EFortMinigameClassResetType
{
    DefineUnrealEnum(EFortMinigameClassResetType, FortniteGame)
    DefineUEnumValue(RoundEnd)
    DefineUEnumValue(GameEnd)
};

// A player of a Creative game (from 7.00), in the game's PlayerArray. 7.40 (CL-5046157) reads
// bIsTeleportingOrRespawningForGameplay (+0x37) in IsPlayerTeleportingOrRespawningForGameplay (0x11E05A0), which the
// island volume's own check counts as still in the island while it is set; ClearTeleportForMinigame and
// OnClientFinishTeleportingForMinigame clear it.
struct FMinigamePlayer : public FFastArraySerializerItem
{
    DefineUnrealStruct(FMinigamePlayer, FortniteGame)

public:
    // 8.30 (CL-5793395) keeps the player's UniquePlayerId instead of the player state (AFortMinigame::PlayerStateOf).
    DefineOptionalUProperty(AFortPlayerState*, PlayerState)
    DefineUStructProperty(FUniqueNetIdRepl, UniquePlayerId)
    DefineUProperty(bool, bIsTeleportingOrRespawningForGameplay)
    static bool HasPlayerState() { return Member_PlayerState.IsAvailable(); }
    static bool HasUniquePlayerId() { return Member_UniquePlayerId.IsAvailable(); }
    static bool HasTeleportingOrRespawning() { return (HasPlayerState() || HasUniquePlayerId()) && Member_bIsTeleportingOrRespawningForGameplay.IsAvailable(); }
    // Where the player was before the game started, which AddMinigamePlayer records (8.20 0x13185B0) for the
    // post-game reset.
    DefineUProperty(bool, bHasValidResetData)
    DefineUProperty(uint8_t, TeamBeforeMinigameStarted)
    DefineUProperty(FVector, LocationBeforeMinigameStarted)
    DefineUProperty(FRotator, RotationBeforeMinigameStarted)
    DefineUProperty(bool, bIsLocationBeforeGameStartedBlocked)
    // 11.00+: the player's class (0 is the Class Designer's and Class Selector's 1; EFortMinigameClassSlot::None without one).
    // AFortAthenaMutator_PlayerClassSettings reads it (11.01 0x143D330) for each setting it answers about the player.
    DefineUProperty(uint8_t, ClassSlotIndex)
    DefineUProperty(float, LastClassSwitchTime)
    static int32_t GetClassSlotIndexOffset() { return HasUniquePlayerId() && Member_ClassSlotIndex.IsAvailable() && Member_LastClassSwitchTime.IsAvailable() ? static_cast<int32_t>(Member_ClassSlotIndex.GetOffsetChecked()) : -1; }
    static bool HasResetData() { return Member_bHasValidResetData.IsAvailable() && Member_TeamBeforeMinigameStarted.IsAvailable() && Member_LocationBeforeMinigameStarted.IsAvailable()
        && Member_RotationBeforeMinigameStarted.IsAvailable() && Member_bIsLocationBeforeGameStartedBlocked.IsAvailable(); }
};

struct FMinigamePlayers : public FFastArraySerializer
{
    DefineUnrealStruct(FMinigamePlayers, FortniteGame)

public:
    DefineUStructArrayProperty(FMinigamePlayer, Players)
};

// 8.30 (CL-5793395)'s minigame stats (21.40 names): a stat filter's count, grouped for the whole game, per player and
// per player bucket in an FFortMinigameStatCollection (AFortMinigame::RoundStats and GameStats).
struct FFortMinigameStat
{
    DefineUnrealStruct(FFortMinigameStat, FortniteGame)

public:
    DefineUProperty(UClass*, Filter)
    DefineUProperty(int32_t, Count)
};

struct FFortMinigameGroupStats
{
    DefineUnrealStruct(FFortMinigameGroupStats, FortniteGame)

public:
    DefineUStructArrayProperty(FFortMinigameStat, Stats)
    // The filter's count goes up by Value; a filter not counted yet starts at Value.
    void AddStat(UClass* Filter, int32_t Value);
};

struct FFortMinigamePlayerStats : public FFortMinigameGroupStats
{
    DefineUnrealStruct(FFortMinigamePlayerStats, FortniteGame)

public:
    DefineUStructProperty(FUniqueNetIdRepl, Player)
};

struct FFortMinigamePlayerBucketStats : public FFortMinigameGroupStats
{
    DefineUnrealStruct(FFortMinigamePlayerBucketStats, FortniteGame)

public:
    DefineUProperty(int32_t, BucketIndex)
};

struct FFortMinigameStatCollection
{
    DefineUnrealStruct(FFortMinigameStatCollection, FortniteGame)

public:
    DefineUStructProperty(FFortMinigameGroupStats, GroupStats)
    DefineUStructArrayProperty(FFortMinigamePlayerStats, PlayerStats)
    DefineUStructArrayProperty(FFortMinigamePlayerBucketStats, PlayerBucketStats)
    // The player's entry (Player is the player state's UniqueId), added when the player has none yet.
    FFortMinigamePlayerStats* FindOrAddPlayerStats(const FUniqueNetIdRepl& PlayerId);
    FFortMinigamePlayerBucketStats& FindOrAddPlayerBucketStats(int32_t BucketIndex);
};

// 8.30+: the players a game's stats and end conditions group (a team, or one player each): AFortMinigame::PlayerBuckets,
// whose index the per-bucket stats and a Team-scope end condition count by.
struct FMinigamePlayerBucket
{
    DefineUnrealStruct(FMinigamePlayerBucket, FortniteGame)

public:
    DefineUProperty(uint8_t, InitialTeamId)
    DefineUStructArrayProperty(FUniqueNetIdRepl, PlayerIds)
};

// What a game's warmup does with its players (7.10: Stasis, Respawn; the island games' Minigame_PlayerCreated has
// Respawn and a 6 s WarmupDuration).
class EFortMinigameWarmupType
{
    DefineUnrealEnum(EFortMinigameWarmupType, FortniteGame)
    DefineUEnumValue(Respawn)
};

class EFortMinigamePlayerSpawnLocationSetting
{
    DefineUnrealEnum(EFortMinigamePlayerSpawnLocationSetting, FortniteGame)
    DefineUEnumValue(Air)
    DefineUEnumValue(CurrentLocation)
};

class EFortMinigamePostGameSpawnLocationSetting
{
    DefineUnrealEnum(EFortMinigamePostGameSpawnLocationSetting, FortniteGame)
    DefineUEnumValue(PreGameLocation)
};

// A Creative game (from 7.00, which moves 6.20's minigame state and its leaderboard into this one class): the game an
// island's devices set up (its stats, end conditions and teams), started and ended from the island menu
// (ServerStartMinigame and ServerEndMinigame, which call StartMinigame and EndMinigame). Its scores are its stats
// (AddStatToPlayer and the rest, intact natives up to 8.20; 8.30 strips the adds): 7.00 has no score registry of its own
// (SpawnOrGetMinigameScoreRegistry is gone).
class AFortMinigame : public AInfo
{
    DefineUnrealClass(AFortMinigame, FortniteGame)
    DefineUFunction(GetParticipatingPlayers)
    DefineUFunction(DetermineSpawnLocation)
    DefineUFunction(FinishPlayerTeleportedForMinigameStart)
    DefineUFunction(TeleportPlayersToStartLocations)
    DefineUFunction(ClearPlayerInventories)
    DefineUFunction(ClearPlayerInventory)
    DefineUFunction(RespawnMinigamePlayers)
    DefineUFunction(OverridePlayerSpawnLocation)
    DefineUFunction(PutPlayerIntoStasis)
    // 7.40 (CL-5046157), which drops RespawnMinigamePlayers, TeleportPlayersToStartLocations and
    // FinishPlayerTeleportedForMinigameStart: the two ends of its client-acknowledged teleport, intact natives with no
    // caller or binding left in the image (Final, not Blueprint-callable; their binders went with the server code).
    DefineUFunction(OnClientFinishTeleportingForMinigame)
    DefineUFunction(ClearTeleportForMinigame)
    DefineUFunction(OnRep_CurrentState)
    DefineUFunction(StartMinigame)

public:
    // 7.40's (0x11EEAF0, intact; authority only): flips the game's auto restart (an unreflected flag, +0x651).
    DefineUFunction(ToggleAutoRestartMinigame)
    void ToggleAutoRestartMinigame();
    DefineUProperty(EFortMinigameWarmupType, WarmupType)
    DefineUProperty(EFortMinigamePlayerSpawnLocationSetting, SpawnLocationSetting)
    DefineUProperty(EFortMinigameState, CurrentState)
    DefineUProperty(AFortVolume*, Volume)
    // Who started the game last (StartMinigame_Implementation) or asked for its restart (RestartMinigame_Implementation).
    DefineUProperty(AFortPlayerState*, MinigameStarter)
    DefineUStructProperty(FMinigamePlayers, PlayerArray)
    // The travel screen's text at a game's start (Minigame_PlayerCreated: "Starting Game").
    DefineUProperty(FText, ClientMinigameStartedText)
    // Broadcast by SetMinigameState (7.10 0x10BE210) with each new state, on the server too.
    DefineUProperty(FMulticastScriptDelegate, StateChangedDelegate)
    // Broadcast by HandleMinigameStarted_Implementation (7.10 0x10B1830) as the game goes in progress, and by
    // HandleMinigameEnded as it stops being in progress (AFortMinigame::SetMinigameState, 7.10 0x10BE210), on the server.
    DefineUProperty(FMulticastScriptDelegate, MinigameStartedDelegate)
    DefineUProperty(FMulticastScriptDelegate, MinigameEndedDelegate)
    static bool HasStartedAndEndedDelegates() { return Member_MinigameStartedDelegate.IsAvailable() && Member_MinigameEndedDelegate.IsAvailable(); }
    // 7.40+: broadcast with the pawn by OnClientFinishTeleportingForMinigame (8.00 0x1228AD0, at 0x1228BFE) once a
    // player's teleport for the game ends. The Creative devices bind to it for a game's start: the Game Starting
    // Inventory's InitialInventorySetup (Trap_Floor_GameStartingInventory) gives its items there.
    DefineUProperty(FMulticastScriptDelegate, OnPawnTeleportedForMinigame)

    // Restored native (7.00 strips it: its exec is the shared empty one the build gives every server-only native): at
    // the game's start each player goes to their start (DetermineSpawnLocation: the game's start pads for their team, the
    // sky or where they are, as the game's SpawnLocationSetting says), and the game hears they arrived
    // (FinishPlayerTeleportedForMinigameStart).
    void TeleportPlayersToStartLocations();
    // Restored natives (7.10 and 7.20 strip both; 7.00 doesn't have them: "Player inventory is now reset when a game is
    // started and also after it finishes" is 7.01's). Each player of the game loses what they picked up or took from the
    // Creative inventory: ClearPlayerInventory hands each to the player's own AFortPlayerControllerAthena::
    // ClearDroppableItems (every item that can be dropped and isn't one of the game mode's StartingItems).
    void ClearPlayerInventories();
    void ClearPlayerInventory(AFortPlayerControllerAthena* PlayerController);
    // Restored native (7.10 and 7.20 strip it; 7.00 doesn't have it, its island Blueprint calls
    // TeleportPlayersToStartLocations instead): a game whose WarmupType is Respawn puts each of its players where the
    // game's respawn path would (OverridePlayerSpawnLocation: their latest checkpoint, a spawn pad for their team, or the
    // air) as its warmup starts, and holds them there until the warmup ends (PutPlayerIntoStasis, the game's own). No
    // build has the body; Core's reconstruction. 7.40 has no such UFunction: its warmup (0x11EE110) keeps only the
    // FName "MinigameStart" of its stripped Respawn branch, and the move goes through the travel screen
    // (UsesClientAcknowledgedTeleport).
    void RespawnMinigamePlayers();
    // 7.40's (CL-5046157) start of a game: the game's player teleport waits for the client (AFortMinigame::
    // DelayedTeleportPlayer, 0x11D0790, on FMinigamePlayer's timer: bServerIsReady, then again until bClientIsReady)
    // after the respawn preparation with RespawnCameraData's MinigameStart row and ClientMinigameStartedText, and the
    // game's OnClientFinishTeleportingForMinigame or ClearTeleportForMinigame ends it.
    static bool UsesClientAcknowledgedTeleport();
    // The end of 7.40's DelayedTeleportPlayer once both sides are ready (0x11D0790 returns there with nothing: its move is
    // stripped): the pawn goes to Location, and the game's own OnClientFinishTeleportingForMinigame (a skydiver: 0x11E1AF0
    // starts its skydive, clears the player's teleport, resets their DeathInfo, broadcasts OnPawnTeleportedForMinigame)
    // or ClearTeleportForMinigame (on the ground: 0x11CE480 clears the teleport) finishes it.
    void DelayedTeleportPlayer(AFortPlayerControllerAthena* PlayerController, const FVector& Location, const FRotator& Rotation, bool bRespawningOnGround);
    // Core's native for the minigame's StateChangedDelegate (UClass::AddNativeFunction): RespawnMinigamePlayers where
    // StartMinigame (7.10 0x10BFC70) called it, as SetMinigameState puts a Respawn game in Warmup; and, as it goes
    // InProgress after that warmup, ResumeSkydivingAfterWarmup for a game that spawns in the air. On 7.40 the warmup's
    // step runs on the next tick, after the island Blueprint's HandleMinigameWarmup has assigned the teams.
    void HandleStateChangedForWarmup(uint8_t NewState);
    // Core's (#502): the players a Respawn warmup held in the sky skydive again once the warmup's end releases them
    // (its SetStasisMode(None) leaves them walking on air). Epic's place, the island Blueprint's
    // OnPlayerTeleportedForMinigameStart with bWantsToSkydive, went with the stripped RespawnMinigamePlayers' caller.
    void ResumeSkydivingAfterWarmup();
    // Core's native for the volume manager's OnVolumeStateChanged (#543), as the game's island is Ready again after
    // AFortMinigame::PostGameReset's restore. 8.00's PostGameReset (0x122AAF0) lost 7.40's step that puts the game back
    // in PreGame (0x11E350F: CurrentState = PreGame, OnRep_CurrentState), so the game stayed post-game and couldn't
    // start (StartMinigame_Implementation needs PreGame or Warmup); a game still post-game here gets that step, and then
    // a restart RestartMinigame_Implementation left pending (bPendingRestart, or bAutoRestart) starts the game, as 8.20's
    // SetMinigameState does on PreGame (0x1341C80). Builds whose PostGameReset sets PreGame itself (7.40 and older) are
    // left alone. The PreGame step runs a tick after the Ready (FinishPostGameReset), so the client has the volume's
    // Ready before PreGame (#1124).
    void HandleVolumeStateChangedForReset(uint8_t NewState, AFortVolume* ChangedVolume);
    void FinishPostGameReset();

    // 8.20 (CL-5625478)'s state machine: SetMinigameState (0x13419C0) and AdvanceState (0x1319BC0, intact) run
    // PreGame -> Setup -> Transitioning -> WaitingForCameras -> Warmup -> InProgress, and EndMinigame (0x1323CE0) and
    // PostGameReset (0x1336860) PostGameEnd or PostGameAbandon -> PostGameReset. Its stripped steps: Transitioning's
    // case is empty (nobody is sent to their start and nothing advances it), PostGameResetPlayers and
    // ClearPlayerInventory have the shared empty exec, and OnVolumeStateChanged (0x1335AD0) only unbinds itself once
    // the island is Ready, so nothing takes PostGameReset back to PreGame.
    DefineUFunction(AdvanceState)
    DefineUFunction(PostGameResetPlayers)
    // A player who joins while the game is under way (and bAllowJoinInProgress is off) is put here by AddMinigamePlayer
    // (8.20 0x13185B0): their pawn dies as SilentSwitchingToSpectate and they spectate until the game is over.
    // RemoveMinigamePlayer (0x133CE40) only takes such a player out of this list.
    DefineUStructProperty(FMinigamePlayers, SpectatingPlayerArray)
    DefineUFunction(AddMinigamePlayer)
    DefineUFunction(RemoveMinigamePlayer)
    DefineUFunction(SetTeamForPlayer)
    DefineUFunction(GetSpawnLocationSetting)
    DefineUProperty(FName, MinigameStartCameraBehavior)
    DefineUProperty(FName, MinigameEndCameraBehavior)
    DefineUProperty(FText, ClientMinigameEndedText)
    DefineUProperty(EFortMinigamePostGameSpawnLocationSetting, PostGameSpawnLocationSetting)
    void AdvanceState();
    // 11.20 (CL-10297577): the state delegates, the minigame's and its devices', pass the minigame before the state.
    static bool StateChangedPassesMinigame();
    // Core's native for StateChangedDelegate on 8.20: Setup resets the players' inventories, Transitioning sends them to
    // their start (TransitionPlayersToMinigameStart), PostGameReset runs PostGameResetPlayers.
    void HandleStateChangedForTransition(uint8_t NewState);
    // 10.20+: the island's Join in Progress (GAME tab, GameSettingsOption_JoinInProgress: Spectate 0, Spawn -1, Spawn On
    // Next Round 1, EJoinInProgress's values) into the game's own JoinInProgressType, which AddMinigamePlayer (11.20
    // 0x195D296) and SetMinigameState's PreGame (0x1987181) read and nothing in the build writes but the constructor (-1).
    void ApplyJoinInProgressSetting();
    static int32_t JoinImmediatelyValue();
    static void ResolveJoinInProgressType();
    // JoinInProgressType's offset: inside an unreflected FCreativeIslandMatchmakingSettings (11.20 +0xA28, the type +0xA38;
    // 11.11 +0xA20), read from the two readers. -1 where the build has no such field.
    static inline int32_t JoinInProgressTypeOffset = -1;
    // 12.10+ (CL-11883027): JoinSpecificTeam's team, the byte AddMinigamePlayer reads with it (movzx esi, byte ptr
    // [rdi+0B0Ch] at 0x1ECC65A, a 0-based bucket): the struct's JoinInProgressTeam, reflected from 12.10. -1 before.
    static inline int32_t JoinInProgressTeamOffset = -1;
    DefineUProperty(bool, bAllowJoinInProgress)
    // Core's name (21.40 names none) for Transitioning's stripped case: each player not starting where they stand goes
    // to the start DetermineSpawnLocation picks, through the travel screen (MinigameStartCameraBehavior,
    // ClientMinigameStartedText); once none is still teleporting, AdvanceState (WaitingForCameras).
    void TransitionPlayersToMinigameStart();
    // Restored native (8.20 strips it): each player gets their team from before the game back, loses the game's items,
    // and goes back as PostGameSpawnLocationSetting says (PreGameLocation: where they were; IslandStart: the island's
    // start), through the travel screen (MinigameEndCameraBehavior, ClientMinigameEndedText). The game's spectators
    // (SpectatingPlayerArray) become its players again first and are restarted, so they go back with the others.
    void PostGameResetPlayers();
    DECLARE_FUNCTION(execPostGameResetPlayers);

    // Restored natives (8.30 strips AddStatToPlayer, AddStatToGroup and AddStatToPlayerBucket: their execs read the
    // parameters and call the shared empty function, 0x199CBB0, 0x1849C10, 0x199CCB0). As the intact SetStatFor*
    // (0x1401450, 0x1401400, 0x14015A0) and NotifyStatEvent's (0x13F2770) do: on the server, outside PreGame, the
    // count goes into RoundStats and StatChangedDelegate is broadcast. The island devices' Blueprints score through them.
    DefineUStructProperty(FFortMinigameStatCollection, RoundStats)
    DefineUProperty(FMulticastScriptDelegate, StatChangedDelegate)
    DefineUFunction(AddStatToPlayer)
    DefineUFunction(AddStatToGroup)
    DefineUFunction(AddStatToPlayerBucket)
    void AddStatToPlayer(AFortPlayerState* InPlayer, UClass* InFilter, int32_t InValue);
    void AddStatToGroup(UClass* InFilter, int32_t InValue);
    void AddStatToPlayerBucket(int32_t BucketIndex, UClass* InFilter, int32_t InValue);
    DECLARE_FUNCTION(execAddStatToPlayer);
    DECLARE_FUNCTION(execAddStatToGroup);
    DECLARE_FUNCTION(execAddStatToPlayerBucket);
    // 8.30+ NotifyStatEvent (8.51 CL-6165369 0x1498C50, 8.30 0x13F2770) lost its adds with the stripped AddStatTo*: it
    // never reads Count, and is left with the player bucket lookup and the end conditions' completion times. 8.00's
    // (0x12281E0) adds Count for each TrackedStats filter whose Matches takes the event, to the group, then to the
    // player's own stats. Every creature elimination and score event reaches it: AFortGameMode::Killed (8.51 0x12E1170)
    // -> UFortMinigameManager::SendStatEventWithTags (0x14D4B20) -> NotifyStatEvent. Core's restores the adds and then
    // runs the build's body (NotifyStatEventOG) for the rest.
    DefineUProperty(TArray<UClass*>, TrackedStats)
    DefineUFunction(NotifyStatEvent)
    DefineUFunction(GetBucketForPlayerState)
    // Intact natives, read as the end-condition check (10.40 CheckEndConditionsInternal 0x1723060 -> 0x1734730 ->
    // EvaluateStatQuery 0x1729820) reads the counts, for the counted-stat log (#879).
    DefineUFunction(GetStatForPlayer)
    DefineUFunction(GetStatForPlayerBucket)
    DefineUFunction(GetEndConditionValueForStatIfAny)
    void NotifyStatEvent(uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
        const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count);
    int32_t GetBucketForPlayerState(const AFortPlayerState* PlayerState) const;
    // Intact native (7.20+; 10.40 0x1722820): yes before the game leaves PreGame; else the player must be in PlayerArray
    // and not out of their spawns (IsPlayerOutOfLives), or have a team to move to then (GetTeamToSwapToWhenOutOfSpawns).
    // The Creative respawn mutator's IsRespawningAllowed asks it (#886).
    DefineUFunction(CanPlayerRespawn)
    bool CanPlayerRespawn(const AFortPlayerState* InPlayerState) const;
    // 8.30+ AssignPlayersToBuckets (8.51 CL-6165369 0x147F140, from SetMinigameState's Setup at 0x14A62C3; 8.30
    // 0x13D8FE0) walks the players (in random order for a team game: GetRandomlyOrderedPlayers 0x1490490) and puts none
    // of them in a bucket: the stripped add left only the team read and the "No PlayerState" warnings. Every bucket
    // kept no PlayerIds, GetBucketForPlayerState gave -1 for every player, AssignTeamsFromBuckets (0x147F380) moved
    // nobody, and a Team-scope end condition ("Creature Eliminations To Win", the settings machine's
    // UpdateEndConditions) never counted. AddMinigamePlayer (0x147C330) lost the same add for a player joining a game
    // under way: it picks the bucket (Core's name FindOrAddBucket, 0x147EFE0: by team when NumTeams is -1, the smallest
    // for a team game, else the first empty one, else a new one; 21.40 reworked the buckets into
    // GetBestAvailableTeamBucket and AssignPlayerToAvailableBucket) and drops it. Core's restore runs the build's
    // bodies, then adds each player's id to the bucket FindOrAddBucket picks.
    DefineUProperty(int32_t, NumTeams)
    DefineUProperty(bool, bTeamMinigame)
    DefineUStructArrayProperty(FMinigamePlayerBucket, PlayerBuckets)
    void AssignPlayersToBuckets();
    int32_t FindOrAddBucket(AFortPlayerState* PlayerState);
    void AddPlayerToBucket(const AFortPlayerState* PlayerState, int32_t BucketIndex);
    DECLARE_FUNCTION(execHandleStateChangedForTransition);

    // 11.00+ Creative classes (the Class Designer's settings and items, taken at a Class Selector). What reads a player's
    // class is intact; what changes it is stripped (12.41 too), so these bodies are Core's best guess. 11.01 CL-9728272:
    // execSetClassSlotForPlayer 0x2035B70 reads its parameters and calls "return false", CancelPendingClassSlotChange has a
    // shared exec that runs the empty function (0x1F4B030), RefreshGameRulesPreview another (0xA15690).
    static constexpr uint8_t ClassSlotNone = 0xFF; // EFortMinigameClassSlot::None
    DefineUFunction(SetClassSlotForPlayer)
    DefineUFunction(CancelPendingClassSlotChange)
    DefineUFunction(RefreshGameRulesPreview)
    DefineUFunction(GetDefaultClassSlot)
    DefineUProperty(EFortMinigameState, PreviousState)
    DefineUProperty(EFortMinigameClassResetType, ClassResetType)
    DefineUProperty(FMulticastScriptDelegate, OnPlayerClassApplied)
    DefineUProperty(FMulticastScriptDelegate, OnPlayerClassRemoved)
    // The Class Selector's: the player gets the class after ClassSwitchDelay seconds in its area. bRespawnPlayer is its
    // "Respawn Player on Switch", bResetCurrentVitals its "Restore Health and Shields on Switch". 11.10 (CL-9901083) adds
    // bClearAllItems in front of the delay.
    bool SetClassSlotForPlayer(AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems, float ClassSwitchDelay);
    // The Class Selector's, as the player leaves its area.
    void CancelPendingClassSlotChange(AFortPlayerState* PlayerState, uint8_t PendingClassSlot);
    // The Class Designer's and Team Settings & Inventory's, as their options change: SetupGameRules for the preview, so the
    // game's teams and classes (TeamArray, ClassSlotArray: the names and items the devices show) are there before it starts.
    void RefreshGameRulesPreview();
    uint8_t GetDefaultClassSlot(const AFortPlayerState* PlayerState);
    DECLARE_FUNCTION(execCancelPendingClassSlotChange);
    DECLARE_FUNCTION(execRefreshGameRulesPreview);

    // 10.00+ rounds (CL-7704164): CurrentRound, and what a game's Round Settings device (AFortCreativeRoundSettings,
    // BP_RoundSettings) carries into the next round. AFortAthenaMutator_RoundSettings writes the round's device's options
    // here at each Setup (its slot +0x698, 11.20 CL-10297577 0x14DCB00 -> 0x16FD880; -1 is "Don't Override"); nothing
    // in the client builds reads them back (11.20: only the constructor 0x1956040 touches +0x690..+0x6F0), so their use
    // went with the stripped PostGameResetPlayers / ClearPlayerInventory. PostGameReset (11.20 0x197C2E0) has advanced
    // CurrentRound before it sets the state, so CurrentRound > 1 there means another round of the same game follows.
    DefineUProperty(int32_t, CurrentRound)
    DefineUProperty(bool, bKeepItemsBetweenRounds)
    DefineUProperty(float, PercentageOfResourcesKeptBetweenRounds)
    DefineUProperty(bool, bReloadAndRestockWeaponsEachRound)
    // TMap<UFortWorldItemDefinition*, int32>.
    DefineUProperty(FScriptMap, RestockAmmoAmounts)
    DefineUProperty(int32_t, DefaultRestockAmmoAmount)
    static bool HasRoundCarryOver() { return Member_CurrentRound.IsAvailable() && Member_bKeepItemsBetweenRounds.IsAvailable() && Member_PercentageOfResourcesKeptBetweenRounds.IsAvailable()
        && Member_bReloadAndRestockWeaponsEachRound.IsAvailable() && Member_RestockAmmoAmounts.IsAvailable() && Member_DefaultRestockAmmoAmount.IsAvailable(); }
    // Another round of the same game follows (or has begun): the post-game reset of a round that isn't the last.
    bool IsBetweenRounds() const { return HasRoundCarryOver() && CurrentRound > 1; }

    // 11.00+: a player's lap, from the Timer device (Toy_Floor_Siren: its lap time options and "set lap time" channel).
    // execSetLapTimeStat reads its parameters and calls the shared empty function (11.01 CL-9728272 0x1E58130, the call at
    // 0x1E581DF). 10.00-10.40 have it too, not checked. LapTimeStatFilter (Minigame_PlayerCreated's MinigameStat_LapTime,
    // a MinigameStat_Time) counts milliseconds (FormatStat: FromMilliseconds) and its Accumulate keeps the smaller of two
    // positive times (11.11's and 11.20's paks), so the best lap is kept through the intact Get/SetStatFor*. Best guess:
    // for the player, their bucket and the game, as NotifyStatEvent's completion time sets those three.
    DefineUProperty(UClass*, LapTimeStatFilter)
    DefineUFunction(SetLapTimeStat)
    DefineUFunction(GetStatForGroup)
    DefineUFunction(SetStatForPlayer)
    DefineUFunction(SetStatForPlayerBucket)
    DefineUFunction(SetStatForGroup)
    void SetLapTimeStat(AFortPlayerController* PlayerController, float LapTimeSeconds);
    DECLARE_FUNCTION(execSetLapTimeStat);

    // 11.20 (CL-10297577): the "Time Alive" stat (Scoreboard Win Condition / scoreboard column), MinigameStat_TimeAlive: a
    // MinigameStat_Time in milliseconds whose Compare ranks 0 (no time: never eliminated) above any time, then the longer.
    // execSetTimeAliveStat steps (PlayerController, TimeAliveSeconds) and calls the shared empty function (exec 0x1F72380,
    // folded with SetLapTimeStat's and an editor-only one), and nothing calls it any more. 21.40 calls it from
    // OnFortPlayerDied (a UFunction 11.20 doesn't have) and later adds AccumulateTimeAliveForAlivePlayer.
    DefineUProperty(UClass*, TimeAliveStatFilter)
    DefineUProperty(UClass*, PlayerDeathsStatFilter)
    DefineUFunction(SetTimeAliveStat)
    DefineUFunction(GetRuntime)
    void SetTimeAliveStat(AFortPlayerController* PlayerController, float TimeAliveSeconds);
    DECLARE_FUNCTION(execSetTimeAliveStat);

    // Stripped natives (11.01 CL-9728272 execs 0x1E47000 and 0xA15690, into the shared empty function; 9.00, 11.10 too). A player's voice
    // channel in a game is the island's Voice Chat setting's (CreativeMutator_VoiceChat: the game's team, everyone in the
    // game, or none) from Setup to InProgress, the whole server's otherwise. SetTeamForPlayer's team change updates it;
    // Minigame_PlayerCreated's SetupTeams calls these where no team changes (SetTeamOrRefreshVoiceChannel).
    DefineUFunction(RefreshVoiceForPlayer)
    DefineUFunction(RefreshVoiceForPlayers)
    void RefreshVoiceForPlayer(AFortPlayerState* PlayerState);
    void RefreshVoiceForPlayers();
    DECLARE_FUNCTION(execRefreshVoiceForPlayer);
    DECLARE_FUNCTION(execRefreshVoiceForPlayers);
    // A BlueprintNativeEvent whose native body is empty (11.01 slot 0xC1): NativeExitedVolumeEvent (0x1892A20) calls it
    // right after RemoveMinigamePlayer. Core's: a player who leaves a game and is on the same team as before it has no team
    // change to take them off the game's voice channel.
    DefineUFunction(K2_ExitedVolumeEvent)
    void K2_ExitedVolumeEvent_Implementation(AFortPlayerState* LeftPlayerState);
    DECLARE_FUNCTION(execK2_ExitedVolumeEvent);

    DECLARE_FUNCTION(execTeleportPlayersToStartLocations);
    DECLARE_FUNCTION(execClearPlayerInventories);
    DECLARE_FUNCTION(execClearPlayerInventory);
    DECLARE_FUNCTION(execRespawnMinigamePlayers);
    DECLARE_FUNCTION(execHandleStateChangedForWarmup);
    DECLARE_FUNCTION(execHandleVolumeStateChangedForReset);

    // From 7.00, where the build's exec is the empty one.
    static void HookNatives();
    // From 7.10, where ClearPlayerInventories was restored: the minigames of the world (each island volume's
    // UFortMinigameVolumeComponent spawns its own) call it from their MinigameStartedDelegate and MinigameEndedDelegate.
    static void BindWorld(UWorld* World);

private:
    static void BindGameEvents(AFortMinigame* Minigame);
    // Core's name (21.40 names none) for SetClassSlotForPlayer's step once the delay is over.
    bool ApplyClassSlotForPlayer(AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems);
    // Core's name (21.40's GetDefaultClassSlot only returns the class) for 11.01 0x187E210, which asks the mutators for
    // the player's default class and, with its call of SetClassSlotForPlayer stripped, drops it. Its two callers are
    // intact: AddMinigamePlayer, for a player without a class who joins a game under way, and the respawn (0x188F600),
    // where the class resets on an elimination.
    void SetDefaultClassSlotForPlayer(AFortPlayerState* PlayerState, bool bResetCurrentVitals);
    // Core's: the game's start gives each player without a class their default one, and the end of a round or of the game
    // takes the classes as ClassResetType says. Nothing in the image reads ClassResetType but the respawn above.
    void HandleStateChangedForClassSlots(uint8_t NewState);
    static bool SetClassSlotForPlayerCall(AFortMinigame* This, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, float ClassSwitchDelay);
    // 11.10's arguments (call at 0x20729CB).
    static bool SetClassSlotForPlayerClearItemsCall(AFortMinigame* This, AFortPlayerState* PlayerState, uint8_t NewClassSlot, const FScriptDelegate& OnComplete, bool bRespawnPlayer, bool bResetCurrentVitals, bool bClearAllItems, float ClassSwitchDelay);
    static void SetDefaultClassSlotForPlayerCall(AFortMinigame* This, AFortPlayerState* PlayerState);
    static void HookClassSlotNatives();
    static void HookLapTimeNative();
    // Core's moment for SetTimeAliveStat: the player's death as the game counts it (PlayerDeathsStatFilter in NotifyStatEvent).
    void RecordTimeAliveOnDeath(AFortPlayerState* PlayerState);
    static inline bool bTimeAliveRestored = false;
    // The Round Settings device's carry-over for one player at PostGameReset (see IsBetweenRounds). False when the round
    // keeps nothing, and the full reset runs.
    bool ResetInventoryForNextRound(AFortPlayerControllerAthena* PlayerController);
    // bReloadAndRestockWeaponsEachRound: every weapon reloaded and its ammo restocked by RestockAmmoAmounts.
    void ReloadAndRestockWeapons(AFortPlayerControllerAthena* PlayerController);
    static void HookVoiceNatives();
    static inline bool bVoiceRestored = false;
    static inline bool bClassSlotsRestored = false;
    static inline void (*SetupGameRules)(AFortMinigame* This, bool bPreview) = nullptr;

    static inline UFunction* ClearPlayerInventoriesFunction = nullptr;
    static inline UFunction* HandleStateChangedForWarmupFunction = nullptr;
    static inline UFunction* HandleVolumeStateChangedForResetFunction = nullptr;
    static inline UFunction* HandleStateChangedForTransitionFunction = nullptr;
    // The build's NotifyStatEvent body; its two callers (the exec and UFortMinigameManager::SendStatEventWithTags) call
    // NotifyStatEventCall instead.
    static inline void (*NotifyStatEventOG)(AFortMinigame* This, uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
        const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count) = nullptr;
    // The build's AssignPlayersToBuckets and FindOrAddBucket bodies, and the calls of SetMinigameState and
    // AddMinigamePlayer that come to Core's.
    static inline void (*AssignPlayersToBucketsOG)(AFortMinigame* This) = nullptr;
    static inline int32_t (*FindOrAddBucketOG)(AFortMinigame* This, AFortPlayerState* PlayerState) = nullptr;
    static void AssignPlayersToBucketsCall(AFortMinigame* This);
    static int32_t FindOrAddBucketCall(AFortMinigame* This, AFortPlayerState* PlayerState);
public:
    // #879: the HUD options the settings machine's UpdateGameMode writes on its island's minigame (UIExtensionTags,
    // whose OnRep DoRep_UIExtensionTags 0x1727EC0 rebuilds UIExtensions on a client; ScoreboardStats; MinigameMapWidget),
    // logged after each settings apply.
    DefineUProperty(FGameplayTagContainer, UIExtensionTags)
    DefineUProperty(TArray<UClass*>, ScoreboardStats)
    DefineUProperty(uint8_t, MinigameMapWidget)
    static void LogHUDSettingsFor(AActor* SettingsMachine);

private:
    // #879: each counted stat with the counts and the end condition the end-condition check compares them with.
    void LogCountedStat(AFortPlayerState* PlayerState, UClass* Filter, int32_t BucketIndex);
    static inline int32_t UnmatchedKillsLogged = 0;
    static void NotifyStatEventCall(AFortMinigame* This, uint8_t Type, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& TargetTags,
        const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count);
    // AdvanceState once Transitioning has no player still teleporting (or bForce, the failsafe's).
    void AdvanceTransitionWhenArrived(bool bForce);
    void AdvanceTransitionNextTick();
    uint8_t GetSpawnLocationSetting(const AFortPlayerState* PlayerState);
    bool SetTeamForPlayer(AFortPlayerState* PlayerState, uint8_t NewTeam);
    // Each spectator back among the game's players (RemoveMinigamePlayer, then AddMinigamePlayer, which adds to
    // PlayerArray once the game is post-game) with a pawn again (the game mode's RestartPlayer). How many came back.
    int32_t ReturnSpectatorsToGame();
    // bPendingRestart, the unreflected flag after MinigameStarter (-1 without it). bAutoRestart and bIsRestarting follow
    // it (21.40's order; 8.20 +0x690..+0x692, 8.30 and 8.40 +0x730..+0x732).
    static inline ptrdiff_t PendingRestartOffset = -1;
    // 8.20+: a restart (Restart Game, the scoreboard's Play Again, an auto restart, the next round) starts the game
    // again from PreGame, which sets bIsRestarting.
    bool IsRestartPending() const;
    bool IsRestarting() const;
    // Epic's (11.00 0x188ECA0): the game's volume's UFortLevelSaveComponent::bCuratedHub, which 10.40 has too.
    bool IsCuratedHub() const;

    // OutRotation and bOutRespawningOnGround where the build answers them (7.40: OutRotation from 7.30).
    bool OverridePlayerSpawnLocation(APawn* PlayerPawn, AFortPlayerStateAthena* PlayerState, FVector& OutLocation, FRotator* OutRotation = nullptr, bool* bOutRespawningOnGround = nullptr);

    TArray<AFortPlayerState*> GetParticipatingPlayers();
    bool DetermineSpawnLocation(AController* PlayerController, FVector& OutLocation, FRotator& OutRotation, bool& bShouldSkydive);
    void FinishPlayerTeleportedForMinigameStart(AFortPlayerPawn* PlayerPawn);
    void PutPlayerIntoStasis(APawn* PlayerPawn);
    void OnClientFinishTeleportingForMinigame(AFortPlayerPawn* InPawn);
    void ClearTeleportForMinigame(AFortPlayerPawn* InPawn);
    // The player's entry in PlayerArray (as 7.40's own lookups find it, 0x11CE480), or null.
    FMinigamePlayer* FindMinigamePlayer(const AFortPlayerState* PlayerState);
    // The entry's player state: its own member up to 8.20, from 8.30 the game state's player with its UniquePlayerId.
    AFortPlayerState* PlayerStateOf(const FMinigamePlayer& Entry) const;
    // RespawnMinigamePlayers' move of one player on 7.40, through the travel screen. False where nothing was sent (the
    // build or the controller lacks the respawn preparation): the caller moves the pawn at once.
    bool StartTeleportForMinigameStart(AController* Controller, APawn* Pawn, const FVector& Location, const FRotator& Rotation, bool bRespawningOnGround);
};
