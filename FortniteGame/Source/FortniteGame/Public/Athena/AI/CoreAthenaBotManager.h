#pragma once

#include "Athena/AI/CoreAthenaBotController.h"
#include "Engine/EngineBaseTypes.h"
#include "Math/Vector.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

#include <cstdint>

class ABuildingContainer;
class AAthenaBarrierObjective;
class AAthenaCapturePoint;
class AFortAthenaSupplyDrop;
class AController;
class FCoreAthenaBotManager;
class AFortAthenaAircraft;
class AFortGameModeAthena;
class AFortGameStateAthena;
class AFortPawn;
class AFortPickup;
class AFortPlayerControllerAthena;
class AFortPlayerPawnAthena;
class AFortPlayerStateAthena;
class UFortPlaylistAthena;
class UFortItemDefinition;
class APawn;
class UFortWeaponItemDefinition;
class UObject;
struct FGameplayTagContainer;

// The admin panel's player bot settings (Core-Backend's bots block, sent with the warmup answer: {count, level, health,
// shield, quests, fights, teams, noFill}, or null when "Force player AIs" and "Fill players' teams with bots" are off).
struct FCoreAthenaBotSettings
{
    // "Force player AIs": the bots on teams of their own (0 with the toggle off).
    int32_t Count = 0;
    int32_t Level = 5;
    float StartingHealth = 100.0f;
    float StartingShield = 0.0f;
    bool bEliminationsCountForQuests = true;
    // "Bot vs bot fight chance (%)": how often a bot takes on another bot it sees (doubled, up to 100, late in a match).
    int32_t BotFightChance = 30;
    // "Fill players' teams with bots" (separate from Force player AIs): in duos and squads, the empty places on a team of
    // players whose party fills are bots'. NoFillAccounts: the match's players whose party doesn't (the party leader's
    // matchmaking ticket's player.option.fillTeam=false, Squad Fill on No Fill), whose teams get none.
    bool bFillPlayerTeams = false;
    TArray<FString> NoFillAccounts;
};

// A weapon, ammo or healing item pickup lying on the floor, as the bots' loot search sees it (refreshed every few
// seconds).
struct FCoreAthenaBotLoot
{
    TWeakObjectPtr<AFortPickup> Pickup;
    FVector Location;
    bool bWeapon = false;
    bool bConsumable = false;
    // An objective the mode puts on the map and the compass for every player: an Endgame Infinity Stone not yet
    // captured (CoreV2 #650). The bots go for it before anything else they would pick up.
    bool bObjective = false;
};

// A chest or ammo box the bots can search (21.40's _Loot looks for containers too; 8.30's bots didn't loot).
struct FCoreAthenaBotContainer
{
    TWeakObjectPtr<ABuildingContainer> Container;
    FVector Location;
    bool bChest = false;
};

// A supply drop (or llama) not opened yet; bLanded once it hasn't moved between two looks.
struct FCoreAthenaBotSupplyDrop
{
    TWeakObjectPtr<AFortAthenaSupplyDrop> SupplyDrop;
    FVector Location;
    bool bLanded = false;
};

// Food Fight's mascot of a team, once it can be damaged (its barrier is down).
struct FCoreAthenaBotMascot
{
    TWeakObjectPtr<AAthenaBarrierObjective> Mascot;
    FVector Location;
    uint8_t TeamNum = 0;
};

// One of Disco Domination's dance floors that is up.
struct FCoreAthenaBotCapturePoint
{
    TWeakObjectPtr<AAthenaCapturePoint> CapturePoint;
    FVector Location;
};

// A place bots land at (21.40's _SelectNextPOI): a named location (an AFortPoiVolume tagged Athena.Location.POI.*) or a
// cluster of chests, with its loot (chests, and a share of the floor weapons), its room (one bot for each gun it has:
// its floor weapons and its chests) and the bots sent there.
struct FCoreAthenaBotLandingSpot
{
    FVector Location;
    float Radius = 6000.0f;
    FString Name;
    float Loot = 0.0f;
    int32_t Room = 0;
    int32_t Bots = 0;
};

// Core's backport of Epic's UFortServerBotManagerAthena (8.30: the game mode's ServerBotManager, which registers each
// bot's controller, puts it on a team and handles its death), with 21.40's AFortGameModeAthena bot functions
// (PlaceBotOnTeam, AddToAliveBots, RemoveFromAliveBots, CheckWinConditionLastManStanding) for the bots' share of the
// match's counts. Not a UObject (3.0 has no such class): one per Battle Royale game mode, updated every frame by its
// tick function while the match has bots (SetTickEnabled).
//
// Bots only exist on builds without Epic's own (every build before 8.30, which has AFortAthenaAIBotController): a build
// with native player bots never uses this backport (HasNativePlayerBots). They're off unless the admin panel's "Force
// player AIs" (bots on teams of their own) or "Fill players' teams with bots" (bots in the empty places of players' teams
// in duos and squads, PlayerTeamSlots) is on. The second is for every build: on one with native player bots it is the
// native system's to do, which Core doesn't drive yet, so this backport leaves it alone there too.
//
// The manager's tick function: the bots think every frame, as 8.30's do in their AAIController's components (the
// behaviour tree's and the path following's tick functions). Registered with the match's persistent level while the
// match has bots, in TG_PrePhysics as an actor's tick is (FCoreAthenaBotManager::SetTickEnabled).
class FCoreAthenaBotManagerTickFunction : public FCoreTickFunction
{
public:
    FCoreAthenaBotManager* Target = nullptr;

    void ExecuteTick(float DeltaTime) override;
    FString DiagnosticMessage() const override;
};

class FCoreAthenaBotManager
{
public:
    // A squad's most players in Battle Royale's playlists (the playlists' MaxPartySize, the squad bar's four).
    static constexpr int32_t MaxSquadSize = 4;

    // Starts the manager for a Battle Royale game mode (FinishWorldInitialization): it waits for the backend's settings.
    static void Create(AFortGameModeAthena* GameMode);
    static FCoreAthenaBotManager* Get();

    // Tells the backend a bot's id and name, for its account service. The squad bar's portrait (UAthenaPlayerInfoBase::
    // AttachToPlayerState -> UpdateIconAvatarSocialUser, 15.30 0x59597A0) is set by an action queued on the social user of the
    // player state's UniqueId, which runs only once the account service has answered that id (USocialUser::
    // TryBroadcastInitializationComplete, 15.30 0x111A140, wants its FOnlineUser); the icon then shows the player state's
    // HeroType (UFortSocialAvatarIcon::InitializeSocialUser, 0x5CC5670). Epic's bots had real accounts' ids.
    static void ReportBotAccount(const FString& Id, const FString& Name);

    // Whether Core runs the build's own Phoebe player bots instead of the backport (none yet; see the definition).
    static bool HasNativePlayerBots();
    // A sandbox playlist (11.00+): Creative-mode ones (12.00's Playlist_BattleLab: bEnableCreativeMode, GameType Creative,
    // players pick their own teams, bots come from Bot Grenades), one with a single team, or a special event each player plays
    // alone. Epic gave them no player bots and no bots mutator. What it is ("a Creative-mode playlist", "one team"), or null for any other.
    static const wchar_t* SandboxPlaylistKind(const UFortPlaylistAthena* Playlist);
    // Epic's own bots (11.00+): whether Force player AIs may still put Epic's Phoebe on this match (the backend's settings
    // haven't answered yet, or they have it on and ForceNativeBots hasn't run). Until then the game mode makes no server
    // bot manager without a mutator, so a forced mutator still finds none and gets its own.
    bool IsNativeBotsForcePending() const { return !bNativeBotsSettled && (!bHasSettings || bSettingsEnabled); }
    // For a mode that sets its match up first (Impossible Escape): the forced bots, if the match has any.
    void PlaceNativeBotsAtStart();
    // Why a match whose playlist places none of Epic's bots has no player bots, for the log. ForceNativeBots says its own.
    void LogNoNativeBots(const UFortPlaylistAthena* Playlist) const;
    // Where Core runs them: the bot controller hears its pawn's death (AFortAthenaAIBotController::BindPossessedPawnDied),
    // for the game mode, whose translation unit can't include the controller's header (its AAIController is
    // AI/FortAIGoalManager.h's).
    static void BindNativeBotPawnDied(AController* Controller, AFortPawn* Pawn);
    // The same for a new pawn the game mode spawns the bot (its respawn, 13.00 0x1A98410, calls RestartPlayer): it hears of it
    // the tick after, once it has possessed it (AFortAthenaAIBotController::NotifyPawnLoaded).
    static void NotifyNativeBotRestarted(AController* Controller);

    // The server process's reads from files and page faults so far (FCoreProcessIo), for the slow-frame lines (#427).
    using FProcessIo = FCoreProcessIo;
    static FProcessIo ProcessIo();

    // The backend's settings, from each warmup answer (null: off). bMatchPlaylist: the report was made with the match's
    // playlist in, so the answer is for its mode; one from before the match's assignment is for no match.
    void SetSettings(bool bEnabled, const FCoreAthenaBotSettings& InSettings, bool bMatchPlaylist);
    // The players a warmup answer was for (the report's accountIds): the backend has said whether their party fills, so
    // their teams may take bots (PlayerTeamSlots). CoreV2 #330.
    void SetFillAnswered(const TArray<FString>& AccountIds);
    // Whether a warmup answer has covered the player and their party plays with Fill: their squad may take bots.
    bool IsFillPlayer(const FString& AccountId) const;
    const FCoreAthenaBotSettings& GetSettings() const { return Settings; }
    // Bot names and registered players (CoreV2 #446): the names bots take first this match (the first CheckedBotNames of
    // its shuffled order of the list), which the warmup report asks the backend about until it answers; and
    // the backend's answer, the ones a registered account has as its display name (compared without case). A backend
    // from before it answers nothing, and the bots then only pass over the names of the players in the match.
    TArray<FString> CandidateBotNames();
    static constexpr int32_t CheckedBotNames = 160;
    bool HasTakenBotNames() const { return bHasTakenBotNames; }
    void SetTakenBotNames(const TArray<FString>& Names);
    bool IsEnabled() const { return bEnabled; }
    // Whether the warmup keeps its full length (CoreV2 #256): the bots come in over it, one at a time, so the game's early
    // countdown (15 s once the match's players are all in) would leave them no room. Bots on (the backend's bots block).
    bool ShouldKeepFullWarmup() const { return bEnabled; }
    // Once a frame, from the manager's tick function: from when the backend turns the match's bots on (SetSettings)
    // until the match ends, or until the bots are off and gone.
    void Tick();
    // Registers or unregisters the manager's tick function with the match's persistent level. Where the build's
    // FTickFunction registration isn't found (FTickFunction::ResolveNatives), a looping timer on the world's timer
    // manager runs the update instead.
    void SetTickEnabled(bool bTickEnabled);

    // The bots still in the match (riding the aircraft, falling or on the ground), and on a playlist that brings its
    // players back those waiting to respawn (CoreV2 #432), as the game mode keeps a respawning player among its alive
    // players.
    int32_t GetAliveBotCount() const;
    bool HasAliveBots() const { return GetAliveBotCount() > 0; }
    // A playlist's grant to every player (the give-items mutators) for each bot in the match: the bots given it.
    int32_t GiveItemToBots(UFortItemDefinition* Definition, int32_t Count, bool bInfiniteAmmo = false);
    // A playlist's removal of an item from every player (AFortAthenaMutator_LoadoutSwap::RemoveItems) for each bot in the
    // match: the bots that held it.
    int32_t RemoveItemFromBots(UFortItemDefinition* Definition);
    // The playlist's team size (1 solo, 2 duos, 4 squads, 20 Teams of 20, 50 50v50), and a bot's teammates still in the
    // match: its squad's, in a large team game.
    int32_t GetTeamSize() const { return FMath::Max(PlaylistTeamSize, 1); }
    // A squad's most players: the team's, up to 4.
    int32_t GetSquadSize() const { return FMath::Min(GetTeamSize(), MaxSquadSize); }
    // A large team game (Teams of 20's five teams of 20, 50v50's two sides of 50): each team is several squads, the bots
    // fill the playlist's teams in squads, players' teams too, and a bot plays with its squad. 50v50 kept its bots on a
    // side of their own while it was paused, so with one player in, all of them went to the other side (50 bots, the
    // player's side empty) and "Fill players' teams with bots" gave the player's squad none: no bot teammates at all.
    bool HasSquadsInTeams() const { return GetTeamSize() > MaxSquadSize && PlaylistTeams >= 2; }
    TArray<FCoreAthenaBotController*> TeammatesOf(const FCoreAthenaBotController* Bot) const;
    // A bot's teammates who are players (a bot on a player's team, "Fill players' teams with bots"; in a large team game,
    // in a player's squad): their pawns, of the ones still in the match.
    TArray<AFortPlayerPawnAthena*> PlayerTeammatesOf(const FCoreAthenaBotController* Bot) const;
    // The eliminated ones of them who are still connected (a Reboot Van brings them back, 8.30+).
    TArray<AFortPlayerControllerAthena*> EliminatedPlayerTeammatesOf(const FCoreAthenaBotController* Bot) const;
    // The map marker a player teammate of the bot placed (AFortPlayerStateAthena::MapIndicatorPos or, from 8.20, one
    // OnSquadMarkerAdded was told of; the squad's marker on the map and compass: in a large team game, a player of the bot's squad), the one nearest the bot when several
    // have one: its world X and Y, and the player's name. False when none has one.
    bool GetSquadMapMarker(const FCoreAthenaBotController* Bot, const FVector& From, FVector& OutLocation, FString& OutPlayer) const;
    // 8.20+: a player placed or took back a marker of type Location (UAthenaMarkerComponent's server functions).
    void OnSquadMarkerAdded(AFortPlayerStateAthena* MarkerOwner, int32_t InstanceID, const FVector& Location);
    void OnSquadMarkerRemoved(const AFortPlayerStateAthena* MarkerOwner, int32_t InstanceID);
    // A teammate standing, as the game counts one for DBNO: any pawn on the bot's team (not just its squad), a bot's or a
    // player's, neither down nor dead.
    bool HasStandingTeammate(const FCoreAthenaBotController* Bot) const;
    // The player an eliminated bot spectates (SpectateOnDeath's PlayerToSpectateOnDeath, 3.3 0xA31650): its eliminator,
    // while that is a player (not a bot) still in the match; null otherwise (CoreV2 #255: no fallback to a teammate or
    // anyone alive, so the dead bots don't pile onto the last player).
    AFortPlayerStateAthena* FindPlayerToSpectate(const FCoreAthenaBotController* Bot, AFortPlayerStateAthena* KillerState) const;
    // Whether a bot that keeps a players' team in is still in the match on Team (the team isn't out while one is): one in
    // its players' empty places, or in a large team game any bot of the team.
    bool HasPlayersTeamBotsLeft(uint8_t Team) const;
    // The bot whose pawn or player state this is, or null.
    FCoreAthenaBotController* FindBot(const UObject* PawnOrPlayerState) const;
    static bool IsBotPawn(const UObject* Object);

    // The bots a player eliminated (AFortGameModeAthena's match results add them to the player's kills).
    static int32_t BotKillsOf(const AFortPlayerStateAthena* PlayerState);
    // A player's elimination of a bot (Core's or Epic's): the bots they eliminated, their KillScore (OnRep_Kills, the HUD's
    // count; the match results set it again from the same counts) and their team's TeamKillScore.
    static void AddBotKill(AFortGameModeAthena* GameMode, AFortPlayerStateAthena* KillerState);
    // Battle Royale's quests: whether a Kill event against Target counts (the "bot eliminations count for quests" setting),
    // and the note that the game sent one of the kill events (Kill, KillContribution or TeamKill, the Type) for it
    // (UFortQuestManager's stat events).
    static bool ShouldCountQuestEvent(const UObject* Target);
    static void NoteNativeKillEvent(const UObject* Target, uint8_t Type);
    static bool HasNativeKillEvent(const UObject* Target, uint8_t Type);
    // Whether the bus hasn't left yet (the warmup island, where eliminations don't count).
    static bool IsWarmup();
    // A kill event's tags for a bot's elimination, as the game's kill event has them for a player's (3.1's
    // AFortGameModeZone::Killed, 0xB5E890): the bot's own tags (its pawn's, and its hero's class,
    // Homebase.Class.IsCommando...) for the target, the killer's weapon's (Weapon.Ranged.shotgun...) for the source.
    static void AddKillEventTags(const UObject* Target, AController* Killer, FGameplayTagContainer& TargetTags, FGameplayTagContainer& SourceTags);

    // Core's death handler took a player out (AFortPlayerControllerAthena::OnPawnDied): whether the game's own win check
    // must be kept from running (bots still in the match), and the bots' recount and win check after it.
    bool ShouldHoldNativeWinCheck() const;
    // Keeps the win check of the RemoveFromAlivePlayers call that follows from running while bots are in the match; the
    // next recount (OnPlayerRemoved, or ReleaseNativeWinCheck without a win check) puts the counts right.
    void HoldNativeWinCheck(AFortGameStateAthena* GameState, bool bSquadPlay);
    void ReleaseNativeWinCheck();
    // The team win, where the build's own pawn-death handler reads the team's place from TeamsLeft just before the removal
    // (up to 1.9): each team's bots are counted into TeamAlivePlayers until the next recount, so the removal takes a team
    // off TeamsLeft only once its bots are out too.
    void HoldNativeTeamWinCheck();
    // An Endgame match (8.50's AFortAthenaMutator_Ashton): its mutator decides the win, so the bots' check stands aside.
    bool IsMutatorControlledMatch() const;
    // 21.40's game mode counts its AliveBots into TeamAlivePlayers (it keeps no other count per team); Core's stays the
    // players' (the game's own win check reads it). Endgame's win (its CheckWinConditionOnPlayerRemoval) is a side with
    // nobody in TeamAlivePlayers, so while it is asked each team's bots in the match are counted in, and taken out
    // again after. Does nothing without a manager.
    class FScopedTeamAliveBots
    {
    public:
        explicit FScopedTeamAliveBots(const FCoreAthenaBotManager* Manager);
        ~FScopedTeamAliveBots();
        FScopedTeamAliveBots(const FScopedTeamAliveBots&) = delete;
        FScopedTeamAliveBots& operator=(const FScopedTeamAliveBots&) = delete;

    private:
        TWeakObjectPtr<AFortGameModeAthena> GameMode;
        TArray<int32_t> Added;
    };
    // The finisher's pawn, its weapon and the death cause are the elimination's, for the win it may end the match with.
    // Also for a player who left (the game's Logout took them out): AFortGameModeAthena::HandlePlayerStateDestroyed's,
    // the tick after, with none.
    void OnPlayerRemoved(AFortPlayerStateAthena* KillerState, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause);
    // Core's death handler kept a player in the match to respawn (a playlist that brings its players back): a bot that
    // eliminated them counts the kill, as it does one who is out (OnPlayerRemoved). No recount and no win check: the
    // player is still in.
    void OnRespawningPlayerKilled(AFortPlayerStateAthena* KillerState);
    // A player changed teams (Playground's team switching, seen by the game mode as the switch's death is handled): the
    // counts and the teams the match has had, with no win check, as the game's PreTeamChange takes the player out
    // without one and its PostTeamChange puts them back on the new team.
    void PostTeamChange();

    // Server: the enemies a bot can fight, and the loot it can take (shared by every bot each tick).
    const TArray<TWeakObjectPtr<AFortPawn>>& GetEnemyPawns() const { return EnemyPawns; }
    // The world's AI pawns that are alive (AFortAIPawn: 6.20-6.22's Cube Monsters, Deimos_Fiend and Deimos_Brute), for a
    // bot to fight back at one hostile to it (IsHostileTo). Empty where a match has none, and where the build has no
    // UFortKismetLibrary::GetTeamAffiliation to ask the attitude with.
    const TArray<TWeakObjectPtr<AFortPawn>>& GetMonsterPawns() const { return MonsterPawns; }
    // The game's own attitude (UFortKismetLibrary::GetTeamAffiliation) of a bot's pawn towards Other is Hostile.
    static bool IsHostileTo(const AFortPawn* BotPawn, const AFortPawn* Other);
    const TArray<FCoreAthenaBotLoot>& GetLoot() const { return Loot; }
    // What a bot's look for enemies or loot took, for the summary.
    void AddPerceptionTime(double Seconds) { PerceptionMsSum += Seconds * 1000.0; }
    void AddLootSearchTime(double Seconds) { LootSearchMsSum += Seconds * 1000.0; }
    void AddMovementTime(double Seconds) { MovementMsSum += Seconds * 1000.0; }
    double GetMovementSeconds() const { return MovementMsSum / 1000.0; }
    void AddFightTime(double Seconds) { FightMsSum += Seconds * 1000.0; }
    void ForgetLoot(AFortPickup* Pickup);
    // The island's unsearched chests and ammo boxes, and a container a bot searched (its loot is looked for next tick).
    const TArray<FCoreAthenaBotContainer>& GetContainers() const { return Containers; }
    void OnContainerSearched(ABuildingContainer* Container);
    const TArray<FCoreAthenaBotSupplyDrop>& GetSupplyDrops() const { return SupplyDrops; }
    void OnSupplyDropOpened(AFortAthenaSupplyDrop* SupplyDrop);
    // The bots on their way to a supply drop.
    int32_t CountBotsGoingFor(const AFortAthenaSupplyDrop* SupplyDrop) const;
    // Food Fight's two mascots while they can be damaged; empty before the barrier is down and in every other mode.
    const TArray<FCoreAthenaBotMascot>& GetMascots() const { return Mascots; }
    // Disco Domination's floors that are up, and a team's bots on one or on their way to it.
    const TArray<FCoreAthenaBotCapturePoint>& GetCapturePoints() const { return CapturePoints; }
    int32_t CountBotsAtCapturePoint(const AAthenaCapturePoint* CapturePoint, uint8_t TeamNum) const;
    // The Getaway's players who carry a jewel (a bot can't, see UpdateJewelCarriers), and the bots after one of them.
    const TArray<TWeakObjectPtr<AFortPawn>>& GetJewelCarriers() const { return JewelCarriers; }
    int32_t CountBotsAfterCarrier(const AFortPawn* Carrier) const;
    // Navigation for the bots (Core's UAthenaNavSystem): whether the invoker navmesh is up.
    bool HasNavigation() const { return bHasNavigation; }
    AFortGameModeAthena* GetGameMode() const;
    // The next safe zone (its centre and radius, 0 for the last circle), when there is one.
    bool GetSafeZone(FVector& OutCenter, float& OutRadius) const;
    // Food Fight's barrier stands between the two spots.
    bool IsBehindBarrier(const FVector& From, const FVector& To) const;
    // To, or while the barrier is in the way the spot on From's side of it across from To.
    FVector KeepToSideOfBarrier(const FVector& From, const FVector& To) const;
    // The storm circle as it is now, when there is one.
    bool GetCurrentSafeZone(FVector& OutCenter, float& OutRadius) const;
    // When the storm finishes closing in on the next safe zone (the indicator's SafeZoneFinishShrinkTime, world
    // seconds), -1 when unknown.
    float GetSafeZoneFinishShrinkTime() const;
    // The storm's damage a second to a bot pawn outside the circle that the game's storm doesn't reach: the game mode's
    // GE_OutsideSafeZone worked out at the circle's level for Pawn, Core's stand-in where it can't be.
    float GetStormDamagePerSecond(const AFortPawn* Pawn) const;
    // A random spot on the ground near Around (a trace down from the sky), or false.
    bool FindGroundNear(const FVector& Around, float Radius, FVector& OutLocation) const;
    // A random warmup spot (a FortPlayerStartWarmup, where players respawn on the warmup island), or false.
    bool GetWarmupSpot(FVector& OutLocation) const;
    uint8_t TeamOfPawn(const APawn* Pawn) const;
    // The POIs (the landing spots, from the world's AFortPoiVolumes and its chest clusters, gathered at the bus): 21.40's
    // UFortAthenaAIBotEvaluator_SelectNextPOI::FindNextBestPOI, the best spot near From the bot hasn't been to, with
    // loot left and inside the next safe zone (-1: none); the spot Location is in (-1: none); and a spot by its index.
    int32_t FindNextBestPOI(const FVector& From, const TArray<int32_t>& Visited) const;
    int32_t FindPOIAt(const FVector& Location) const;
    const FCoreAthenaBotLandingSpot* GetPOI(int32_t Index) const;
    // How many bots are heading for Target (FCoreAthenaBotController::Investigate), other than Except.
    int32_t CountHuntersOf(const AFortPawn* Target, const FCoreAthenaBotController* Except) const;
    // The bots that fight Target, look for it or head for it.
    int32_t CountBotsAfter(const AFortPawn* Target, const FCoreAthenaBotController* Except) const;
    // The game's MakeNoiseEventAtLocation, to Core's bots on other teams than the noise maker's within MaxRange.
    void ReportNoise(ECoreAthenaBotNoise Noise, AFortPawn* NoiseMaker, float MaxRange, const FVector& NoiseLocation, float Now);
    // UFortGameplayAbility_RangedWeapon's MakeNoiseEvent for a shot of Weapon.
    void ReportFiringNoise(AFortPawn* NoiseMaker, UFortWeaponItemDefinition* Weapon, float Now);
    // AFortGameplayEffectDeliveryActor::DoExplosion's noise, as OnExplodedDelegate tells that Actor exploded.
    void ReportExplosionNoise(AActor* Actor);
    // The grenades and the like thrown and not long gone, and whether one can still go off.
    const TArray<TWeakObjectPtr<AActor>>& GetThrownExplosives() const { return ThrownExplosives; }
    static bool IsLiveExplosive(AActor* Projectile);
    // The battle bus while it flies (found when the aircraft phase starts).
    AActor* GetAircraft() const { return reinterpret_cast<AActor*>(CurrentAircraft.Get()); }
    // The aircraft a team's bots ride (AFortGameStateAthena::GetAircraftIndex's), DefaultAircraft where there is one bus.
    static AFortAthenaAircraft* AircraftOfTeam(AFortGameStateAthena* GameState, uint8_t Team, AFortAthenaAircraft* DefaultAircraft);

    // A bot's shot hit Victim (a bot's or a player's pawn): its shield, then its health; at 0 it dies, the bot's
    // elimination (AFortPawn::ForceKill with the bot's controller).
    void ApplyBotDamage(FCoreAthenaBotController* Attacker, AFortPawn* Victim, float Damage, UFortWeaponItemDefinition* Weapon);
    // Whether a bot's hit on Victim goes the game's way (its damage effect): a player's pawn always; a bot's in a solo
    // playlist (in team playlists Core's damage downs bots while a teammate stands).
    bool UsesGameDamage(const AFortPawn* Victim) const;
    // Whether Victim takes no damage as the game's own damage leaves it (CoreV2 #252): bCanBeDamaged off (the warmup
    // island, a dead pawn), the god cheat's bIsInvulnerable, or its player's "unlimitedhealth" cheat (the cheat
    // manager's bUnlimitedHealth).
    static bool IsInvulnerable(AFortPawn* Victim);
    // Whether a player was hurt by someone in the last few seconds (RefreshEnemies; the storm's damage doesn't count).
    bool WasPlayerHurt(const AFortPawn* Player, float Now) const;
    // A bot hit Victim (LastBotAttackerOf).
    void NoteBotHit(FCoreAthenaBotController* Attacker, AFortPawn* Victim);
    // The player state of the bot that last hit Pawn, in the last few seconds, or null.
    AFortPlayerStateAthena* LastBotAttackerOf(const AFortPawn* Pawn) const;

    // DBNO timing (CoreV2 #233): seconds since Pawn was knocked down, tracked for every downed pawn (player or bot) in
    // RefreshEnemies, so a bot gives a knocked enemy a few seconds before thirsting it; a large number when it isn't down.
    float DBNODownedElapsed(const AFortPawn* Pawn, float Now) const;
    // The distance to the nearest standing squadmate of Downed (same team, and same squad in a large team game), neither
    // DBNO nor dead: who could revive it. FLT_MAX when no one can. A bot holds off thirsting while a revive could happen.
    float NearestStandingSquadmateDistance(const AFortPawn* Downed) const;
    // Players and bots still in the match (the HUD's players-left count), for the late-game check.
    int32_t PlayersLeft() const;

    // A bot's pawn died (FCoreAthenaBotController::Tick saw it): its place, the kill, the counts and the win check.
    void RemoveFromAliveBots(FCoreAthenaBotController* Bot, AFortPlayerStateAthena* KillerState);

    static FCoreAIBotSkills SkillsForLevel(int32_t Level);

    // The assets the manager kept loaded for the match's bots (HoldAsset) are let go with it.
    ~FCoreAthenaBotManager();

private:
    explicit FCoreAthenaBotManager(AFortGameModeAthena* InGameMode);

    // The bots' assets, loaded in the background (CoreV2 #427). Each was a synchronous load in the frame that first used it:
    // a bot coming onto the warmup island loaded its outfit's parts and its pickaxe there and then, 0.4 to 1.6 s of a frame
    // on a host PC, about once a second for the whole warmup. Instead each load goes to the asset manager's
    // FStreamableManager (UKismetSystemLibrary::LoadAsset, the Blueprint "Async Load Asset": off the game thread, its
    // objects' post-load spread over frames), and the world's latent action manager resumes it on the game mode
    // (HandleBotAsyncLoadComplete) once it is in. Where the build has no such function, everything loads as before.
    struct FBotLoadoutLoad
    {
        int32_t Id = 0;
        FCoreAthenaBotLoadout Loadout;
        // Loads not done yet, and the assets asked for in all.
        int32_t PendingLoads = 0;
        int32_t Assets = 0;
        float StartTime = 0.0f;
        // When it was asked for, and when its last load finished (for the first bots' log line).
        // FPlatformTime::Seconds.
        double Started = 0.0;
        double Loaded = 0.0;
    };
    struct FAsyncLoadRequest
    {
        // The loadout it is for (0: the bots' shared assets, PreloadBotAssets).
        int32_t LoadoutId = 0;
        FString Path;
        // An outfit's specialization: its character parts load next.
        bool bSpecialization = false;
        // Kept loaded for good (the emotes' montages, as the emotes are), not just for the match.
        bool bKeepLoaded = false;
    };
    static bool CanLoadAsync();
    static void AddAsyncLoadHandler();
    DECLARE_FUNCTION(execHandleBotAsyncLoadComplete);
    // Asks for Path in the background (one already loaded is only held). False when it couldn't be asked for.
    bool RequestAsyncLoad(int32_t LoadoutId, const FString& Path, bool bSpecialization, bool bKeepLoaded);
    void HandleAsyncLoadComplete(int32_t RequestId);
    // A loaded asset the match's bots will use: rooted until the manager goes (or for good, bKeepLoaded), so no collection
    // frees it between its load and its use.
    void HoldAsset(UObject* Asset, bool bKeepLoaded);
    // The emotes' assets (FCoreAthenaBotController::PreloadAssets), in the background where the build can.
    void PreloadBotAssets();
    // The next few bots' looks (21.40's bots have theirs in their spawner data, loaded before they spawn), chosen one a
    // frame and loading in the background while they wait their turn; and whether the next bot's has (or has been
    // loading too long to wait for: what's missing then loads in its spawn, as before).
    void PrepareBotLoadouts(int32_t Missing, float Now);
    bool IsNextLoadoutLoaded(float Now) const;

    void TickWarmup(float Now);
    void StartBotMatchIfAsked();
    // The bots on teams of their own (Force player AIs), with PlayerTeamBots places on players' teams taken.
    int32_t WantedBotCount(int32_t PlayerTeamBots) const;
    // "Fill players' teams with bots": each player's team (duos and squads; in a large team game, a player's squad) whose
    // players' parties all fill, and the places in it no player has (the players in it and those its reservations still
    // bring), for bots. A team waits until a warmup answer has covered each of its players in the match (SetFillAnswered).
    // Keyed by SquadKey: the team, and the squad in a large team game, in key order. Filled into OutSlots (emptied first):
    // Core's TMap can't be copied or moved.
    void PlayerTeamSlots(TMap<uint16_t, int32_t>& OutSlots) const;
    static uint16_t SquadKey(uint8_t Team, uint8_t Squad) { return static_cast<uint16_t>(Team | Squad << 8); }
    uint16_t SquadKeyOf(const FCoreAthenaBotController* Bot) const;
    // The bots alive on players' teams (bPlayersTeams) or on teams of their own.
    int32_t CountAliveBots(bool bPlayersTeams) const;
    // After the bus: the players' teams' bots jump with their players and land by them; and each takes its team's squad.
    void UpdatePlayerTeamBots(float Now);
    // Where a bot that follows its player's drop lands (CoreV2 #446): in the player's area, at another building's loot,
    // apart from the spots in Taken (the player's and its squadmate bots').
    FVector SquadDropSpot(const FVector& PlayerLocation, const TArray<FVector>& Taken, int32_t BotIndex) const;
public:
    // Of the guns (floor weapons and chests) where a bot jumping from the bus may land, its own: by its squadmates', and
    // apart from everyone else's.
    FVector PickLandingGun(const FCoreAthenaBotController* Bot, const TArray<FVector>& Guns) const;
private:
    // AFortGameModeZone::ReplicateHealthAndShield for the players' teams' bots: their pawns' health and shield on their
    // player states, for their squadmates' squad bar. The game's own pass (every game mode tick) gives a controller
    // that isn't a player's 0 health, so this runs after it, as the frame's actors replicate.
    void ReplicateHealthAndShield();
    // A player's team is out: its players' place (the game's SetTeamPlace on one of them, else their player states).
    void SetPlayersTeamPlace(uint8_t Team, int32_t Place);
    // A team's win: its players other than Winner (whom StartEndGamePhase told) take place 1 and ClientNotifyTeamWon.
    void NotifyTeamWon(uint8_t Team, AFortPlayerControllerAthena* Winner, APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause);
    void ReadPlaylistTeams();
    int32_t MatchCapacity() const;
    // One bot more, a player's team first (TeamSlots), else on a team of its own while fewer than Wanted are.
    bool SpawnNextBot(int32_t Wanted, const TMap<uint16_t, int32_t>& TeamSlots, float Now);
    // A player (not a bot) has a pawn on the island.
    bool HasHumanSpawned() const;
    void RemoveSurplusBots(int32_t Wanted, const TMap<uint16_t, int32_t>& TeamSlots);
    bool RegisterBot(float Now, uint8_t Team, uint8_t Squad, bool bPlayersTeam);
    // 21.40's GetNextBotTeamAndSquadId: the team of the next bot on a team of its own (in a large team game, the team with
    // the fewest players and a bots' squad in it with room), false when none has room; and GetNextUniqueSquadID, a squad
    // nobody is in.
    bool GetNextBotTeamAndSquadId(uint8_t& OutTeam, uint8_t& OutSquadId) const;
    uint8_t GetNextUniqueSquadID() const;
    // 21.40's AFortGameModeAthena::PlaceBotOnTeam: the bot joins its team as a player does, and its squad.
    void PlaceBotOnTeam(FCoreAthenaBotController* Bot);
    void AddToAliveBots(FCoreAthenaBotController* Bot);
    void OnAircraftPhaseStarted(float Now);
    void UpdateCounts();
    // A large team game's players left on each team (the game state's TeamXPlayersLeft, which the HUD and the map show;
    // before 3.0, 50v50's FiftyFiftyTeam1PlayersLeft and FiftyFiftyTeam2PlayersLeft): the game mode's alive players of
    // each team, and its bots.
    void UpdateTeamPlayersLeft(AFortGameModeAthena* Athena, AFortGameStateAthena* GameState);
    // The finisher's pawn, its weapon and the death cause are those of the elimination that left a team alone, as the
    // game's check has them from RemoveFromAlivePlayers: StartEndGamePhase hands them to the winner's ClientNotifyWon.
    // Only as someone is taken out (OnPlayerRemoved, RemoveFromAliveBots), as the game runs its own.
    void CheckWinConditionLastManStanding(APawn* FinisherPawn, const UFortWeaponItemDefinition* FinishingWeapon, uint8_t DeathCause);
    void RefreshEnemies(float Now);
    void WatchPlayer(AFortPawn* Pawn, float Now);
    void RefreshLoot(float Now);
    void UpdateBarrier();
    void RefreshSupplyDrops();
    void RefreshCapturePoints();
    void UpdateJewelCarriers();
    void GatherContainers();
    // The landing spots (at the bus), the bus's path (its location sampled while it flies), and each bot's spot and
    // jump: spread over the reachable spots by their room, or all at the best one with -CoreBotHotDrop.
    void GatherLandingSpots();
    // The guns around a spot: its floor weapons and its chests.
    int32_t GunsAround(const FVector& Center, float Radius) const;
    // The loot left around a spot: its unsearched chests and ammo boxes, and the floor weapons.
    float LootAround(const FVector& Center, float Radius) const;
    // A bus's straight flight, from two looks at where it is. Each team has its own bus in 50v50 (AircraftOfTeam).
    struct FAircraftFlight
    {
        FWeakObjectPtr Aircraft;
        FVector Sample;
        float SampleTime = 0.0f;
        FVector Direction;
        float Speed = 0.0f;
        bool bKnown = false;
    };
    void UpdateFlightPath(float Now);
    void AssignLandingSpots(float Now, const FAircraftFlight& Flight);
    void InitializeNavigation();
    // From here on, what the match spawns and explodes is heard (ReportExplosionNoise), and its grenades are known
    // (GetThrownExplosives).
    void ListenForExplosions();
    void LogSummary(float Now);
    // The teams, each once and in ascending order.
    TArray<uint8_t> HumanTeams() const;
    // A player (not a bot) still connected, in the match or out of it and spectating.
    bool HasPlayersConnected() const;
    TArray<uint8_t> AliveTeams(bool bIncludeHumans) const;

    FWeakObjectPtr GameMode;
    FWeakObjectPtr CurrentAircraft;
    // Epic's own bots (11.00+): Force player AIs (or Fill players' teams) puts their mutator on a match's playlist that has
    // none of its own, once per match.
    void ForceNativeBots(bool bMatchPlaylist, bool bChanged);
    void PlaceNativeBots(AFortGameModeAthena* Athena);
    bool bNativeBotsSettled = false;
    bool bNativeBotsWaitForStart = false;
    bool bEnabled = false;
    bool bHasSettings = false;
    // The panel's last Force player AIs / Fill switch, which bEnabled doesn't keep on builds with Epic's own bots.
    bool bSettingsEnabled = false;
    FCoreAthenaBotSettings Settings;
    // The players whose fill choice a warmup answer has given (SetFillAnswered).
    TSet<FString> FillAnsweredAccounts;
    TArray<TUniquePtr<FCoreAthenaBotController>> PlayerBots;
    int32_t NextBotIndex = 0;
    // This match's shuffled order of the name list.
    TArray<int32_t> NameOrder;
    void ShuffleBotNames();
    // The next place in that order (with its round's suffix) a bot's name is looked for at, the registered players' names
    // the backend gave (FString's match ignores case), and whether it has.
    int32_t NextNameSlot = 0;
    TSet<FString> TakenBotNames;
    bool bHasTakenBotNames = false;
    TArray<FVector> WarmupSpots;
    uint8_t LastPhase = 0xFF;
    bool bAircraftStarted = false;
    bool bMatchEnded = false;
    // The bots' update goes on until then for the winners' dance (FCoreAthenaBotController::TickVictoryEmote).
    float VictoryEmotesUntil = 0.0f;
    TArray<TWeakObjectPtr<AActor>> ThrownExplosives;
    bool bNativeWinCheckHeld = false;
    TUniquePtr<FScopedTeamAliveBots> HeldTeamAliveBots;
    bool bLoggedKillTags = false;
    bool bWarnedNative = false;
    bool bWarnedUnsupported = false;
    bool bLoggedCap = false;
    int32_t LastLoggedWanted = -1;
    int32_t LastLoggedTeamBots = -1;
    float NextPlayerTeamSync = 0.0f;
    int32_t BotsAtStart = 0;
    int32_t PlaylistTeams = 0;
    int32_t PlaylistTeamSize = 0;
    int32_t HumansAtStart = 0;
    // The most teams in the match since the bus left, players' and bots': with one (Playground), nobody is left standing.
    // Grown at the win check and by a player's team switch (PostTeamChange).
    int32_t MostTeamsAlive = 0;
    int32_t LastPlayersLeft = -1;
    int32_t LastTeamsLeft = -1;
    float NextLootRefresh = 0.0f;
    float NextSummaryLog = 0.0f;
    float LastTickTime = -1.0f;
    // The bots' update (SetTickEnabled); not made where the build's FTickFunction registration wasn't found.
    FCoreAthenaBotManagerTickFunction PrimaryManagerTick;
    float NextRegisterTime = 0.0f;
    // Paced spawning in the warmup (CoreV2 #256): the next bot's time, the last spawn's time and the frames since it (one
    // bot at most every MinSpawnInterval seconds and MinSpawnFrames frames), the bots still to come quickly after a
    // player joined, the players connected last tick, the bots wanted (for the bus's shortfall log), the slowest spawn
    // in the summary's window, and the first spawn's log.
    float NextPacedSpawn = 0.0f;
    float LastSpawnTime = -1000.0f;
    int32_t FramesSinceSpawn = 1000;
    int32_t JoinBotsLeft = 0;
    int32_t LastHumanCount = 0;
    int32_t LastWantedTotal = 0;
    // The warmup's bots on teams of their own (TickWarmup's Wanted), for a tournament's warmup team count (UpdateCounts).
    int32_t LastWantedOwnTeams = 0;
    double SpawnMsMax = 0.0;
    bool bLoggedSpawnStart = false;
    // -CoreBotMatch: the world's playlist was asked for, the match started (once that playlist loaded), the bus left.
    bool bBotMatchPlaylistSet = false;
    bool bBotMatchStarted = false;
    bool bBotMatchAircraftStarted = false;
    TArray<TWeakObjectPtr<AFortPawn>> EnemyPawns;
    TArray<TWeakObjectPtr<AFortPawn>> MonsterPawns;
    float NextMonsterRefresh = 0.0f;
    TArray<FCoreAthenaBotLoot> Loot;
    TArray<FCoreAthenaBotContainer> Containers;
    TArray<FCoreAthenaBotSupplyDrop> SupplyDrops;
    TArray<FCoreAthenaBotLandingSpot> LandingSpots;
    bool bLandingAssigned = false;
    TArray<FAircraftFlight> Flights;
    float DropStartTime = 0.0f;
    float DropEndTime = 0.0f;
    bool bBarrierUp = false;
    FVector BarrierLocation;
    FVector BarrierRight;
    TArray<FCoreAthenaBotMascot> Mascots;
    TArray<FCoreAthenaBotCapturePoint> CapturePoints;
    TArray<TWeakObjectPtr<AFortPawn>> JewelCarriers;
    bool bHasNavigation = false;
    bool bNavigationTried = false;
    // FPlatformTime::Seconds; 0 before the first frame.
    double LastFrameStart = 0.0;
    double FrameMsSum = 0.0;
    double FrameMsMax = 0.0;
    // The process's reads and page faults at the last frame's start, and during the summary window's slowest frame (#427).
    FProcessIo LastFrameIo;
    FProcessIo FrameMaxIo;
    // Slow bot updates named so far this match (LogSlowUpdate): from SlowUpdateMs, or from LoadingUpdateMs with
    // LoadingUpdateBytes read from the game's files meanwhile; up to MaxSlowUpdateLogs a match.
    static constexpr double SlowUpdateMs = 150.0;
    static constexpr double LoadingUpdateMs = 20.0;
    static constexpr uint64_t LoadingUpdateBytes = 1024 * 1024;
    static constexpr int32_t MaxSlowUpdateLogs = 40;
    int32_t SlowUpdatesLogged = 0;
    // The process's reads and page faults at the last summary (the summary gives the window's).
    FProcessIo SummaryIo;
    double BotsMsSum = 0.0;
    // Their looks for enemies (UpdateCurrentTarget) and for loot (Loot) in it.
    double PerceptionMsSum = 0.0;
    double LootSearchMsSum = 0.0;
    // Steering and paths (MoveTowards), fighting without the moving in it (RangeAttack), all of the bots' own updates, and
    // outside those the loot list and the navmesh.
    double MovementMsSum = 0.0;
    double FightMsSum = 0.0;
    double BotTicksMsSum = 0.0;
    double LootRefreshMsSum = 0.0;
    double NavigationMsSum = 0.0;
    int32_t FrameCount = 0;
    // Hitches in the summary's window: frames over 50 ms, the bots' worst frame, and what took longest in it.
    int32_t FrameSpikes = 0;
    double BotsMsMax = 0.0;
    double LootRefreshMsMax = 0.0;
    double BotTickMsMax = 0.0;
    FString SlowestBotTick;
    TMap<UFortWeaponItemDefinition*, bool> GunDefinitions;
    struct FBotHit
    {
        TWeakObjectPtr<AFortPawn> Victim;
        TWeakObjectPtr<AFortPlayerStateAthena> Attacker;
        float Time = 0.0f;
    };
    TArray<FBotHit> BotHits;
    // The last Location marker of each player (OnSquadMarkerAdded).
    struct FSquadMarker
    {
        TWeakObjectPtr<AFortPlayerStateAthena> Owner;
        int32_t InstanceID = -1;
        FVector Location;
    };
    TArray<FSquadMarker> SquadMarkers;
    // When each currently downed pawn (player or bot) went DBNO, kept up to date in RefreshEnemies.
    struct FDBNODown
    {
        TWeakObjectPtr<AFortPawn> Pawn;
        float DownedAt = 0.0f;
    };
    TArray<FDBNODown> DBNODowned;
    // Each alive player's health and shield at the last look, and when they were last hurt inside the circle; their gun and
    // the rounds in it (fewer since is a shot), and when their next shot is reported.
    struct FPlayerWatch
    {
        TWeakObjectPtr<AFortPawn> Pawn;
        float HealthShield = 0.0f;
        float HurtTime = -100.0f;
        TWeakObjectPtr<AFortWeapon> Weapon;
        int32_t Rounds = 0;
        float NextNoiseTime = 0.0f;
        float NextExplosionNoiseTime = 0.0f;
        float NextFootstepNoiseTime = 0.0f;
    };
    TArray<FPlayerWatch> PlayerWatches;
    void WatchPlayerFootsteps(AFortPawn* Pawn, FPlayerWatch& Watch, float Now);
    // Oldest first (a bot takes the front one).
    TArray<FBotLoadoutLoad> LoadoutLoads;
    TMap<int32_t, FAsyncLoadRequest> AsyncLoadRequests;
    int32_t NextAsyncLoadId = 1;
    int32_t NextLoadoutId = 1;
    float LastLoadoutStart = -1.0f;
    int32_t LoadoutsLogged = 0;
    TArray<FWeakObjectPtr> HeldAssets;
};
