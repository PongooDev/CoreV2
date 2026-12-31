#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"

class ABuildingFoundation;
class AFortAthenaAIBotController;
class AFortAthenaMutator_Bots;
class AFortAthenaSupplyDrop;
class AFortGameModeAthena;
class AFortGameStateAthena;
class AFortPoiVolume;
class AActor;
class APawn;
class UDataTable;
class UFortAthenaAIBotCustomizationData;
class UWorld;

// 11.00's FCachedPOIVolumeLocations (0x20): a POI volume and the places its FindLocationsAroundPOIQuery sampled in it.
// The bus drop (CL-9562734 0x13BF280) takes the next sampled place, or the volume's own location without one.
struct FCachedPOIVolumeLocations
{
    AFortPoiVolume* POIVolume;
    TArray<FVector> Locations;
    int32_t NextLocationIndex;
    // 21.40's bEQSQueryPending: set while the volume's FindLocationsAroundPOIQuery runs (12.10 0x192ED40 sets it,
    // OnEQSFinished 0x191ECD0 clears it and adds the places). The query's delegate holds a raw pointer to this entry.
    uint32_t bEQSQueryPending : 1;
};

static_assert(sizeof(FCachedPOIVolumeLocations) == 0x20);

// 11.00's FBattleBusPOI (0xB8): a named location the manager's bots may drop at. The drop pick (CL-9562734 0x13C35A0)
// walks BattleBusTagQueryPOIList (and SecondaryBattleBusTagQueryPOIList while the manager's secondary count lasts),
// round robin by the unreflected use count at +0x88, and takes a place of one of the entry's ValidPOIVolumeList volumes
// from CachedValidPOIVolumeLocations (0x13BEF70 -> 0x13BF280). The Blueprint ships ValidPOIVolumeList empty.
struct FBattleBusPOI
{
    DefineUnrealStruct(FBattleBusPOI, FortniteGame)

public:
    // BP_PhoebeManager: Value 1 x Phoebe_ManagerData's Phoebe.POI.<Name>.IsEnabled row. The pick skips a disabled entry
    // (13.00 0x...CA476AD0's weighting tests it, FScalableFloat::AsBool).
    DefineUStructProperty(FScalableFloat, IsEnabled)
    DefineUProperty(FGameplayTagQuery, POIFilterQuery)
    // A UCurveFloat (Phoebe_SelectPOIToJumpChanceByDistance on BP_PhoebeManager): the entry's weight by its distance to
    // the flight path. Optional: 13.00's setup weighs 1 - the normalised distance without one.
    // 13.40 has it and FindLocationsAroundPOIQuery once, on the manager.
    DefineUProperty(UObject*, TagQueryWeightChance)
    DefineUProperty(TArray<AFortPoiVolume*>, ValidPOIVolumeList)
    // EQS_Phoebe_FindLocationInPOI on every BP_PhoebeManager entry (12.00). A soft pointer: the build's setup only Gets it.
    DefineUProperty(TAssetPtr<UObject>, FindLocationsAroundPOIQuery)

    static bool HasFindLocationsAroundPOIQuery() { return Member_FindLocationsAroundPOIQuery.IsAvailable(); }
    static bool HasTagQueryWeightChance() { return Member_TagQueryWeightChance.IsAvailable(); }
    static bool HasIsEnabled() { return Member_IsEnabled.IsAvailable(); }
};

// 11.00's FNavigationPOI (0x78): a place a landed bot may travel to next. UFortAthenaAIBotEvaluator_SelectNextPOI's
// OnInit (CL-9562734 0x12414C0) copies the manager's OnGroundTagQueryPOIList, and its pick (0x124C6C0) takes, of the
// enabled entries' ValidPOIVolumeList volumes the bot hasn't been to, the nearest by actor bounds the storm won't reach
// first, then a cached place of it (0x13BF280) as NextPOI. ValidPOIVolumeList is Transient: the Blueprint can't fill it.
struct FNavigationPOI
{
    DefineUnrealStruct(FNavigationPOI, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, IsEnabled)
    DefineUProperty(FGameplayTagQuery, POIFilterQuery)
    DefineUProperty(TArray<AFortPoiVolume*>, ValidPOIVolumeList)

    static bool HasIsEnabled() { return Member_IsEnabled.IsAvailable(); }
};

// 11.00's FFortBotItemDataTableRow (FTableRowBase, 0x18): an item tag the bots may use. BP_PhoebeManager's
// BotItemDataTable (PhoebeItemData) has one row per weapon, consumable, ammo and resource tag, all supported.
struct FFortBotItemDataTableRow
{
    DefineUnrealStruct(FFortBotItemDataTableRow, FortniteGame)

public:
    DefineUProperty(FGameplayTag, Tag)
    DefineUProperty(bool, bIsSupported)
};

// 11.00's FCachedSupplyDrop (0x18): a supply drop UpdateSupplyDropStatus (CL-9562734 0x13D3E60) watches. Once it stays
// where LastLocation has it between two updates, it joins the loot octree as a SupplyDrop (bInOctree); once it moves
// again, it leaves it.
struct FCachedSupplyDrop
{
    DefineUnrealStruct(FCachedSupplyDrop, FortniteGame)

public:
    DefineUProperty(AFortAthenaSupplyDrop*, SupplyDrop)
    DefineUProperty(bool, bInOctree)
    DefineUProperty(FVector, LastLocation)
};

// An entry of the manager's PlayerBots and PlayerBotsRestartLeft: 0x10 in 11.00 and 11.01 (the controller, then 21.40's
// SelectedPoiVolume, unreflected there), 0x18 from 11.10 (CL-9901083). 21.40's PDB type is 0x18: BotController +0x0,
// SelectedPoiVolume +0x8, float DeathTimeStamp +0x10 (only the first two reflected), so 11.10's added field is most likely
// DeathTimeStamp; Core copies whole entries by the struct's size and reads only BotController.
struct FFortServerBotInfo
{
    DefineUnrealStruct(FFortServerBotInfo, FortniteGame)
    DefineUProperty(AFortAthenaAIBotController*, BotController)
};

// The game mode's player bot manager (8.20+; 10.40's Phoebe subclass is BP_PhoebeManager_C). Its constructor (10.40
// CL-9380822 0x128FE90) registers its UpdatePrePhysics/UpdatePostPhysics tick functions with the level it is in, so it
// is made with the game mode as its outer. SpawnBot (0x12B1C50) refuses to configure a bot without CachedGameMode or
// CachedBotMutator.
class UFortServerBotManagerAthena : public UObject
{
    DefineUnrealClass(UFortServerBotManagerAthena, FortniteGame)

public:
    DefineUProperty(AFortGameModeAthena*, CachedGameMode)
    DefineUProperty(AFortGameStateAthena*, CachedGameState)
    DefineUProperty(AFortAthenaMutator_Bots*, CachedBotMutator)
    // 11.00+: where a player bot can be dropped from the bus. With POI volume places, the drop is picked from the
    // BattleBusTagQueryPOIList entries' ValidPOIVolumeList; without any, from a random foundation, which is removed so
    // no two bots get the same one (CL-9562734 0x13C35A0).
    DefineUProperty(TArray<FCachedPOIVolumeLocations>, CachedValidPOIVolumeLocations)
    DefineUProperty(TArray<ABuildingFoundation*>, CachedBuildingFoundations)
    static bool IsAvailable() { return StaticClass() && Member_CachedGameMode.IsAvailable() && Member_CachedGameState.IsAvailable() && Member_CachedBotMutator.IsAvailable(); }
    static bool HasCachedGameState() { return Member_CachedGameState.IsAvailable(); }
    static bool HasBusDropCaches() { return Member_CachedValidPOIVolumeLocations.IsAvailable() && Member_CachedBuildingFoundations.IsAvailable(); }
    DefineUStructArrayProperty(FBattleBusPOI, BattleBusTagQueryPOIList)
    DefineUStructArrayProperty(FBattleBusPOI, SecondaryBattleBusTagQueryPOIList)
    static bool HasBusDropPOIs()
    {
        return HasBusDropCaches() && FBattleBusPOI::StaticStruct() && Member_BattleBusTagQueryPOIList.IsAvailable() && Member_SecondaryBattleBusTagQueryPOIList.IsAvailable();
    }
    // 13.40+: one curve and one query for every entry (FBattleBusPOI's own before it).
    DefineUProperty(UObject*, TagQueryWeightChance)
    DefineUProperty(TAssetPtr<UObject>, FindLocationsAroundPOIQuery)
    static bool HasTagQueryWeightChance() { return Member_TagQueryWeightChance.IsAvailable(); }
    static bool HasFindLocationsAroundPOIQuery() { return Member_FindLocationsAroundPOIQuery.IsAvailable(); }
    // FBattleBusPOI::IsEnabled, and the curve on the entry or here.
    static bool HasEnabledBusDropPOIs() { return FBattleBusPOI::HasIsEnabled() && (FBattleBusPOI::HasTagQueryWeightChance() || HasTagQueryWeightChance()); }
    // The share of squads that may also drop at the secondary list (BP_PhoebeManager: 1 x Phoebe_ManagerData row
    // Phoebe.UseAllBattleBusPOIsSquadRatio); 13.00's setup (0x1E36E60) makes RemainingSquadsToUseAllPOIs from it.
    DefineUStructProperty(FScalableFloat, UseAllBattleBusPOIsSquadRatio)
    static bool HasUseAllBattleBusPOIsSquadRatio() { return Member_UseAllBattleBusPOIsSquadRatio.IsAvailable(); }
    DefineUStructArrayProperty(FNavigationPOI, OnGroundTagQueryPOIList)
    static bool HasOnGroundPOIs() { return HasBusDropCaches() && FNavigationPOI::StaticStruct() && Member_OnGroundTagQueryPOIList.IsAvailable(); }

    // 11.00+: the items the bots may take. With UseCustomSupportedItemList on (BP_PhoebeManager sets 1), the manager's
    // item check (CL-9603448 0x13C6120, CL-9562734 0x13C5A60) supports an item only when one of its definition's tags is
    // in SupportedItemTags (Transient). The loot check (0x10AE5B0) skips and the loot evaluator blacklists every
    // unsupported pickup, and the bot inventory's add (slot 24, 0x10922B0) refuses it.
    DefineUStructProperty(FScalableFloat, UseCustomSupportedItemList)
    DefineUProperty(UDataTable*, BotItemDataTable)
    DefineUProperty(FGameplayTagContainer, SupportedItemTags)
    static bool HasSupportedItemTags()
    {
        return FFortBotItemDataTableRow::StaticStruct() && Member_UseCustomSupportedItemList.IsAvailable() && Member_BotItemDataTable.IsAvailable() && Member_SupportedItemTags.IsAvailable();
    }

    // 11.00+: the supply drops (llamas too) the bots may loot, and how often UpdateSupplyDropStatus looks at them
    // (native default 5 s, the ctor CL-9603448 0x13B2EC0; BP_PhoebeManager keeps it).
    DefineUStructProperty(FScalableFloat, SupplyDropStatusUpdateRate)
    DefineUStructArrayProperty(FCachedSupplyDrop, CachedSupplyDrops)
    DefineUFunction(UpdateSupplyDropStatus)
    static bool HasSupplyDropStatus()
    {
        return FCachedSupplyDrop::StaticStruct() && Member_SupplyDropStatusUpdateRate.IsAvailable() && Member_CachedSupplyDrops.IsAvailable() && FindStaticFunction_UpdateSupplyDropStatus();
    }
    // The build's UpdateSupplyDropStatus (CL-9562734 0x13D3E60 / CL-9603448 0x13D4520, the only caller of the loot
    // octree's add and remove there): each CachedSupplyDrops entry that stayed put since the last update joins the
    // octree (SupplyDrop), one that moved leaves it. Its only reference is its exec, in 12.41 too: the looping timer that
    // ran it (21.40's UAthenaAIServiceLoot keeps it in UpdateSupplyDropTimer, bound with CreateUObject) and the
    // registration of the world's supply drops are compiled out.
    void UpdateSupplyDropStatus();

    // The build's OnGamePhaseStepChanged (11.21 CL-10481509 0x148EA20): at EAthenaGamePhaseStep::BusFlying (5) it keeps
    // the world's time in an unreflected float (manager +0xE10 there). Its only reference is its exec: the AddDynamic to
    // the game state's GamePhaseStepChanged is compiled out (10.40, 11.21 and 12.40 have the bot controller's
    // "&AFortAthenaAIBotController::OnGamePhaseStepChanged" and no such string for the manager). 21.40's
    // UAthenaAIServiceLoot::OnPlaylistLoaded (0x1536B65A0) binds it right after LookForExistingLootActors, which is where
    // StartBotMutatorServices binds it. 21.40 reads the time in UnregisterPickupLoot (0x1536CAA80: with the time above
    // the pickup's float at +0x67C the taken pickup stays in the octree with state 1, otherwise it leaves it); 11.21 has
    // no reader left in its bot code, so the octree's removals stay Core's (RemoveLootActor).
    DefineUFunction(OnGamePhaseStepChanged)
    DefineUFunction(SpawnAI)
    DefineUFunction(SpawnBot)

    // The bots mutator the manager serves, and the places its bots drop at (12.41 CL-12905909 0x1999D5F0 from
    // AFortAthenaMutator_Bots::BeginPlay; in 11.00 the stripped CreateServerBotManager call took its place).
    void SetBotMutator(AFortAthenaMutator_Bots* InBotMutator);
    // 13.00+: takes back what the build's own SetBotMutator (0x1E52DC0) did for a bots mutator that found the manager
    // already there: CachePointsOnNavMesh's caches and its 1 s timer, which would empty the places Core's SetBotMutator
    // fills in after it.
    void ResetPointsOnNavMesh();
    // How many squads may drop at the secondary POI list too: UseAllBattleBusPOIsSquadRatio (0.55) of the squads the bots
    // have. The build's setup works it out in SetBotMutator, before the first bot has a squad, so it stays 0 and every bot
    // drops at the few primary POIs. 21.40's PlacePlayerBotsInAircraft (0x1536BAA40) sets it again once the bots are
    // aboard; 12.00-13.20's own boarding is stripped, so Core's (AFortGameStateAthena::PlaceBotsInAircraft) does too.
    void InitRemainingSquadsToUseAllPOIs();
    // The stripped parts SetBotMutator's moment runs on Core: SupportedItemTags, the world's loot in the loot octree, the
    // supply drop status timer and the next bot's team. 11.30 (CL-10708866 0x1622860) compiles SetBotMutator back in
    // with the bus drop spots only, so Core runs these the tick after its BeginPlay call (StartBotMutatorServicesNextTick).
    // A manager without a mutator (Battle Lab) needs them too: 21.40's UAthenaAIServiceLoot::OnPlaylistLoaded (0x1536B65A0)
    // calls LookForExistingLootActors whatever the playlist's mutators, and nothing in the loot evaluator's gather and
    // evaluate (12.00 CL-11556442 0x16E1350, 0x16DF640) reads the mutator.
    void StartBotMutatorServices();
    void StartBotMutatorServicesNextTick();

    // 21.40's UAthenaAIServicePlayerBots::CheckForBotBrainActivation (11.00: stripped with every write of
    // bCanActivateBotsBrain, +0x3D0, which only the constructor clears): sets bCanActivateBotsBrain and starts the
    // behavior tree of each bot already configured. Without it no bot's tree ever ran: the configure step's start
    // (Natives::AFortAthenaAIBotController_StartBehaviorTree) skips it while the flag is off, so bots stood still, cheat
    // spawned or not, and never jumped off the bus. Once set, bots configured later start theirs in the configure step.
    void CheckForBotBrainActivation();
    // The henchmen CheckForBotBrainActivation held back until their navmesh is there (Core's: Epic's waits as a whole).
    void StartWaitingBotBrains();
    bool CanActivateBotsBrain() const;

    // 11.00+: a playlist whose bots mutator has bSpawnInAir skips the aircraft (AFortGameModeAthena::SkipAircraft,
    // 11.01 CL-9728272 0x12E9CA0), which restarts only the AFortPlayerControllerAthena. The bots follow through
    // PlayerBotsRestartLeft (Natives): each player AFortAthenaMutator_SpawnInAir places has bots restarted around them,
    // the rest restart at the mutator's places 10 s later. Nothing left in the build fills the list, so the bots stayed
    // on the warmup island and fought there. Fills it with the living bots (Core's name, 21.40 names none; Epic's site
    // wasn't found) as the phase leaves the warmup for the safe zones, which SkipAircraft sets right before it restarts
    // the players.
    void SetPlayerBotsRestartLeft();
    // PlayerBots, null where Finder::ResolveBotRestartInAirLive didn't find it. 14.30 (CL-14456520) moves it to the
    // UAthenaAIPopulationTracker.
    DefineUProperty(UObject*, CachedAIPopulationTracker)
    // Sets CachedAIPopulationTracker to the world's AI system's. Everything left in 14.30 only reads it, and without it
    // SetBotMutator (0x214D140), the removal of a dead bot (0x213FBB0), KillBots (0x213F550) and the weapon's owner count
    // (0x213B2E0, 0x2140490) log "No CachedAIPopulationTracker present!" and return. Core's name: Epic's site is stripped,
    // most likely the setup that also fills CachedGameMode.
    void CacheAIPopulationTracker(const UWorld* World);
    const TStructArray<FFortServerBotInfo>* GetPlayerBots() const;
    // A bot that died before its restart: its controller is on its way out, and the list keeps plain pointers.
    void RemovePlayerBotRestartLeft(const AFortAthenaAIBotController* BotController);

    // 11.00+: the bot names (PhoebeNameDataAsset: a default table, a China one, and one per matchmaking region; rows
    // FFortAthenaAIBotNameDataTableRow::Name) and whether the region's list is used.
    DefineUProperty(TAssetPtr<UObject>, BotNameDataAsset)
    static bool HasBotNameDataAsset() { return Member_BotNameDataAsset.IsAvailable(); }
    // The building actors the bots may harvest (BP_PhoebeManager: Parent_Tree_C, 12.61). TArray<TSubclassOf<AActor>>.
    DefineUProperty(TArray<UClass*>, HarvestableActorClassList)
    static bool HasHarvestableActorClassList() { return Member_HarvestableActorClassList.IsAvailable(); }
    // 11.00+: how many of PlayerBotsRestartLeft a SpawnInAir restart puts around each player
    // (Natives::UFortServerBotManagerAthena_PlayerBotsRestartLeftOffset). Native default 0 (13.00 ctor
    // 0x1E27720 leaves +0x448 at 0); BP_PhoebeManager: 1 x Phoebe_ManagerData's Phoebe.MaxBotsSpawnAroundPlayer (8).
    DefineUStructProperty(FScalableFloat, MaxNumberOfBotsToSpawnAroundPlayer)
    static bool HasMaxNumberOfBotsToSpawnAroundPlayer() { return Member_MaxNumberOfBotsToSpawnAroundPlayer.IsAvailable(); }
    // The bot's name from the manager's name lists (Core's name: 21.40's isn't exported; its ReservePlayerName only
    // marks a name taken). 11.00's (CL-9562734 0x13BEE60) only empties OutName, so the controller's name step
    // (0x1095850) fell back to the outfit's display name ("Turk vs Riptide", "Eternal Voyager"). Restored: a row of
    // BotNameDataAsset's default table no bot of this match has yet, drawn at random (any row once every name is
    // taken). Left empty when the table doesn't load, which keeps the build's own fallback. OutAccountId is the row's
    // UniqueId (12.21+ tables) when the name wasn't given yet this match, else empty: 11.20+'s name step (12.30
    // 0xFFFF80091FBC26C0) passes it in and makes it the bot's BotUniqueId when BotsUniqueIDUseValidAccountID is on.
    void GetBotName(FString& OutName, FString& OutAccountId);
    // Redirects the controller's name step's call (Finder::BotPlayerNameCall) to GetBotName.
    static void HookGetBotNameCall(uint8_t* Call, bool bTakesAccountId);
    // The same where the pick is inlined away (Finder::InlinedBotPlayerNameSite).
    static void HookInlinedGetBotName(uint8_t* Site, const uint8_t (&Arguments)[15], uint8_t* Return);

    // The bot's UniqueId (Core's name; 21.40 keeps a separate AFortPlayerStateAthena::BotUniqueId, 11.00 has neither).
    // 11.00's team and squad maps (game state +0x1470/+0x14A8) are filled only by id: AFortGameStateAthena::
    // NotifyGameMemberAdded (CL-9562734 0x13335C0, FGameMemberInfo::PostReplicatedAdd's target) finds the player state
    // in PlayerArray by MemberUniqueId, and CheckAndAddMissedPlayerStatesToMaps (0x133E0E0, from OnRep_UniqueId) by the
    // player state's. Without an id no bot reached its squad's map, so AFortAthenaAIBotController::GetSquadLeader
    // (0x109AA90) found no leader and UFortAthenaAIBotEvaluator_JumpOffBus never picked a drop spot. Given as the bot is
    // named (the controller's name step), before the build sets the name a client files under the id.
    // From 11.11 the same id is its BotUniqueId: 11.20's NotifyGameMemberAdded (0x13EBB30) finds a bot's player state by
    // that one (0x13C9D70), so with UniqueId alone no bot was in its team's or squad's map. 11.20's DBNO handling
    // (0x14635D0) looks for a living teammate in the team's map (0x1406E30; 11.11's went through the world's player
    // states), so no bot was ever knocked down. The name step sets BotUniqueId from the name after this runs, so
    // AFortGameStateAthena::AddPlayerStateToGameMemberInfo gives it the UniqueId again.
    // With BotsUniqueIDUseValidAccountID on and an account id from the name's row, the id is that account id, as the
    // name step makes the BotUniqueId (CoreV2 #1129).
    void AssignBotUniqueId(AFortAthenaAIBotController* Bot, const FString& Name, const FString& AccountId);

    // 11.20+ (12.30 +0x1070): whether the name step makes a bot's BotUniqueId from the account id GetBotName gives
    // (12.30 check at 0xFFFF80091FBC2A43: > 0 and the id not empty), else from its name. The native constructor leaves
    // it 0; 12.30's BP_PhoebeManager sets 1 x Phoebe_ManagerData's Phoebe.BotsUniqueIDUseValidAccountID (1), so it is on.
    DefineUStructProperty(FScalableFloat, BotsUniqueIDUseValidAccountID)
    static bool HasBotsUniqueIDUseValidAccountID() { return Member_BotsUniqueIDUseValidAccountID.IsAvailable(); }
    bool UsesValidAccountIdForBots() const;

    // The end of a bot's configure step (Core's name, 21.40 names none; from
    // AFortAthenaAIBotController::SetStartupInventory, a respawned bot's too): the HUD's team counts, and with Core's
    // forced bots in full teams the bot's place in its squad and the next bot's team (PickNextBotTeam).
    void OnBotConfigured(AFortAthenaAIBotController* Bot);
    // Puts a respawning bot back on its team and squad once the respawn's team step has run (Core's name).
    void KeepTeamAfterRespawn(AFortPlayerStateAthena* State);
    // Whether Controller is AI that isn't one of the match's players (Core's name). On a player's team that is a Decoy
    // Grenade's copy, with the players' SquadId for its marker (OnBotConfigured): what
    // counts a team's or squad's members by their player states or controllers leaves it out. Here and not on the
    // controller, whose header can't go with FortAIGoalManager.h (both bring an AAIController).
    static bool IsNonParticipant(const UObject* Controller);
    // 13.00+ (Core's name): a failed move doesn't end this henchman's patrol on navigation data generated in the match.
    static bool KeepNpcPatrolling(AFortAthenaAIBotController* Controller);

    // 11.10+ (Phoebe_ManagerData's Phoebe.ThankBusDriver* rows): some of the bots thank the bus driver while on the bus.
    // Nothing in the client image reads the three values or calls AFortAthenaAIBotController::ThankBusDriver, which
    // isn't stripped; 21.40's reader is the bot's own AFortAthenaAIBotController::EnterAircraft (0x1533B4E10).
    // The native constructor gives all three Value 1 and no curve (13.00 0x1E27720: +0x3E8/+0x408/+0x428), so without
    // BP_PhoebeManager every bot boarding through EnterAircraft thanks the driver 1 s in; the Blueprint keeps Value and adds the rows
    // (13.00: 0.15, 1, 10).
    DefineUStructProperty(FScalableFloat, ThankBusDriverProbability)
    DefineUStructProperty(FScalableFloat, ThankBusDriverMinTime)
    DefineUStructProperty(FScalableFloat, ThankBusDriverMaxTime)
    static bool HasThankBusDriverRows()
    {
        return Member_ThankBusDriverProbability.IsAvailable() && Member_ThankBusDriverMinTime.IsAvailable() && Member_ThankBusDriverMaxTime.IsAvailable();
    }

    // AFortAthenaMutator_Bots::EndPlay (CL-9562734 0x13E8EA0) empties the game mode's server bot manager's drop caches
    // (0x13BB9A0: CachedValidPOIVolumeLocations, CachedBuildingFoundations), whichever bots mutator ends; the manager
    // is shared, so Core's forced Phoebe mutator ending as the playlist places its own left the match's bots with none
    // (owner's Server_log_5280). Refills what is empty, as SetBotMutator fills them.
    void RefillBusDropCaches();
    // On a bAircraftDropOnlyWithinSafeZone playlist, as the bots board (the circle is set by then; the caches were
    // filled before it): only the cached places and foundations inside the circle stay for the JumpOffBus pick (#1026).
    void KeepBusDropCachesInSafeZone();
    // Core's backstop pick: a place of a random cached POI volume (CachedValidPOIVolumeLocations), else
    // PickBusDropFoundation. Says in OutSource where it came from, or why there was none.
    bool PickBusDropSpot(FVector& OutLocation, FString& OutSource);
    // The bus drop caches, for the logs: POI volumes with places, BattleBus entries with volumes, foundations left.
    FString DescribeBusDropCaches();

    // The loot octree the bots' UFortAthenaAIBotEvaluator_Loot searches (FAILootOctree at
    // Natives::UFortServerBotManagerAthena_LootOctreeOffset): Natives::FAILootOctree_AddLootActor with EntryType
    // ELootElementType Pickup (0) or Chest (1). False where the build's add wasn't found.
    bool AddLootActor(AActor* LootActor, uint8_t EntryType);
    // Natives::FAILootOctree_RemoveLootActor on the same octree. 11.00 keeps only UpdateSupplyDropStatus's removal of a
    // supply drop that moves again; whatever removed taken pickups and opened chests is compiled out (21.40 tracks them
    // in UAthenaAIServiceLoot, with RemoveInvalidChestFromOctreeProbability, a property 11.00's manager has and nothing
    // reads). Core's best guess at Epic's moments: a pickup as it is destroyed (PopulateLootOctree binds AActor::
    // OnDestroyed as it adds one) and a container once searched, killed or gone (ABuildingContainer::OnCeaseRelevant
    // where the build has the slot, 21.40's UnregisterChestLoot, 0x1536CA8D0, has no caller left; else ABuildingContainer::SpawnLoot). Without it each bot
    // walked to every taken pickup and opened chest once before its evaluator's own blacklist dropped it.
    // Checked on 11.20 (CL-10297577): Add (0x1302060) and Remove (0x131B320) are still only called by
    // UpdateSupplyDropStatus (0x1491DE0). The evaluator's gather (0x12DF080) takes every element in range, filtered only
    // by its blacklists; its evaluate (0x12DB100) blacklists for good an element whose EntryState (element +0xD, set by
    // the add) is 1, and checks a pickup's item but never a container's searched state; no other user of the octree's id
    // map (+0x420) writes the state. So an opened chest left in the octree draws each bot once, and taking it out at the
    // search is the build's only way to stop that. RemoveInvalidChestFromOctreeProbability is 0 on 11.20, and Epic's later
    // service keeps such chests in with state 1 (UAthenaAIServiceLoot::UnregisterChestLoot).
    bool RemoveLootActor(AActor* LootActor);
    // A tossed pickup came to rest (AFortPickup::OnServerStopCallback): its octree element moves to where it lies, and it
    // counts as new loot (UpdateLastNewPickupLootTime). 21.40's UAthenaAIServiceLoot tracks moving loot (MovingLoots,
    // MovingLootOctreeUpdateDistanceThreshold); 11.00 has none of it.
    static void OnPickupTossEnded(AActor* Pickup);

    // The match's server bot manager for an object in its world (Core's name, 21.40 names none; 11.00 reflects it as
    // AFortGameModeAthena::ServerBotManager and UAthenaAISystem::PlayerBotManager). UFortAthenaAIBotEvaluator_Loot's
    // initialisation gets its CachedServerManager from a getter stripped to `xor eax, eax; ret`
    // (Natives::UFortAthenaAIBotEvaluator_Loot_ServerBotManagerCall), so it stayed null and the evaluator's gather
    // (CL-9562734 0x123C800, which needs it for the loot octree) returned at once: no bot ever picked loot.
    static UFortServerBotManagerAthena* GetServerBotManager(const UObject* WorldContextObject);
    // Spawns the pawn a spawner data's component list describes (12.60+). Turns down a zero location and an unset rotation.
    APawn* SpawnAI(const FVector& InSpawnLocation, const FRotator& InSpawnRotation, UObject* AISpawnerComponentList);
    static bool HasSpawnAI() { return StaticClass() && FindStaticFunction_SpawnAI(); }
    // The build's own (13.40 0x1FC79B0): the pawn InBotData describes, with PredefinedCosmeticSetTag picking its look from the
    // data's library. Turns down a zero location and a zero rotation, and keeps a bot whose controller isn't a participant of
    // the match (bIsAnAthenaGameParticipant) out of the playlist's teams.
    APawn* SpawnBot(const FVector& InSpawnLocation, const FRotator& InSpawnRotation, UFortAthenaAIBotCustomizationData* InBotData, const FGameplayTag& PredefinedCosmeticSetTag);
    static bool HasSpawnBot();
    // The same stripped getter gives UFortAthenaAIBotEvaluator_ReachBeacon (11.40+) its CachedServerManager; its tick's
    // closest-beacon search (12.00 0x189A670) reads the manager's beacons unchecked, so a null one crashed the server as
    // soon as a henchman (BP_FrenchYedocPlayerController_C) ran the evaluator.
    // Redirects an evaluator's call to GetServerBotManager.
    static void HookEvaluatorCall(const wchar_t* Name, uint8_t* Call);
    // Where the getter is inlined into a store of null (Clear), the manager is stored after the parent's version instead.
    static void HookEvaluatorClear(const wchar_t* Name, uint8_t* Clear, uint8_t* ParentCall, int32_t CachedServerManagerOffset);
    // UAthenaAISpawner::ProcessPendingSpawnRequests where the getter and the registration are inlined away (16.00):
    // SpawnRequestCall spawns a request's pawn, RegisterPawn is the manager's own function (its name isn't known).
    static void HookSpawnRequestCall(uint8_t* SpawnRequestCall, uintptr_t RegisterPawn);
    // The same getter as 13.00's UFortAthenaAISpawnerDataComponent_AIBotAffiliation::OnSpawned asks it, once for each bot
    // SpawnAI makes: the manager, whose bots mutator hears of the bot (AFortAthenaMutator_Bots::OnBotSpawnedBySpawnAI).
    static UFortServerBotManagerAthena* GetServerBotManagerForAffiliation(const UObject* WorldContextObject);
    static void HookAffiliationCall(const wchar_t* Name, uint8_t* Call);
    // The world's actor spawns, for the manager PopulateLootOctree / StartSupplyDropStatusUpdates bound them to.
    static void OnLootActorSpawned(AActor* Actor);
    // Core's native on the manager's class, bound to each pickup's AActor::OnDestroyed as it joins the octree.
    DECLARE_FUNCTION(execOnLootActorDestroyed);

private:
    // The next bot's team and squad. A bot joins as its controller begins play (CL-9603448 0x13C6DF0): the manager's last
    // team while that has fewer than the playlist's MaxTeamSize, else (0x13C2020, 0x12F01C0) a team no player is on and
    // whose size is below the game mode's MaxTeamSize (a map option, 1 without it: an empty team). In Team Rumble that
    // was 20 bots on the other team, and "No more team for this Bot" for the other 19, which stayed without a team. Epic
    // gave no such playlist bots in 11.00, so where its later builds choose isn't known: Core sets the manager's last team
    // (Finder::ResolveBotTeamLive) to the team with the fewest players and bots before each bot, and the build places it.
    void PickNextBotTeam();
    // SupportedItemTags from BotItemDataTable, as 21.40's UAthenaAIServicePlayerBots::BuildSupportedItemList (0x1536A32A0,
    // called by its OnPlaylistLoaded; the class that holds both there). The site here is Core's: nothing in 11.00 or 12.41 reads the table,
    // FFortBotItemDataTableRow's struct has no native user, and SupportedItemTags is written only by the constructor
    // and BeginDestroy's reset, 0x13BDF60). Each supported row's Tag, with its parents, as
    // FGameplayTagContainer::AddTag adds them. Run as the manager takes its bot mutator, before any bot spawns or
    // loots.
    void BuildSupportedItemList();
    static void GetBotNameCall(UFortServerBotManagerAthena* This, FString& OutName);
    // 11.20 on.
    static void GetBotNameAndAccountIdCall(UFortServerBotManagerAthena* This, FString& OutName, FString& OutAccountId);
};
