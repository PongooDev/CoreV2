#pragma once

#include <string>

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Engine/NetSerialization.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class UCurveTable;
class UDataTable;
class UFortSupplyDropInfo;
class UPlaylistUserOptions;
class UWorld;

// 8.51+: assets a playlist brings only under a flag (UFortRuntimeOptions' PlaylistConditionalFlags).
class UFortSharedAssetList : public UObject
{
    DefineUnrealClass(UFortSharedAssetList, FortniteGame)

public:
    // Levels streamed in with the playlist's AdditionalLevels (8.51's Creative hub: its Battle Royale rifts).
    DefineUProperty(TArray<TAssetPtr<UWorld>>, SharedAdditionalLevels)
};

class UFortConditionalAssetGroup : public UObject
{
    DefineUnrealClass(UFortConditionalAssetGroup, FortniteGame)

public:
    // By flag; 8.51's LoadCurrentPlaylistData (0xFE4E60) looks each of the runtime options' flags up in it (the game's
    // FString hash and Stricmp: the case doesn't count) and fully loads the lists' SharedItemsToFullyLoad.
    using FConditionalAssets = TMap<FString, UFortSharedAssetList*>;
    static inline Reflection::FMemberInfo Member_ConditionalAssetsToLoad{ &StaticReflectionOwner, TEXT("ConditionalAssetsToLoad"), sizeof(FConditionalAssets), Reflection::EMemberKind::Value };
    const FConditionalAssets& GetConditionalAssetsToLoad() const { return Reflection::AccessMember<FConditionalAssets>(this, Member_ConditionalAssetsToLoad); }
    static bool HasConditionalAssetsToLoad() { return Member_ConditionalAssetsToLoad.IsAvailable(); }
};

// What kind of game a playlist is. Social is Party Royale's (Playlist_Papaya*, 12.50+).
class EFortGameType
{
    DefineUnrealEnum(EFortGameType, FortniteGame)
};

// A playlist's settings as a data asset (from 3.5, where it replaced AFortAthenaPlaylistBase and the game mode's
// PlaylistDataTables). AFortGameStateAthena::SetCurrentPlaylistId (3.5.1 0x9FA020) looks the match's up by its id and
// keeps it as CurrentPlaylistData (from 6.01 in CurrentPlaylistInfo, an FPlaylistPropertyArray); ApplyPlaylistDataTables
// (0x9DC890) loads its tables and copies them over the default ones. From 5.21 it copies the loot tables no more: the
// game mode's GetLootTierDataTables and GetLootPackageDataTables give the playlist's own (AFortGameMode).
class UFortPlaylist : public UObject
{
    DefineUnrealClass(UFortPlaylist, FortniteGame)

public:
    // The name the playlist manager finds it by (Playlist_DefaultSolo), the one the matchmaking service's assignment
    // gives from 5.30 (HandleAssignMatchMessage's "PlaylistName: %s"). UFortPlaylist's own from 4.4 (4.4.2 +0x30); 3.5 to
    // 4.2 keep it on UFortPlaylistAthena (below), so it isn't found here on those builds.
    DefineUProperty(FName, PlaylistName)
    // The first team a player is put on (Battle Royale's HumanPvP_Team1); a mutator's team number counts from it (8.50's
    // Endgame: the villains are VillainTeamNum past it).
    DefineUProperty(uint8_t, DefaultFirstTeam)
    static bool HasDefaultFirstTeam() { return Member_DefaultFirstTeam.IsAvailable(); }
    DefineUProperty(uint8_t, DefaultLastTeam)
    static bool HasDefaultLastTeam() { return Member_DefaultLastTeam.IsAvailable(); }
    // EFriendlyFireType: Off 0, On 1.
    DefineUProperty(uint8_t, FriendlyFireType)
    static bool HasFriendlyFireType() { return Member_FriendlyFireType.IsAvailable(); }
    // The name as text, from whichever class the build keeps PlaylistName in: UFortPlaylist's from 4.4, else
    // UFortPlaylistAthena's (3.5 to 4.2). "none" where neither has it, so nothing here goes through a checked accessor
    // that isn't there (4.1's first run stopped on UFortPlaylist's lookup).
    FString PlaylistNameText() const;
    // Whether this playlist is the one PlaylistName names (the FName comparison, as UFortPlaylistManager::GetPlaylist
    // makes it); false where the build has no PlaylistName.
    bool IsPlaylistNamed(FName Name) const;
    // The levels the match streams in with the playlist (AFortGameState::StartStreamingAdditionalPlaylistLevel).
    DefineUProperty(TArray<TAssetPtr<UWorld>>, AdditionalLevels)
    static bool HasAdditionalLevels() { return Member_AdditionalLevels.IsAvailable(); }
    // Core's: AdditionalLevels as Other's, on this process's copy of the playlist.
    void TakeAdditionalLevelsOf(const UFortPlaylist* Other);
    // The playlist's own tags (12.30 +0xC8: Battle Lab's Athena.Playground, Athena.BattleLab, Plugin.Playlist.BattleLab),
    // which UFortPlaylistAthenaHelper's playlist-kind checks look in.
    DefineOptionalUProperty(FGameplayTagContainer, GameplayTagContainer)
    // 12.00+ (+0xA0): levels only the server streams in. 12.00's Battle Royale playlists list the henchmen's levels here
    // (Apollo_POI_Agency_MANG, the spy bases' and small POIs' *_MANG levels: BP_MANG_Spawner, the patrol paths).
    DefineUProperty(TArray<TAssetPtr<UWorld>>, AdditionalLevelsServerOnly)
    static bool HasAdditionalLevelsServerOnly() { return Member_AdditionalLevelsServerOnly.IsAvailable(); }
    // Above 0, the seconds between garbage collections with this playlist, which the game mode sets as it loads (13.20
    // +0x3B0, 0x1DC9933). 13.00: Creative's and the Playground's 900, Party Royale's 300; Battle Royale's have none.
    DefineOptionalUProperty(float, GarbageCollectionFrequency)
    // 8.51+ (+0x170): the asset lists the playlist brings under the runtime options' PlaylistConditionalFlags.
    // Playlist_PlaygroundV2's Conditional_BR_Portal_Group: BR_Portals_Enabled streams the hub's Battle Royale rifts
    // (PG_Island_GroupMaster_BR_Portals), BR_Portals_Disabled their closed copy.
    DefineUProperty(UFortConditionalAssetGroup*, ConditionalAssetGroup)
    static bool HasConditionalAssetGroup() { return Member_ConditionalAssetGroup.IsAvailable(); }
    // The asset lists of ConditionalAssetGroup the runtime options' flags name, in flag order (none before 8.51; Core's
    // name, 21.40 names none, for the lookup 8.51 inlines in LoadCurrentPlaylistData).
    TArray<UFortSharedAssetList*> GetConditionalAssetLists() const;
    // The package names of the levels the playlist streams in: AdditionalLevels, then the SharedAdditionalLevels of
    // GetConditionalAssetLists (Core's name; 21.40 names none).
    TArray<FString> GetAdditionalLevelPackageNames() const;
    // The package names of AdditionalLevelsServerOnly (empty before 12.00; Core's name, 21.40 names none).
    TArray<FString> GetAdditionalLevelServerOnlyPackageNames() const;
    DefineUProperty(TAssetPtr<UCurveTable>, GameData)
    DefineUProperty(TAssetPtr<UDataTable>, LootTierData)
    DefineUProperty(TAssetPtr<UDataTable>, LootPackages)
    static bool HasGameData() { return Member_GameData.IsAvailable(); }
    static bool HasLootTables() { return Member_LootTierData.IsAvailable() && Member_LootPackages.IsAvailable(); }
    static ptrdiff_t LootTierDataOffset() { return Member_LootTierData.GetOffsetChecked(); }
    static ptrdiff_t LootPackagesOffset() { return Member_LootPackages.GetOffsetChecked(); }
    // The most players on a team. AFortGameModeAthena's FinishRestartPlayer (3.5.1 0x9E43D0) treats a large team game's
    // playlist with teams of 20 at most as Teams of 20, and one with bigger teams as 50v50.
    DefineUProperty(int32_t, MaxTeamSize)
    static bool HasMaxTeamSize() { return Member_MaxTeamSize.IsAvailable(); }
    // The teams of the match, and the players of a squad in them (4 in a large team game's teams of 20 to 50).
    DefineUProperty(int32_t, MaxTeamCount)
    DefineUProperty(int32_t, MaxSquadSize)
    // The biggest party that may join the playlist together: 1 on 16.00's Zero Crisis Finale, which each player plays alone.
    DefineOptionalUProperty(int32_t, MaxSocialPartySize)
    static bool HasTeamSizes() { return HasMaxTeamSize() && HasMaxPlayers() && Member_MaxTeamCount.IsAvailable() && Member_MaxSquadSize.IsAvailable(); }
    // The most players in the match: 100 on every Battle Royale playlist of these seasons, 4 on Playground (5.10's
    // Playlist_Playground: 4 teams of up to 4, MaxPlayers 4). Battle Royale's player bots fill no further (CoreV2 #374).
    DefineUProperty(int32_t, MaxPlayers)
    static bool HasMaxPlayers() { return Member_MaxPlayers.IsAvailable(); }
    // Players may join the running match (15.50: Party Royale's, Battle Lab's and Creative's playlists, no Battle Royale one).
    DefineUProperty(bool, bAllowJoinInProgress)
    static bool HasAllowJoinInProgress() { return Member_bAllowJoinInProgress.IsAvailable(); }
    // The options the playlist's players set in the lobby (from 6.01; Playlist_Playground's Playgrounds_UserKnobsV1),
    // none on most playlists.
    DefineUProperty(UPlaylistUserOptions*, UserOptions)
    static bool HasUserOptions() { return Member_UserOptions.IsAvailable(); }
    // Whether a player is knocked down before they are out (EDBNOType; 6.31's Team Rumble, Playlist_Respawn_24:
    // NotWhenRespawning). The game mode's DBNO check reads it (AFortGameModeAthena::GetDBNOEnabled).
    DefineUProperty(uint8_t, DBNOType)
    static bool HasDBNOType() { return Member_DBNOType.IsAvailable(); }
    static ptrdiff_t DBNOTypeOffset() { return Member_DBNOType.IsAvailable() ? Member_DBNOType.GetOffsetChecked() : -1; }

    // A Showdown playlist, one of 6.10's in-game tournaments' (CL-4480234; Playlist_Showdown_Solo, _Duos and _Squads,
    // 58071 to 58073): the playlist name is one the tournament manager gives a match type, as its own lookup has it
    // (UFortTournamentManager, CL-4480234 0x11A7750: the three names, compared without their case, give
    // EFortShowdownMatchType Solo, Duos and Squads, any other Unknown). 6.20's (CL-4497486 0x11E9D90) also names
    // Fortnitemares' tournament playlists, Playlist_Deimos_SoloShow, _DuoShow and _SquadShow (59071 to 59073, bIsTournament,
    // with the same ShowdownScoringHUD UI extension). The ShowdownAlt playlists (Solo, Duos and Squads) are the newer
    // content's Arena tournaments, assigned to these builds too, and carry the same scoring HUD. Their matches are the
    // tournaments' (the client adds the scoring HUD alert as the playlist's UI extension,
    // and Core-Backend scores their matches for the event they play in), and their server tells their players the team's
    // eliminations and when its stats are final (AFortPlayerStateAthena::ClientReportTeamKill and
    // ClientNotifyTournamentStatsFinal). The name is Core's; no build before 6.10 has the three Showdown playlists, none
    // before 6.20 the Fortnitemares ones. From 6.20 bIsTournament marks them all, and the later ones (7.40's and Season X's
    // Trios, 8.20's Playlist_ShowdownTournament_*), so it is asked first.
    bool IsShowdownPlaylist() const;
};

// A playlist's DBNO: On (knocked down while a teammate stands), Off, or NotWhenRespawning (off while the match brings
// the player back).
class EDBNOType
{
    DefineUnrealEnum(EDBNOType, FortniteGame)
    DefineUEnumValue(On)
    DefineUEnumValue(Off)
    DefineUEnumValue(NotWhenRespawning)
};

// Whether the players of a playlist come back after they die (from 3.5; 4.2's Playground: InfiniteRespawnExceptStorm).
class EAthenaRespawnType
{
    DefineUnrealEnum(EAthenaRespawnType, FortniteGame)
    DefineUEnumValue(None)
    DefineUEnumValue(InfiniteRespawn)
    DefineUEnumValue(InfiniteRespawnExceptStorm)
};

// How a playlist's match is won (from 3.6). FirstToGoalScore is Score Royale's (5.30's Playlist_Score_Solo, Duos and
// Squads): the first team whose score reaches its ScoringData's GoalScore wins.
class EAthenaWinCondition
{
    DefineUnrealEnum(EAthenaWinCondition, FortniteGame)
    DefineUEnumValue(LastManStanding)
    DefineUEnumValue(TimedTeamFinalFight)
    DefineUEnumValue(FirstToGoalScore)
    DefineUEnumValue(TimedLastMenStanding)
    DefineUEnumValue(MutatorControlled)
    DefineUEnumValue(MutatorControlledGoalScore)
    DefineUEnumValue(MutatorControlledChinaSupported)
};

// A FirstToGoalScore playlist's scoring (from 4.4): the score that wins and the points of each scoring event, whose
// ScoreAwarded rows are the playlist's own AthenaGameData (Default.ScoringEvent.*).
struct FWinConditionScoreData
{
    DefineUnrealStruct(FWinConditionScoreData, FortniteGame)
    DefineUStructProperty(FScalableFloat, GoalScore)
};

class UFortPlaylistAthena : public UFortPlaylist
{
    DefineUnrealClass(UFortPlaylistAthena, FortniteGame)

public:
    // 3.5 to 4.2's PlaylistName, an FName of this class (3.5.1, 3.6 and 4.0 +0x178, 4.1 and 4.2 +0x188), before 4.4 moved
    // it up to UFortPlaylist. The class's reflection looks through its super, so on 4.4 and later this finds UFortPlaylist's.
    DefineUProperty(FName, PlaylistName)
    static bool HasPlaylistName() { return Member_PlaylistName.IsAvailable(); }
    DefineUProperty(int32_t, PlaylistId)
    // From 6.20: a tournament's or the Arena's playlist (IsShowdownPlaylist).
    DefineUProperty(bool, bIsTournament)
    static bool HasIsTournament() { return Member_bIsTournament.IsAvailable(); }
    // Overrides the world settings' MapWorldScale when above 0 (AFortInGameMapManager).
    DefineOptionalUProperty(float, MapScaleOverride)
    // EAirCraftBehavior (1: OpposingAirCraftForEachTeam), which the game state takes with the playlist.
    DefineUProperty(uint8_t, AirCraftBehavior)
    // From 9.00: the bus drops its players only inside the safe zone (Arsenal's, Team Rumble's).
    DefineOptionalUProperty(bool, bAircraftDropOnlyWithinSafeZone)
    // Players may join after the bus has left: StartAircraftPhase then leaves bBlockingNewPlayers off (15.10 0x20EE079; 12.61, where
    // 11.31 still asks only the session's bAllowJoinInProgress).
    DefineUProperty(bool, bAllowBackfill)
    static bool HasAllowBackfill() { return Member_bAllowBackfill.IsAvailable(); }
    // The match has no warmup: it runs from its players' first spawn.
    DefineUProperty(bool, bSkipWarmup)
    static bool HasSkipWarmup() { return Member_bSkipWarmup.IsAvailable(); }
    // The AI of the playlist's match (UAthenaAISettings), which the game mode takes as its AISettings; Battle Royale's
    // own playlists have none.
    DefineUProperty(UObject*, AISettings)
    static bool HasAISettings() { return Member_AISettings.IsAvailable(); }
    // ESafeZoneStartUp, when the storm circle comes: 0 UseDefaultGameBehavior (after the bus), 1
    // StartsWithWarmUp, 2 StartsWithAirCraft (50v50's, whose final circle shows on the map from the bus on).
    DefineUProperty(uint8_t, SafeZoneStartUp)
    static bool HasSafeZoneStartUp() { return Member_SafeZoneStartUp.IsAvailable(); }
    // The game's own code plays a FirstToGoalScore playlist (5.30): AFortPlayerStateAthena scores the playlist's events
    // into TotalPlayerScore and its AFortTeamInfoAthena's score (a searched container's tags in
    // AFortPlayerController::ServerAttemptInteract, a supply drop's or llama's in AFortAthenaSupplyDrop::
    // SpawningLootOnDestruction, a coin's in AFortSpawnedScoreActor::OnScoreActorCollected, the eliminations in
    // OnRep_Kills), and AFortGameModeAthena's Tick sorts the teams by score and ends the match for the first at GoalScore
    // (5.30 0xC006E0 and 0xBD9E80: the team places, ClientNotifyWon, StartEndGamePhase's end).
    DefineUProperty(EAthenaWinCondition, WinConditionType)
    static bool HasWinConditionType() { return Member_WinConditionType.IsAvailable(); }
    // The circle after which the storm stops and the playlist's timer runs, -1 for none.
    DefineUProperty(int32_t, LastSafeZoneIndex)
    static bool HasLastSafeZoneIndex() { return Member_LastSafeZoneIndex.IsAvailable(); }
    DefineUStructProperty(FWinConditionScoreData, ScoringData)
    static bool HasScoringData() { return Member_WinConditionType.IsAvailable() && Member_ScoringData.IsAvailable(); }
    bool IsScoringPlaylist() const { return HasScoringData() && WinConditionType == EAthenaWinCondition::GetFirstToGoalScore(); }
    // AFortGameModeAthena::OnPlaylistDataLoaded (4.2 0xA1BE40) allows respawning (an unreflected game mode flag) when it
    // isn't None; IsRespawningAllowed (0xA19780) reads it again for InfiniteRespawnExceptStorm.
    DefineUProperty(EAthenaRespawnType, RespawnType)
    static bool HasRespawnType() { return Member_RespawnType.IsAvailable(); }
    static ptrdiff_t RespawnTypeOffset() { return HasRespawnType() ? Member_RespawnType.GetOffsetChecked() : -1; }
    // How far over the death a respawning player comes back (from 5.41, and still the playlist's own on 6.01 and 6.02).
    // 6.00's Playlist_Playground has its game data's row Playground.RespawnHeight, 15000. Only the server read it: the
    // client builds keep no reader (6.00's AFortGameModeAthena::SpawnDefaultPawnFor_Implementation, 0xC35C70, is the
    // stripped stub, and nothing else in the game mode's or the controller's code takes the member's address).
    DefineUStructProperty(FScalableFloat, RespawnHeight)
    // How long an eliminated player waits (Respawn.RespawnTime).
    DefineUStructProperty(FScalableFloat, RespawnTime)
    static bool HasRespawnTime() { return Member_RespawnTime.IsAvailable(); }
    static bool HasRespawnHeight() { return Member_RespawnHeight.IsAvailable(); }
    // Whether the match's average MMR counts for its AI (13.40's UFortAthenaAISpawnerDataComponent_SkillsetBase::OnSpawned).
    DefineBitfieldUProperty(bUsePlayerRating)
    bool UsesPlayerRating() const { return Member_bUsePlayerRating.IsAvailable() && bUsePlayerRating; }
    // Whether the match gives XP, and what its XP events are multiplied by; UFortKismetLibrary::IsXPSystemEnabledForWorld
    // wants the first set and the second above 0. 13.30: off for Horde Rush, Battle Lab and Playground among others, and 0 for
    // Wild West (its AthenaPlaylistXpToggle row) and Party Royale.
    DefineBitfieldUProperty(bRewardsAllowXPProgression)
    static bool HasRewardsAllowXPProgression() { return Member_bRewardsAllowXPProgression.IsAvailable(); }
    DefineUStructProperty(FScalableFloat, InMatchXPRewardScalar)
    static bool HasInMatchXPRewardScalar() { return Member_InMatchXPRewardScalar.IsAvailable(); }
    // From 15.20: the bars each player starts the match with on top of their own (200 in the Showdown playlists).
    DefineUStructProperty(FScalableFloat, TransientMatchStartBonusCurrency)
    static bool HasTransientMatchStartBonusCurrency() { return Member_TransientMatchStartBonusCurrency.IsAvailable(); }
    // Set on Playground (4.5's Playlist_Playground, unlike Solo, Duo, Squad and 50v50): the match makes no progress on
    // the profile's quests, the battle pass and daily challenges. The build reads it only for the playlist's context
    // tags (4.5 AFortGameStateAthena::GetAthenaPlaylistContextTags, 0xA6A670); the quest progress the server sent from
    // it was Epic's to refuse, so Core's server sends none (CoreV2 #344).
    DefineUProperty(bool, bIgnoreDefaultQuests)
    static bool HasIgnoreDefaultQuests() { return Member_bIgnoreDefaultQuests.IsAvailable(); }
    // How many times a container's search and a floor loot spot pick their loot (from 5.0; 1 by default). 5.10's
    // Playground (CoreV2 #357) has 3: "Chests now spawn 3 weapons and more ammo & consumables than normal" and "Floor
    // loot now spawns 3 items"; 5.21's is back to 1 ("Chest & floor loot changed back to one weapon spawn each").
    // The search that read it, ABuildingContainer::SpawnLoot, is stripped from 5.10's and 5.21's client builds, whose
    // servers run Core's (Building/BuildingContainer.cpp), and nothing else in them reads it.
    DefineUProperty(int32_t, LootDropRounds)
    DefineUProperty(TArray<TAssetPtr<UFortSupplyDropInfo>>, SupplyDropInfoList)
    static bool HasSupplyDropInfoList() { return Member_SupplyDropInfoList.IsAvailable(); }
    static bool HasLootDropRounds() { return Member_LootDropRounds.IsAvailable(); }
    // Set on Playground: its players change teams with the pause menu's team select (TeamSelectWidget, which calls
    // AFortPlayerControllerAthena::SetTeam, a server RPC; 5.10's SetTeam_Implementation 0xC0DD10 checks the team is in
    // the playlist's DefaultFirstTeam..DefaultLastTeam and calls the game mode's ChangeTeam, slot 0xA80). Read by
    // AFortGameModeAthena's team switches, at the switched pawn's death and its player's next Possess (CoreV2 #374).
    // A bool of its own up to 6.00; 6.01 (CL-4424678) packs it into a byte of flags with bEnableCreativeMode,
    // bEnablePlayspaceManager and bAllowLayoutRequirementsFeature (bit 2 of +0x4A8), so it is read by its mask.
    DefineBitfieldUProperty(bAllowTeamSwitching)
    static bool HasAllowTeamSwitching() { return Member_bAllowTeamSwitching.IsAvailable(); }
    // From 6.01, a bit of the same byte: the playlist is Creative's (7.00's Playlist_PlaygroundV2, PlaylistId 35) or a
    // Playground with its island tools (6.x).
    DefineBitfieldUProperty(bEnableCreativeMode)
    static bool HasEnableCreativeMode() { return Member_bEnableCreativeMode.IsAvailable(); }
    // An EFortGameType of four bytes (13.40 +0x3C: its underlying property is an int).
    DefineOptionalUProperty(int32_t, GameType)
    // Party Royale's. False on a build without the property or the value.
    bool IsSocialGameType() const { return Member_GameType.IsAvailable() && GameType >= 0 && GameType < Reflection::InvalidEnumValue && EFortGameType::StaticEnumInfo().GetValueName(static_cast<uint8_t>(GameType)) == L"Social"; }
    // Off only on Party Royale's playlists (Playlist_Papaya*; 13.00's and 13.20's paks): no pickaxe there.
    DefineBitfieldUProperty(bRequirePickaxeInStartingInventory)
    static bool HasRequirePickaxeInStartingInventory() { return Member_bRequirePickaxeInStartingInventory.IsAvailable(); }
};

// One of a match's changes to its playlist's properties (from 6.01), an item of FPlaylistPropertyArray: the property
// PropertyName takes the text PropertyData. With no PropertyScope it is a property of the playlist itself, which every
// machine changes on its own copy of the playlist (OverridePlaylist; a client as the item replicates, CL-4424678
// 0xEDB300). With one it is a property of the objects whose class is in the package of that short name
// (CreativeMutator_Gravity), which take it when they ask the array (the game state's mutators as they spawn).
struct FPropertyOverride : public FFastArraySerializerItem
{
    DefineUnrealStruct(FPropertyOverride, FortniteGame)
    DefineUProperty(FString, PropertyScope)
    DefineUProperty(FString, PropertyName)
    DefineUProperty(FString, PropertyData)

public:
    static bool IsAvailable() { return StaticStruct() && Member_PropertyScope.IsAvailable() && Member_PropertyName.IsAvailable() && Member_PropertyData.IsAvailable(); }
};

// From 6.01 (CL-4424678): the match's playlist as the game state has and replicates it, AFortGameStateAthena's
// CurrentPlaylistInfo, which took the place of the CurrentPlaylistData pointer. 21.40's layout, which 6.01's matches:
// the fast array of PropertyOverrides, PlaylistReplicationKey, BasePlaylist, OverridePlaylist, PropertyOverrideScopes.
// Its NetDeltaSerialize (6.01 0xEF6450) writes a bit, then the key and BasePlaylist when the key isn't the one the
// connection's last state has (21.40's FNetPlaylistPropertyArrayState: ArrayState and PlaylistReplicationKey; a new
// connection has none), then the overrides' own fast array delta (0xEDB300). A client reads BasePlaylist from that,
// builds OverridePlaylist from the overrides it received and runs OnRep_CurrentPlaylistInfo.
struct FPlaylistPropertyArray : public FFastArraySerializer
{
    DefineUnrealStruct(FPlaylistPropertyArray, FortniteGame)
    DefineUStructArrayProperty(FPropertyOverride, PropertyOverrides)
    DefineUProperty(UFortPlaylistAthena*, BasePlaylist)
    DefineUProperty(UFortPlaylistAthena*, OverridePlaylist)
    // 6.01 doesn't reflect it: the int32 between PropertyOverrides and BasePlaylist (+0xC0; the game state's
    // constructor, 0xBF8331, starts it at -1).
    DefineUProperty(int32_t, PlaylistReplicationKey)

public:
    static bool IsAvailable() { return Member_BasePlaylist.IsAvailable() && Member_OverridePlaylist.IsAvailable(); }
    // -1 when the build's layout has no room for the key where 6.01 and 21.40 have it.
    static ptrdiff_t PlaylistReplicationKeyOffset()
    {
        if (Member_PlaylistReplicationKey.IsAvailable())
        {
            return Member_PlaylistReplicationKey.GetOffsetChecked();
        }
        if (!Member_PropertyOverrides.IsAvailable() || !Member_BasePlaylist.IsAvailable())
        {
            return -1;
        }
        const ptrdiff_t AfterOverrides = Member_PropertyOverrides.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(FScriptArray));
        return Member_BasePlaylist.GetOffsetChecked() - AfterOverrides == static_cast<ptrdiff_t>(sizeof(void*)) ? AfterOverrides : -1;
    }

    // The playlist the match plays: the copy its overrides made when there is one, else the playlist itself. The game
    // has no function for it, every reader inlines the two loads (6.01's OnRep_CurrentPlaylistInfo, 0xC1DFF9:
    // "mov rcx, [rcx+18F0h]; test rcx, rcx; jnz; mov rcx, [rbx+18E8h]"; LoadCurrentPlaylistData, 0xC185D0, the same).
    UFortPlaylistAthena* GetCurrentPlaylist() const
    {
        UFortPlaylistAthena* Override = OverridePlaylist;
        return Override ? Override : static_cast<UFortPlaylistAthena*>(BasePlaylist);
    }

    // 21.40's name, on the server: the match's overrides become the ones its players chose for Playlist's UserOptions.
    // MatchOptions is the game state's (AFortGameState::GetMatchOptions), where AFortGameMode::OnGivenMatchAssignment
    // left each of the party's custom match options under its option's scoped key ("<scope>:<OptionKey>"); each of the
    // playlist's options found there becomes an item (PropertyScope the scope, PropertyName the OptionKey, PropertyData
    // the value's text), marked dirty so it replicates. An option of the playlist's own properties (no scope) is left
    // out. Returns how many it set.
    //
    // The build keeps both ends of this and strips the middle. The options reach the game state (CL-4424678 0xE481D0,
    // 0xE4C2A0, 0xE9A910), and AFortGameStateAthena's mutator observer (0xC19B80, on the authority) has this array give
    // each mutator that spawns the items of its scope (0xEE38F0: the items whose PropertyScope is the short name of the
    // mutator's class's package, each imported as text into the property it names, 0xEF3AA0), after which the game's
    // own code reads the mutators. But nothing left in the build reads the game state's MatchOptions or adds an item:
    // the functions that logged "PLAYLIST: Applied property override %s - %s" are gone.
    // 🟡 Inferred: that the stripped step takes the playlist's own options only (not any "<scope>:<name>" pair the
    // match options have), and that it runs when the playlist becomes the game state's. Both ends fix what an item
    // must hold; which pairs Epic's server accepted, and where it checked their values, can't be read from the build.
    int32_t SetPropertyOverrides(const UFortPlaylistAthena* Playlist, const TMap<FString, FString>* MatchOptions);
};

// The game mode's playlists (AFortGameMode's PlaylistManager): every Battle Royale playlist the build has.
class UFortPlaylistManager : public UObject
{
    DefineUnrealClass(UFortPlaylistManager, FortniteGame)

public:
    DefineUProperty(TArray<UFortPlaylistAthena*>, AthenaPlaylists)

    // 5.30 0xEEE5A0: the playlist named PlaylistName (null, with "UFortPlaylistManager::GetPlaylist: Unable to find
    // playlist %s", when there is none); 0xEEAE20: the one with the id.
    UFortPlaylistAthena* GetPlaylist(FName PlaylistName)
    {
        for (UFortPlaylistAthena* Playlist : static_cast<TArray<UFortPlaylistAthena*>&>(AthenaPlaylists))
        {
            if (Playlist && Playlist->IsPlaylistNamed(PlaylistName))
            {
                return Playlist;
            }
        }
        return nullptr;
    }
    UFortPlaylistAthena* GetPlaylist(int32_t PlaylistId)
    {
        for (UFortPlaylistAthena* Playlist : static_cast<TArray<UFortPlaylistAthena*>&>(AthenaPlaylists))
        {
            if (Playlist && Playlist->PlaylistId == PlaylistId)
            {
                return Playlist;
            }
        }
        return nullptr;
    }
};
