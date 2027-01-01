#pragma once

#include "Athena/FortAthenaAircraft.h"
#include "Athena/FortPlaylistAthena.h"
#include "Containers/Map.h"
#include "FortGameState.h"
#include "GameFramework/OnlineReplStructs.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AController;
class AFortPickup;
class AFortGameStateAthena;
class AFortAthenaMapInfo;
class AFortVolumeManager;
class AFortPlayerStateAthena;
class AFortPropertyOverrideReplShared;
class AFortSafeZoneIndicator;
class AFortSpecialActorReplicationInfo;
class UFortMutatorListComponent;
struct FGravityMovementData;

class EAthenaGamePhase
{
    DefineUnrealEnum(EAthenaGamePhase, FortniteGame)
    DefineUEnumValue(None)
    DefineUEnumValue(Setup)
    DefineUEnumValue(Warmup)
    DefineUEnumValue(Aircraft)
    DefineUEnumValue(SafeZones)
    DefineUEnumValue(EndGame)
};

// What the timer under the minimap counts down to (from 3.0): AFortGameStateAthena::GamePhaseStep.
class EAirCraftBehavior
{
    DefineUnrealEnum(EAirCraftBehavior, FortniteGame)
    DefineUEnumValue(FlyTowardFirstCircleCenter)
    // No bus: StartAircraftPhase spawns none (12.50 0x193EC70 reads the playlist's), but still takes the warmup pawns and
    // sets the Aircraft phase.
    DefineUEnumValue(NoAircraft)
};

class EAthenaGamePhaseStep
{
    DefineUnrealEnum(EAthenaGamePhaseStep, FortniteGame)
    DefineUEnumValue(None)
    DefineUEnumValue(Setup)
    DefineUEnumValue(Warmup)
    DefineUEnumValue(GetReady)
    DefineUEnumValue(BusLocked)
    DefineUEnumValue(BusFlying)
    DefineUEnumValue(StormForming)
    DefineUEnumValue(StormHolding)
    DefineUEnumValue(StormShrinking)
    DefineUEnumValue(Countdown)
    DefineUEnumValue(FinalCountdown)
    DefineUEnumValue(EndGame)
};

// Battle Royale's game state (from 1.7.2; Athena_GameState_C).
// What a mutator tells the match's clients (from 6.01): the game state replicates it, and each client's
// OnRep_MutatorEventData broadcasts MutatorGameplayEvent, which the mode's mutator binds (AFortAthenaMutator_Barrier's
// OnMutatorGameplayEvent, 6.30 0xD47B30, shows the GameMsg of the EventId). The server only sets it.
struct FGameplayMutatorEventData
{
    DefineUnrealStruct(FGameplayMutatorEventData, FortniteGame)
    DefineUProperty(int32_t, EventId)
    DefineUProperty(int32_t, EventParam1)
    DefineUProperty(int32_t, EventParam2)
    DefineUProperty(int32_t, EventParam3)
};

// One object a mutator shows the clients (from 6.01; FGameplayMutatorObjectDataArray's items): Disco's capture points,
// Food Fight's restaurants (AAthenaBarrierFlag), with the mutator's id and two values for it.
struct FGameplayMutatorObjectData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FGameplayMutatorObjectData, FortniteGame)
    DefineUProperty(UObject*, TheObject)
    DefineUProperty(int32_t, ObjectId)
    DefineUProperty(int32_t, ObjectValue1)
    DefineUProperty(int32_t, ObjectValue2)
};

struct FGameplayMutatorObjectDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FGameplayMutatorObjectDataArray, FortniteGame)
    DefineUStructArrayProperty(FGameplayMutatorObjectData, ObjectDataList)
};

// From 7.40 (CL-5046157): one player of the match, with their squad and team (GameMemberInfoArray's items).
struct FGameMemberInfo : public FFastArraySerializerItem
{
    DefineUnrealStruct(FGameMemberInfo, FortniteGame)
    DefineUProperty(uint8_t, SquadId)
    DefineUProperty(uint8_t, TeamIndex)
    DefineUStructProperty(FUniqueNetIdRepl, MemberUniqueId)
};

struct FGameMemberInfoArray : public FFastArraySerializer
{
    DefineUnrealStruct(FGameMemberInfoArray, FortniteGame)
    DefineUStructArrayProperty(FGameMemberInfo, Members)
    // The game state the array belongs to (RepSkip; the game state's constructor sets it, 8.30 0xF37104).
    DefineUProperty(AFortGameStateAthena*, OwningGameState)
    static ptrdiff_t OwningGameStateOffset() { return Member_OwningGameState.IsAvailable() ? Member_OwningGameState.GetOffsetChecked() : -1; }
};

// From 8.30 (CL-5793395): one Reboot Van for the clients' map and the card carrier's marker (SpawnMachineRepData's
// items). The client's resurrection component (0xFFEB70) marks the closest van that isn't on cooldown.
struct FSpawnMachineRepData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FSpawnMachineRepData, FortniteGame)
    DefineUProperty(FVector, Location)
    DefineUProperty(uint8_t, SpawnMachineState)
    DefineUProperty(float, SpawnMachineCooldownStartTime)
    DefineUProperty(float, SpawnMachineCooldownEndTime)
    // From 10.00: the van's HandleIntoGameState names its item by this rather than by its index.
    DefineOptionalUProperty(int32_t, SpawnMachineRepDataHandle)
};

struct FSpawnMachineRepDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FSpawnMachineRepDataArray, FortniteGame)
    DefineUStructArrayProperty(FSpawnMachineRepData, SpawnMachineRepDataArray)
};

// What the clients know of their server's mesh network node (from 7.10; MeshNetworkStatus). Their OnRep_MeshNetworkStatus
// (8.51 0xFE7A50) gives their UMeshNetworkSubsystem the server's node type, and makes a client a Client node.
struct FMeshNetworkStatus
{
    DefineUnrealStruct(FMeshNetworkStatus, FortniteGame)
    DefineUProperty(bool, bEnabled)
    DefineUProperty(bool, bConnectedToRoot)
    DefineUProperty(uint8_t, GameServerNodeType)
};

// 21.40's FPlayersLeft (AFortGameStateAthena::GetPlayersLeft): the alive players, the alive bots and both together.
struct FPlayersLeft
{
    int32_t Humans = 0;
    int32_t Bots = 0;
    int32_t Total = 0;
};

// 21.40's FTotalPlayers (AFortGameStateAthena::GetTotalPlayers): the most players and the most bots the match had, and
// both together. 12.60 reflects it with the same layout (Humans +0, Bots +4, Total +8).
struct FTotalPlayers
{
    int32_t Humans = 0;
    int32_t Bots = 0;
    int32_t Total = 0;
};

class AFortGameStateAthena : public AFortGameStateZone
{
    DefineUnrealClass(AFortGameStateAthena, FortniteGame)

public:
    // Creative's volume manager (from 7.00).
    DefineOptionalUProperty(AFortVolumeManager*, VolumeManager)
    // 9.30's shared override values (FPropertyOverrideDataRepl), spawned by InitializeCreativeManagers (0x115C720).
    DefineOptionalUProperty(AFortPropertyOverrideReplShared*, ReplOverrideData)
    // Set by AFortGameModeAthena's phase changes. After Warmup a dead player is out of the match: the pawn-death handler
    // (1.7.2 0x437C30) only takes a player out of the alive players from Aircraft on. GamePhaseStep follows on its own,
    // on the server too: the game state's Tick (5.40 0xC061E0) works it out every frame from the phase, the warmup
    // countdown, the aircraft and the safe zone indicator's times (0xC06E10) and broadcasts GamePhaseStepChanged when it
    // changes (AFortGameModeAthena's and the mutators' OnGamePhaseStepChanged). Its gate, CanUpdateGamePhaseStep
    // (0xBE0640, 5.30 0xBD98A0), is false only while UFortGameInstance's loading screen manager (the TWeakPtr that
    // UFortGlobalUIContext::IsCurrentlyShowingLoadingScreen reads) shows one, so it is true on Core's servers.
    DefineUProperty(EAthenaGamePhase, GamePhase)
    // What OnRep_GamePhase broadcasts (from 1.7.2; one EAthenaGamePhase parameter), on the server too: the game mode's
    // phase changes set GamePhase and call OnRep_GamePhase themselves (1.8.1's StartWarmupPhase 0x439A20; 5.40's
    // SetGamePhase 0xBFF510, whose OnRep_GamePhase 0xBEDB40 broadcasts it at its end).
    DefineUProperty(FMulticastScriptDelegate, GamePhaseChanged)
    static bool HasGamePhaseChanged() { return Member_GamePhaseChanged.IsAvailable(); }
    // From 3.0: what the timer under the minimap shows (UAthenaGamePhaseWidgetBase: the step's icon, and
    // GamePhaseStepTimeRemaining as m:ss). Neither replicates: each client's game state works them out in its own Tick,
    // as the server's does, from what does replicate (6.00 0xC3C470):
    //   Warmup: WarmupCountdownStartTime and WarmupCountdownEndTime (Setup, Warmup, GetReady in the last 10 s);
    //   Aircraft: each of Aircrafts' DropStartTime (BusLocked until then) and DropEndTime (BusFlying until then);
    //   SafeZones: bIsInFinalCountdown and bIsInCountdown (PlaylistTimeRemaining), else SafeZoneIndicator's
    //     SafeZoneStartShrinkTime (StormHolding until then) and SafeZoneFinishShrinkTime (StormShrinking until then),
    //     and with no indicator yet SafeZonesStartTime (StormForming until then);
    //   EndGame: EndGameKickPlayerTime.
    // Every time is the server's world time (GetServerWorldTimeSeconds). A phase whose times have all passed is step
    // None with 0 left, and the widget (AthenaGamePhaseWidget's OnGamePhaseStepChanged) keeps the icon it had.
    DefineUProperty(EAthenaGamePhaseStep, GamePhaseStep)
    DefineUProperty(float, GamePhaseStepTimeRemaining)
    // What the game state's Tick broadcasts when its step changes (one EAthenaGamePhaseStep parameter), on the server
    // too.
    DefineUProperty(FMulticastScriptDelegate, GamePhaseStepChanged)
    static bool HasGamePhaseStep() { return Member_GamePhaseStep.IsAvailable() && Member_GamePhaseStepTimeRemaining.IsAvailable() && Member_GamePhaseStepChanged.IsAvailable(); }
    // The game mode's SafeZonePhase, replicated as a byte.
    DefineOptionalUProperty(uint8_t, SafeZonePhase)
    // The storm circle, replicated: the game mode's own, which it gives the game state as it spawns it (6.00 0xC364A0).
    DefineUProperty(AFortSafeZoneIndicator*, SafeZoneIndicator)
    static bool HasSafeZoneIndicator() { return Member_SafeZoneIndicator.IsAvailable(); }
    static ptrdiff_t SafeZoneIndicatorOffset() { return Member_SafeZoneIndicator.IsAvailable() ? Member_SafeZoneIndicator.GetOffsetChecked() : -1; }
    // The world time the bus set off (StartAircraftPhase, 11.10 0x131F065).
    DefineUProperty(float, AircraftStartTime)
    static bool HasAircraftStartTime() { return Member_AircraftStartTime.IsAvailable(); }
    // When the storm circle comes (the server's world time, replicated): the game mode spawns it once this has passed.
    DefineUProperty(float, SafeZonesStartTime)
    static bool HasSafeZonesStartTime() { return Member_SafeZonesStartTime.IsAvailable(); }
    // The playlist's own countdowns (replicated), which take the timer over while they run.
    DefineUProperty(bool, bIsInCountdown)
    DefineUProperty(bool, bIsInFinalCountdown)
    static bool HasCountdowns() { return Member_bIsInCountdown.IsAvailable() && Member_bIsInFinalCountdown.IsAvailable(); }
    // From 4.4: what OnPlaylistDataLoadCompleted broadcasts once the match's playlist has loaded (PlaylistName and its
    // gameplay tags), after the game mode's OnPlaylistDataLoaded applied its tables (5.40 0xBF32A0).
    DefineUProperty(FMulticastScriptDelegate, OnCurrentPlaylistLoaded)
    static bool HasCurrentPlaylistLoaded() { return Member_OnCurrentPlaylistLoaded.IsAvailable(); }
    DefineUProperty(int32_t, PlayersLeft)
    // From 11.00, Epic's bots in the match: AFortGameModeAthena's AddToAliveBots and RemoveFromAliveBots set it to the
    // alive bots' count (11.40 CL-11039906 +0x1576F60, +0x15A1FB0), as AddToAlivePlayers and RemoveFromAlivePlayers
    // (+0x15770C0, +0x15A21E0) set PlayersLeft to the alive players' only. 0 before 11.00.
    DefineOptionalUProperty(int32_t, PlayerBotsLeft)
    // 11.40's (+0x15D8DD0): PlayersLeft, PlayerBotsLeft and their sum. Before 11.00 Core's own bots are counted into
    // PlayersLeft itself (FCoreAthenaBotManager::UpdateCounts).
    FPlayersLeft GetPlayersLeft() const
    {
        FPlayersLeft Left;
        Left.Humans = PlayersLeft;
        Left.Bots = PlayerBotsLeft;
        Left.Total = Left.Humans + Left.Bots;
        return Left;
    }
    // The most players the match had: AddToAlivePlayers (1.10 0x42A4A0) raises it to the alive players' count.
    DefineUProperty(int32_t, TotalPlayers)
    static bool HasTotalPlayers() { return Member_TotalPlayers.IsAvailable(); }
    // The same for Epic's bots (12.00, 12.60 and 12.61 reflect it): AFortGameModeAthena::AddToAliveBots raises it to the
    // alive bots' count (12.60 CL-13315662 +0x1933B20 writes +0x1EC8; 21.40 0x148FA5DA0), as AddToAlivePlayers
    // (+0x1933CB0) raises TotalPlayers to the alive players' only. 0 where the build has none.
    DefineOptionalUProperty(int32_t, TotalPlayersBots)
    // 21.40's 0x14901A5A0, 12.60's +0x19997B0 (the reflected GetTotalPlayers' native): TotalPlayers, TotalPlayersBots
    // and their sum. Before Epic's bots Core's own are counted into TotalPlayers itself (FCoreAthenaBotManager::UpdateCounts).
    FTotalPlayers GetTotalPlayers() const
    {
        FTotalPlayers Total;
        Total.Humans = HasTotalPlayers() ? static_cast<int32_t>(TotalPlayers) : 0;
        Total.Bots = TotalPlayersBots;
        Total.Total = Total.Humans + Total.Bots;
        return Total;
    }
    DefineUProperty(int32_t, TeamsLeft)
    // A large team game's players left on each team (index: the team less HumanPvP_Team1), which the HUD's
    // "<Team>{YourTeamAlive}</> : <EnemyTeam>{EnemyTeamAlive}</>" (3.2 0x2746410, redrawn when PlayersLeft changes) and
    // the map screen's team counts (0x2747150) show. AFortGameModeAthena's AddToAlivePlayers and RemoveFromAlivePlayers
    // (3.2 0x9AE8D0, 0x9CA730) count each player into it, on a playlist with bIsLargeTeamGame (Teams of 20) or 50v50's;
    // other playlists leave it empty.
    DefineUProperty(TArray<int32_t>, TeamXPlayersLeft)
    static bool HasTeamXPlayersLeft() { return Member_TeamXPlayersLeft.IsAvailable(); }
    // Before TeamXPlayersLeft (3.0), 50v50's two sides' players left (2.4.2 and 2.5 have them, 1.9 doesn't). 2.5's
    // AddToAlivePlayers and RemoveFromAlivePlayers (0x9903D0, 0x9B1620) count a player into Team1's when their team is
    // HumanPvP_Team1 and into Team2's for any other team, while the game mode's CurrentPlaylistId is 50v50's (11). The
    // HUD (0x26B1300, redrawn when PlayersLeft changes) shows them with bFiftyFiftySquadGame set, as
    // "<Team>{YourTeamAlive}</> : <EnemyTeam>{EnemyTeamAlive}</>": Team1's first for a HumanPvP_Team1 player, else Team2's.
    DefineUProperty(int32_t, FiftyFiftyTeam1PlayersLeft)
    DefineUProperty(int32_t, FiftyFiftyTeam2PlayersLeft)
    static bool HasFiftyFiftyTeamPlayersLeft() { return Member_FiftyFiftyTeam1PlayersLeft.IsAvailable() && Member_FiftyFiftyTeam2PlayersLeft.IsAvailable(); }
    // The warmup's countdown in the world's time, replicated for the clients' timer: set when the warmup starts
    // (UpdateWarmupPhase, 1.9 0x43D9A0, the end -1 until then), and the bus leaves at the end.
    DefineUProperty(float, WarmupCountdownStartTime)
    DefineUProperty(float, WarmupCountdownEndTime)

    // The map's AFortAthenaMapInfo, set by AFortGameModeAthena's own FinishWorldInitialization (1.7.2 0x3CF860).
    DefineUProperty(AFortAthenaMapInfo*, MapInfo)

    // 3.5 to 6.00: the match's playlist, set by SetCurrentPlaylistId (3.5.1 0x9FA020) from the game mode's playlist
    // list. ApplyPlaylistDataTables (0x9DC890) copies its tables over the default ones.
    DefineUProperty(UFortPlaylistAthena*, CurrentPlaylistData)
    // From 6.01 (CL-4424678) the playlist is in CurrentPlaylistInfo instead (+0x1820; BasePlaylist +0x18E8,
    // OverridePlaylist +0x18F0), which replicates it with the match's overrides of its properties.
    DefineUStructProperty(FPlaylistPropertyArray, CurrentPlaylistInfo)
    static bool HasCurrentPlaylistInfo() { return Member_CurrentPlaylistInfo.IsAvailable() && FPlaylistPropertyArray::IsAvailable(); }
    // Whether the game state has the match's playlist as an object (from 3.5), in either of the two.
    static bool HasCurrentPlaylist() { return Member_CurrentPlaylistData.IsAvailable() || HasCurrentPlaylistInfo(); }
    // The match's playlist: CurrentPlaylistData, or CurrentPlaylistInfo's (its OverridePlaylist, else its BasePlaylist,
    // as the game reads it everywhere). Null while the game state has none, and on a build before 3.5.
    UFortPlaylistAthena* GetCurrentPlaylist() const;
    // The game's own where the build reflects it (12.21, 12.30: 12.30's body 0x18F9DB0 looks for the playlist's
    // Athena.BattleLab tag, in its GameplayTagContainer's tags then their parents); the same tag lookup on builds without
    // the UFunction (12.00 and 12.10 have Battle Lab).
    DefineUFunction(IsBattleLabModePlaylist)
    bool IsBattleLabModePlaylist() const;
    // The build's own: the tags of the places (biomes, points of interest) at Location, off the POI manager's grid.
    DefineUFunction(GetPoiGridTagsForLocation)
    FGameplayTagContainer GetPoiGridTagsForLocation(const FVector& Location) const;
    // 14.00+: set by the game mode's ApplyPlaylistDataTables from the game data's Default.Collections.Fishing.Enabled.
    DefineBitfieldUProperty(bFishingCollectionEnabled)
    static bool HasFishingCollectionEnabled() { return Member_bFishingCollectionEnabled.IsAvailable(); }
    // 14.60+, the same for Default.Collections.Character.Enabled. True without a row, which 15.00 hasn't.
    DefineBitfieldUProperty(bCharacterCollectionEnabled)
    static bool HasCharacterCollectionEnabled() { return Member_bCharacterCollectionEnabled.IsAvailable(); }
    // Makes Playlist the game state's, where the build keeps it. 3.5 to 6.00: CurrentPlaylistData, which replicates as
    // the pointer it is. From 6.01: CurrentPlaylistInfo's BasePlaylist, which FPlaylistPropertyArray::NetDeltaSerialize
    // (6.01 0xEF6450) sends to a connection whose last state has another PlaylistReplicationKey (every new connection
    // has none), so the key moves on for the players already in; no OverridePlaylist, as the match overrides none of
    // the playlist's own properties; and the match's overrides of its mutators' (FPlaylistPropertyArray::
    // SetPropertyOverrides: the party's custom match options, from MatchOptions). Epic's own store is stripped with
    // SetCurrentPlaylistId (6.01 has no writer of the three left but the game state's constructor, 0xBF8331, and the
    // client's read), so this is what the serializer and the readers need. False on a build before 3.5.
    bool SetCurrentPlaylist(UFortPlaylistAthena* Playlist);
    // Up to 5.21 the playlist's id is the game state's too (5.30 to 6.00 have none; 6.01's has it again, +0x115C).
    DefineUProperty(int32_t, CurrentPlaylistId)
    static bool HasCurrentPlaylistId() { return Member_CurrentPlaylistId.IsAvailable(); }
    // Whether the playlist's assets have loaded (LoadCurrentPlaylistData, then OnPlaylistDataLoadCompleted), or are
    // loading (from 4.2).
    DefineUProperty(bool, bPlaylistDataIsLoaded)
    DefineUProperty(bool, bPlaylistDataIsActivelyLoading)
    static bool HasPlaylistDataLoadState() { return Member_bPlaylistDataIsLoaded.IsAvailable() && Member_bPlaylistDataIsActivelyLoading.IsAvailable(); }
    // 5.30 0xBEC6C0: what a client does with a playlist that has replicated, and what the stripped server side did
    // after setting it (5.21's AFortGameModeAthena::OnGivenMatchAssignment, 0xBD59E0): the game state's values from it
    // (0xBD2710), then LoadCurrentPlaylistData (0xBD3AD0). 4.5's (0xA77500) and 5.0's (0xBC4050) do the same.
    DefineUFunction(OnRep_CurrentPlaylistData)
    // 6.01's, for CurrentPlaylistInfo (0xC1DFF0): on the server TeamCount is the playlist's MaxTeamCount, then
    // TotalFinalCountdownTime its FinalWinConditionTime and LoadCurrentPlaylistData (0xC185D0).
    DefineUFunction(OnRep_CurrentPlaylistInfo)
    // From 3.5; SetCurrentPlaylistId clears it (4.4 0xA922C0, 5.21 0xBD5CC7).
    DefineUProperty(bool, bStormReachedFinalPosition)
    static bool HasStormReachedFinalPosition() { return Member_bStormReachedFinalPosition.IsAvailable(); }

    // Gives the game state the playlist manager's playlist with that id (the world's game mode's PlaylistManager) and
    // loads it: CurrentPlaylistData, its values and LoadCurrentPlaylistData, whose end has the game mode's
    // OnPlaylistDataLoaded build the aircraft paths and apply the playlist's tables, then the playlist's additional
    // levels. Nothing when the game state has that playlist already, loaded or loading. The game's own on 3.5 to 4.5
    // (4.2 0xA592E0, 4.5 0xA7FF10); 5.0 to 5.21 inline it into AFortGameModeAthena::OnGivenMatchAssignment (5.21
    // 0xBD5CBA), and 5.30 strips it with that, so Core runs its steps there. From 6.01 the playlist goes into
    // CurrentPlaylistInfo: its BasePlaylist, with a new PlaylistReplicationKey so the connected clients get it too.
    void SetCurrentPlaylistId(int32_t PlaylistId);
    // The same with the playlist's name, which OnGivenMatchAssignment uses when the game mode has it (4.5 0xA800A0, a
    // function of its own that logs as the id's does; 5.21 0xBD5B68, inlined). Core's steps on every build.
    void SetCurrentPlaylistId(FName PlaylistName);
    // The playlist's additional levels stream in, on the server (21.40's name; 5.21 0xBE7080, which 5.30 strips):
    // AFortGameState::StartStreamingAdditionalPlaylistLevel with each one's package name.
    void StreamAdditionalPlaylistLevels();
    // "cheat spawnbosses" on 12.00 to 13.40 (Core's name): Solo's *_MANG levels, which have the bosses' and henchmen's
    // BP_MANG_Spawners, where the match's playlist brings none. Returns how many stream in; OutThere: how many it has.
    int32_t StreamBossLevels(int32_t& OutThere);
    // One of them is shown (its ULevelStreaming's OnLevelShown, bound in StreamAdditionalPlaylistLevels on 11.00+
    // Creative; Core's): the navigation system its config override made gets its navigation data.
    void OnAdditionalPlaylistLevelShown();
    static inline UFunction* AdditionalPlaylistLevelShownHandler = nullptr;
    DECLARE_FUNCTION(execOnAdditionalPlaylistLevelShown);
    // Whether every one of the game state's playlist's AdditionalLevels is in AdditionalPlaylistLevelsStreamed (true
    // with none, or no playlist; Core's name; 21.40 names none). 6.20's Deimos_Gameplay brings the island's navmesh
    // with it.
    bool HasStreamedAdditionalPlaylistLevels() const;
    // 3.5: the playlist's bIsLargeTeamGame, on the game state (the game mode's before 3.5, with bFiftyFiftySquadPlay,
    // which 3.5 dropped).
    DefineUProperty(bool, bIsLargeTeamGame)
    static bool HasLargeTeamGame() { return Member_bIsLargeTeamGame.IsAvailable(); }

    // 3.5: EAirCraftBehavior (1: OpposingAirCraftForEachTeam, 50v50's) and the aircrafts StartAircraftPhase spawns, one
    // per team in that behaviour. GetAircraftIndex (3.5.1 0x9E5750) maps a player state to its aircraft from them.
    DefineUProperty(uint8_t, AirCraftBehavior)
    DefineUProperty(TArray<AFortAthenaAircraft*>, Aircrafts)
    static bool HasAircrafts() { return Member_AirCraftBehavior.IsAvailable() && Member_Aircrafts.IsAvailable(); }
    static bool HasAirCraftBehavior() { return Member_AirCraftBehavior.IsAvailable(); }

    static bool HasWarmupCountdown() { return Member_WarmupCountdownStartTime.IsAvailable() && Member_WarmupCountdownEndTime.IsAvailable(); }

    // From 5.40: the list of the actors every map and compass shows (The Getaway's jewels, carriers, van spawners and
    // vans). Replicated; the actors register themselves with it on the server (AddActorToReplicationList).
    DefineUProperty(AFortSpecialActorReplicationInfo*, SpecialActorData)
    static bool HasSpecialActorData() { return Member_SpecialActorData.IsAvailable(); }
    static ptrdiff_t SpecialActorDataOffset() { return HasSpecialActorData() ? Member_SpecialActorData.GetOffsetChecked() : -1; }

    // The mutators that change the game state's answers (AFortAthenaMutator's bMutatesGameState), spawned by the
    // playlist's modifiers. The game state hears of each as its mutator observer (6.01 0xC19B80): on the authority
    // CurrentPlaylistInfo first gives the mutator the match's property overrides of its scope, then it joins this list,
    // which the game's own code walks for each answer (a new pawn's health and shield, 0xC0A540, its gravity, 0xC00510,
    // the fall damage, 0xC00470, the time of day at the match's start, 0xC27290, the items a death drops, 0xC26970).
    DefineUProperty(TArray<UObject*>, GameplayMutators)
    static ptrdiff_t GameplayMutatorsOffset() { return Member_GameplayMutators.IsAvailable() ? Member_GameplayMutators.GetOffsetChecked() : -1; }
    // 7.20 (CL-4727874) has no GameplayMutators: the game state's mutators are in its own mutator list component (a
    // default subobject, UFortMutatorListComponent::Mutators), which its code reads as it read the list (0xD70628).
    // GetGameplayMutatorList is whichever of the two lists the build has (null with neither).
    DefineUProperty(UFortMutatorListComponent*, MutatorListComponent)
    static bool HasMutatorListComponent() { return Member_MutatorListComponent.IsAvailable(); }
    TArray<UObject*>* GetGameplayMutatorList() const;
    // What the player controller's IFortInventoryOwnerInterface::OnPickupPreGiven / OnPickupPostGiven pass a pickup on to
    // (8.50 CL-6058028 slots 0x11E, 0xFE9080, and 0x11F): the mutators' FortGameStateAthena_OnPickupPreGivenToPlayer
    // (Endgame's captures a stone there, 0x10630C0) and its Post. Only where Finder::ResolvePickupGivenLive found them.
    static bool HasOnPickupGivenToPlayer();
    void OnPickupPreGivenToPlayer(AController* Controller, AFortPickup* Pickup);
    void OnPickupPostGivenToPlayer(AController* Controller, AFortPickup* Pickup);
    // 9.30+: the calendar's active event flags as the playlist loaded, which the intact LoadCurrentPlaylistData (9.30
    // 0x115DE50) copies from the seasonal event manager (0x115E55E) before it preloads their items
    // (UFortItemsForEventMapping::FindItemsForEvents, 0x115E589); 11.31's the same (0x15827A0: 0x1583091, 0x15830C6).
    DefineUProperty(TArray<FString>, ActiveEventNamesAtPlaylistLoad)
    static bool HasActiveEventNamesAtPlaylistLoad() { return StaticClass() && Member_ActiveEventNamesAtPlaylistLoad.IsAvailable(); }
    // The match's named weights for its loot rolls: the calendar events' (UFortItemsForEventMapping, 9.30's 14 Days of
    // Summer and 11.31's Winterfest unvaults), then the mutators' (21.40's game state asks them with
    // FortGameStateAthena_ModifyNamedWeights: 8.51's live event mutator, the Unvaulting's winner). Empty without any.
    void ModifyNamedWeights(TMap<FName, float>& NamedWeights) const;
    static void ModifyNamedWeights(const UObject* WorldContextObject, TMap<FName, float>& NamedWeights);
    // What Pawn's hit on a building earns, as the mutators have it: Creative's Harvest Multiplier (9.00+), and a team's or
    // class's. 21.40 names the mutators' side, FortGameStateAthena_AdjustResourcesEarned; the game state's own went with the
    // harvest it was called from (ABuildingSMActor::AttemptSpawnResources). As its neighbours do it (AdjustMaxWorldResource,
    // CL-10082788 0x133C120), the first mutator that answers is the last asked.
    void AdjustResourcesEarned(APawn* Pawn, float& ResourcesEarned);
    // The gravity a new pawn gets (7.30 CL-4834550 0xD4D100, which AFortGameModeAthena::FinishRestartPlayer, 0xD1A0B0,
    // asks before it gives a restarted player's pawn SetGravityJumpMultipliers): the first of the list's mutators that
    // answers, here its active gravity mutators. False when none does, or the build has none.
    // For a Pawn, where the build asks by pawn (Finder::ResolveGravityDataForPawnLive), its island's mutators come first.
    bool GetMutatorGravityData(FGravityMovementData& OutData, const APawn* Pawn = nullptr) const;
    // The health and shield a restarted player's pawn gets from the mutators (the game's own step at the end of
    // AFortGameModeAthena::RestartPlayer): Natives::AFortGameStateAthena_EvaluateHealthAndShieldMutators (21.40
    // 0x14900BDC0).
    bool EvaluateHealthAndShieldMutators(AController* Controller);
    // Sets the match's game difficulty from the playlist's mutator (AFortAthenaMutator_GameDifficulty). Core's name.
    void ApplyMutatorGameDifficulty();
    // Whether an active AFortAthenaMutator_HealthAndShield (6.01+) is in the mutator list: the playlists whose restart
    // step gives a new pawn its health and shield. Core's helper.
    bool HasActiveHealthAndShieldMutator() const;
    // From 6.30 (Food Fight's OpposingAirCraftForEachTeam): a bus path for each of the playlist's teams, in their order,
    // and the line between them, along which the Barrier mutator's wall stands. Replicated.
    DefineUStructArrayProperty(FAircraftFlightInfo, TeamFlightPaths)
    DefineUStructProperty(FAircraftFlightInfo, FlightPathMidLine)
    static bool HasTeamFlightPaths() { return Member_TeamFlightPaths.IsAvailable() && Member_FlightPathMidLine.IsAvailable(); }
    DefineUStructProperty(FGameplayMutatorEventData, MutatorEventData)
    static bool HasMutatorEventData() { return Member_MutatorEventData.IsAvailable(); }
    // The mutators' objects every client's mode HUD reads (replicated, a fast array): UBarrierWidgetBase's objective bars
    // (6.30 0x2EC2970) take the two AAthenaBarrierFlags from it.
    DefineUStructProperty(FGameplayMutatorObjectDataArray, MutatorObjectDataArray)
    static bool HasMutatorObjectDataArray() { return Member_MutatorObjectDataArray.IsAvailable() && FGameplayMutatorObjectData::StaticStruct(); }
    // Three replicated ints a mutator uses for its HUD (from 6.01; OnRep_MutatorGenericInt broadcasts
    // MutatorGenericIntegerUpdated). 6.31's Team Rumble (AFortAthenaMutator_TDM) keeps team 2's eliminations in _0 and the
    // other team's in _1 (its FortGameStateAthena_OnPostEarnedKill, 0xD3C1B0), and the eliminations that win in _2 (its
    // BeginPlay, 0xD32710). UTwoTeamScoreWidgetBase draws the two bars from them (0x2ECF5B0).
    DefineUProperty(int32_t, MutatorGenericInt_0)
    DefineUProperty(int32_t, MutatorGenericInt_1)
    DefineUProperty(int32_t, MutatorGenericInt_2)
    static bool HasMutatorGenericInts() { return Member_MutatorGenericInt_0.IsAvailable() && Member_MutatorGenericInt_1.IsAvailable() && Member_MutatorGenericInt_2.IsAvailable(); }
    static ptrdiff_t MutatorGenericInt0Offset() { return Member_MutatorGenericInt_0.IsAvailable() ? Member_MutatorGenericInt_0.GetOffsetChecked() : -1; }
    static ptrdiff_t MutatorGenericInt1Offset() { return Member_MutatorGenericInt_1.IsAvailable() ? Member_MutatorGenericInt_1.GetOffsetChecked() : -1; }
    // From 6.31 (ranked by the score playlists' win check in AFortGameModeAthena's Tick, 0xC99050): the best team's score
    // and its team.
    DefineUProperty(int32_t, CurrentHighScore)
    DefineUProperty(int32_t, CurrentHighScoreTeam)
    static bool HasCurrentHighScore() { return Member_CurrentHighScore.IsAvailable() && Member_CurrentHighScoreTeam.IsAvailable(); }
    // Whether a mutator keeps the match from giving XP (21.40 0x14901FD30), as a live event's does during its show: the
    // quest manager's CheckForXPTriggerOnStatEvent asks it. Its loop went from the client builds, the mutators' answer
    // stayed. Always false on a client and before 11.31.
    bool IsBlockingXP() const;
    // Whether a mutator of ContextActor's volume or of the match blocks building there (intact in the build). False where the
    // build has none that can.
    bool ShouldBlockBuilding(const AActor* ContextActor) const;
    // KillerPlayerState earned a kill: each active mutator of GameplayMutators hears of it (AFortAthenaMutator::
    // FortGameStateAthena_OnPostEarnedKill, with the player state's controller as 6.31 passes it). 21.40 names only the
    // mutators' side. By the naming of those virtuals (FortGameStateAthena_IsRespawningAllowed is what
    // AFortGameStateAthena::IsRespawningAllowed asks), the game state asks it. The caller is stripped from the client
    // builds with the server's kill handling. A player bot's kill, which has no player controller, is Team Rumble's by
    // AFortAthenaMutator_TDM::ScoreBotKill. Server only; nothing where the mutators' slot isn't found (before 6.31).
    void OnPostEarnedKill(AFortPlayerStateAthena* KillerPlayerState);
    // Whether the match brings its players back after they die. Reflected (and replicated) from 6.01; an unreflected
    // flag of the game state before (from 4.2). The game mode's OnPlaylistDataLoaded sets it when the loaded playlist's
    // RespawnType isn't None (6.02 0xBD3A03), and a mutator that respawns players by itself sets and clears it
    // (AFortAthenaMutator_Disco: set at BeginPlay, 0xC70B7D, then at each game phase step, 0xC92753). The game mode's
    // IsRespawningAllowed reads it.
    DefineBitfieldUProperty(bAllowRespawning)
    static bool HasAllowRespawning() { return Member_bAllowRespawning.IsAvailable(); }
    // The flag's byte in the game state and its bit in that byte; -1 and 0 on a build that doesn't reflect it.
    static ptrdiff_t AllowRespawningOffset() { return HasAllowRespawning() ? Member_bAllowRespawning.GetOffsetChecked() : -1; }
    static uint8_t AllowRespawningMask() { return HasAllowRespawning() ? Member_bAllowRespawning.GetByteMask() : 0; }
    // Core's log of what became of the match's property overrides, once the playlist's modifiers have registered (the
    // game mode's HandleCurrentPlaylistLoaded): for each, the mutator of its scope and the value its property has now,
    // or that no mutator of that scope spawned. Nothing to say on a match without overrides.
    void ReportPropertyOverrides() const;

    // From 7.40 (CL-5046157): the match's players with their squad and team, replicated (a fast array). It is the only
    // way a 7.40 client learns its squads: FGameMemberInfo::PostReplicatedAdd (0xDA3010) hands each new item to
    // HandleGameMemberAdded (0xD9AF80), which puts the player state with that MemberUniqueId into the game state's
    // native team and squad maps (+0x1278, +0x12C8; a player state that hasn't replicated yet waits in two maps by id,
    // and CheckAndAddMissedPlayerStatesToMaps, 0xDB2600, adds it when it comes). The full-screen map draws a squadmate's
    // marker, the player's own among them (0x10A3E40), only for a player state in the squad map's entry for the local
    // player's SquadId (0xD87BE0); 7.30 has no such array. The server's writer is stripped: of the 7.40 exe's code only
    // the game state's destructor (0xD73920) takes the array's address (+0x13B8, Members +0x1468), and the reflected
    // replication reads it, so the clients' maps stayed empty and no marker the player placed was drawn (CoreV2 #522).
    DefineUStructProperty(FGameMemberInfoArray, GameMemberInfoArray)
    static bool HasGameMemberInfoArray() { return Member_GameMemberInfoArray.IsAvailable() && FGameMemberInfo::StaticStruct(); }
    // The numbers of the teams in the match, replicated and in rising order. UFortMiniMapTeamIndicators' colour for an
    // enemy (7.40 0x1580E00, 11.31 0x2083450) is the entry of MinimapIconColorEnemy_MultiTeam at the enemy team's place
    // in this list without the player's own (one less for a team above it, hence the order), with 3 teams or more and a
    // colour for each; else every enemy has MinimapIconColorEnemy. Its writer is stripped: on 7.40, 8.51, 9.41, 10.40,
    // 11.21 and 11.31 only the constructor, the destructor and the getter (7.40 0xD891E0, 11.31 0x1573760) take its
    // address. On 11.21 (0x15292D0), 11.31 and 12.00 AFortAthenaMutator_SpecialEvent::ResetWinConditionProgressToZero
    // also clears the score of each team in it, so of none.
    DefineUProperty(TArray<uint8_t>, ActiveTeamNums)
    static bool HasActiveTeamNums() { return Member_ActiveTeamNums.IsAvailable(); }
    // Core's name (Epic's writer is not in the client builds): TeamNum into ActiveTeamNums, as a player or bot becomes a
    // game member. No team leaves the list again: the colours go by the place in it and by its length, so in a match of
    // many teams the enemies would change colour as the last few teams are left (11.00+: a dead bot is no member).
    void AddActiveTeamNum(uint8_t TeamNum);
    // 8.30's Reboot Vans (replicated): their places, states and cooldowns. The server's writer is stripped (only the game
    // state's constructor and destructor touch the array), so the clients had no vans on their map.
    DefineUStructProperty(FSpawnMachineRepDataArray, SpawnMachineRepData)
    static bool HasSpawnMachineRepData() { return Member_SpawnMachineRepData.IsAvailable() && FSpawnMachineRepData::StaticStruct(); }
    // The server's mesh network node for the clients (AFortGameSession's, 8.51 0x1541960 writes it).
    DefineUStructProperty(FMeshNetworkStatus, MeshNetworkStatus)
    static bool HasMeshNetworkStatus() { return Member_MeshNetworkStatus.IsAvailable() && FMeshNetworkStatus::StaticStruct(); }
    // The server's side of GameMemberInfoArray, stripped from the client builds (21.40 exports only the clients' side:
    // NotifyGameMemberAdded, NotifyGameMemberRemoved, FGameMemberInfo::PostReplicatedAdd and PreReplicatedRemove; the
    // name is Core's): PlayerState's item with its SquadId, TeamIndex and UniqueId. An item the player already has with
    // another squad or team is removed first, as the clients only hear of added and removed items. Nothing on a build
    // without the array, for a player state without a valid UniqueId, or when the player has no squad yet.
    void AddPlayerStateToGameMemberInfo(AFortPlayerStateAthena* PlayerState);
    // An item for the clients only, in team 0 and squad 0 (Core's name): each client's HandleGameMemberAdded then looks at
    // PlayerState again for its teammate markers (see UFortServerBotManagerAthena::OnBotConfigured), while no team or
    // squad map, the server's among them, lists it. RemovePlayerStateFromGameMemberInfo takes it out.
    void AddPlayerStateIndicatorToGameMemberInfo(AFortPlayerStateAthena* PlayerState);
    // The other way (Core's name; 21.40 names none): PlayerState's item out of the array, and out of the server's team
    // and squad maps through the item's own remove (FGameMemberInfo::PreReplicatedRemove). Nothing where the remove
    // wasn't found.
    void RemovePlayerStateFromGameMemberInfo(AFortPlayerStateAthena* PlayerState);

    // AFortGameStateAthena::GetAircraftIndex (11.00 CL-9562734 0x1323840): with OpposingAirCraftForEachTeam the player
    // state's team less the playlist's DefaultFirstTeam, else 0.
    int32_t GetAircraftIndex(const AFortPlayerStateAthena* PlayerState) const;
    // AFortGameStateAthena::GetAircraft (0x1323700): Aircrafts[AircraftIndex], null outside it.
    AFortAthenaAircraft* GetAircraft(int32_t AircraftIndex) const;
    // Epic's player bots (11.00+, Phoebe) aboard their team's aircraft, as PlacePlayersInAircraft boards the players
    // (Core's name for the bots' half of it; 21.40's is UAthenaAIServicePlayerBots::PlacePlayerBotsInAircraft(const
    // TArray<AFortAthenaAircraft*>&), 0x1536BAA40, whose caller is compiled out of the client). 11.x-13.00 have no
    // UAthenaAIServicePlayerBots (their bot manager is UFortServerBotManagerAthena, whose PlayerBots only a finder
    // locates), so it stays here, walking the bot controllers. Nothing where the build has no native bots.
    void PlaceBotsInAircraft();
    // As the drop ends, Epic's player bots still aboard leave through their own UFortAthenaBTService_JumpOffBus, as
    // OnAircraftExitedDropZone forces the players out (Core's name; 21.40's is UAthenaAIServicePlayerBots::
    // ForceAllExitAircraft, kept beside PlaceBotsInAircraft). Nothing where the build has no native bots.
    void JumpBotsOffAircraft();
    // The bots' squads where they leave the warmup without a bus (PlaceBotsInAircraft gives them theirs otherwise): each in
    // its team's squad and the squad's map. How many are in the map.
    int32_t AddBotsToSquads(const TArray<AActor*>& Bots);

    // The playlist's timer (replicated): the server world time it runs out, -1 while none runs. Each client's
    // OnRep_PlaylistEndTime (12.50 0x1979F20, nothing on the authority) runs its own one-second countdown from it and
    // broadcasts FinalCountdownStarted/Tick/Finished over the last TotalFinalCountdownTime seconds, which the LTM
    // countdown widgets (ULTMCountdownWidgetBase, Operation: Payload's UraniumRoundCountdown) show.
    DefineUProperty(float, PlaylistEndTime)
    // AFortGameStateAthena::StartPlaylistTimer(float AmountOfTime, bool bUseExistingTimer), intact on the server where
    // the build has it (12.50 0x1984230, found by its log line): PlaylistSecondsRemainingCount and PlaylistEndTime from
    // AmountOfTime (the playlist's TimedWinConditionTime when it is 0 or less). 12.50's callers: the game mode's timed
    // win condition (0x1984180) and AFortAthenaMutator_SpecialEvent::SetMatchTime (0x1B05410).
    static bool HasPlaylistTimer();
    void StartPlaylistTimer(float AmountOfTime, bool bUseExistingTimer);
    // The timer's callback, each second (21.40 0x149030220): it ends a timed match. Stripped from 12.50 on
    // (HookCallSites); 12.00 has Epic's body (0x1806790).
    void OnServerPlaylistTimerLooped();
    // The seconds left when it was paused, as the match ended or by a mutator; -1 while it runs.
    DefineUProperty(float, SafeZonePauseTime)
    // 21.40's AFortGameStateAthena::StopPlaylistTimer (0x14903F0B0); 12.50 inlines it into EndPlay (0x1961E79).
    void StopPlaylistTimer();

    // From 6.20: AddManagedCharacterMovementComponent and RemoveManagedCharacterMovementComponent hand a character's
    // movement to the active AI mutator before AFortGameState's own list; the mutator's two are stripped, and their
    // calls go to Core's (AFortAthenaMutator_AI). Left alone on builds without them or that keep the mutator's.
    static void HookCallSites();
    // 16.00 (CL-15685441): the calls of SetSafeZoneTimerPaused, whose body (0x42DEE9C) lost its last line, the indicator's
    // OnSafeZoneTimerPauseChanged, with the empty function. Only where AFortSafeZoneIndicator::bPhaseTimesMissing.
    static void HookSafeZoneTimerPause();
};
