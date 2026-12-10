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
class UDataTable;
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
    DefineUProperty(FGameplayTagQuery, POIFilterQuery)
    DefineUProperty(TArray<AFortPoiVolume*>, ValidPOIVolumeList)
    // EQS_Phoebe_FindLocationInPOI on every BP_PhoebeManager entry (12.00). A soft pointer: the build's setup only Gets it.
    DefineUProperty(TAssetPtr<UObject>, FindLocationsAroundPOIQuery)

    static bool HasFindLocationsAroundPOIQuery() { return Member_FindLocationsAroundPOIQuery.IsAvailable(); }
};

// 11.00's FNavigationPOI (0x78): a place a landed bot may travel to next. UFortAthenaAIBotEvaluator_SelectNextPOI's
// OnInit (CL-9562734 0x12414C0) copies the manager's OnGroundTagQueryPOIList, and its pick (0x124C6C0) takes, of the
// enabled entries' ValidPOIVolumeList volumes the bot hasn't been to, the nearest by actor bounds the storm won't reach
// first, then a cached place of it (0x13BF280) as NextPOI. ValidPOIVolumeList is Transient: the Blueprint can't fill it.
struct FNavigationPOI
{
    DefineUnrealStruct(FNavigationPOI, FortniteGame)

public:
    DefineUProperty(FGameplayTagQuery, POIFilterQuery)
    DefineUProperty(TArray<AFortPoiVolume*>, ValidPOIVolumeList)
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
// SelectedPoiVolume, unreflected there), 0x18 from 11.10 (CL-9901083), most likely 21.40's DeathTimeStamp.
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
    static bool HasBusDropCaches() { return Member_CachedValidPOIVolumeLocations.IsAvailable() && Member_CachedBuildingFoundations.IsAvailable(); }
    DefineUStructArrayProperty(FBattleBusPOI, BattleBusTagQueryPOIList)
    DefineUStructArrayProperty(FBattleBusPOI, SecondaryBattleBusTagQueryPOIList)
    static bool HasBusDropPOIs()
    {
        return HasBusDropCaches() && FBattleBusPOI::StaticStruct() && Member_BattleBusTagQueryPOIList.IsAvailable() && Member_SecondaryBattleBusTagQueryPOIList.IsAvailable();
    }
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

    // The bots mutator the manager serves, and the places its bots drop at (12.41 CL-12905909 0x1999D5F0 from
    // AFortAthenaMutator_Bots::BeginPlay; in 11.00 the stripped CreateServerBotManager call took its place).
    void SetBotMutator(AFortAthenaMutator_Bots* InBotMutator);
    // The stripped parts SetBotMutator's moment runs on Core: SupportedItemTags, the world's loot in the loot octree, the
    // supply drop status timer and the next bot's team. 11.30 (CL-10708866 0x1622860) compiles SetBotMutator back in
    // with the bus drop spots only, so Core runs these the tick after its BeginPlay call (StartBotMutatorServicesNextTick).
    void StartBotMutatorServices();
    void StartBotMutatorServicesNextTick();

    // 21.40's UAthenaAIServicePlayerBots::CheckForBotBrainActivation (11.00: stripped with every write of
    // bCanActivateBotsBrain, +0x3D0, which only the constructor clears): sets bCanActivateBotsBrain and starts the
    // behavior tree of each bot already configured. Without it no bot's tree ever ran: the configure step's start
    // (Natives::AFortAthenaAIBotController_StartBehaviorTree) skips it while the flag is off, so bots stood still, cheat
    // spawned or not, and never jumped off the bus. Once set, bots configured later start theirs in the configure step.
    void CheckForBotBrainActivation();
    bool CanActivateBotsBrain() const;

    // 11.00+: a playlist whose bots mutator has bSpawnInAir skips the aircraft (AFortGameModeAthena::SkipAircraft,
    // 11.01 CL-9728272 0x12E9CA0), which restarts only the AFortPlayerControllerAthena. The bots follow through
    // PlayerBotsRestartLeft (Natives): each player AFortAthenaMutator_SpawnInAir places has bots restarted around them,
    // the rest restart at the mutator's places 10 s later. Nothing left in the build fills the list, so the bots stayed
    // on the warmup island and fought there. Fills it with the living bots (Core's name, 21.40 names none; Epic's site
    // wasn't found) as the phase leaves the warmup for the safe zones, which SkipAircraft sets right before it restarts
    // the players.
    void SetPlayerBotsRestartLeft();
    // A bot that died before its restart: its controller is on its way out, and the list keeps plain pointers.
    void RemovePlayerBotRestartLeft(const AFortAthenaAIBotController* BotController);

    // 11.00+: the bot names (PhoebeNameDataAsset: a default table, a China one, and one per matchmaking region; rows
    // FFortAthenaAIBotNameDataTableRow::Name) and whether the region's list is used.
    DefineUProperty(TAssetPtr<UObject>, BotNameDataAsset)
    // The bot's name from the manager's name lists (Core's name: 21.40's isn't exported; its ReservePlayerName only
    // marks a name taken). 11.00's (CL-9562734 0x13BEE60) only empties OutName, so the controller's name step
    // (0x1095850) fell back to the outfit's display name ("Turk vs Riptide", "Eternal Voyager"). Restored: a row of
    // BotNameDataAsset's default table no bot of this match has yet, drawn at random (any row once every name is
    // taken). Left empty when the table doesn't load, which keeps the build's own fallback.
    void GetBotName(FString& OutName);
    // Redirects the controller's name step's call (Finder::BotPlayerNameCall) to GetBotName.
    static void HookGetBotNameCall(uint8_t* Call, bool bTakesAccountId);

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
    void AssignBotUniqueId(AFortAthenaAIBotController* Bot, const FString& Name);

    // The end of a bot's configure step (Core's name, 21.40 names none; from
    // AFortAthenaAIBotController::SetStartupInventory, a respawned bot's too): the HUD's team counts, and with Core's
    // forced bots in full teams the bot's place in its squad and the next bot's team (PickNextBotTeam).
    void OnBotConfigured(AFortAthenaAIBotController* Bot);

    // 11.10+ (Phoebe_ManagerData's Phoebe.ThankBusDriver* rows): some of the bots thank the bus driver while on the bus.
    // Nothing in the client image reads the three values or calls AFortAthenaAIBotController::ThankBusDriver, which
    // isn't stripped; Core's name (21.40 names none) for what Epic's boarding of the bots most likely did.
    DefineUStructProperty(FScalableFloat, ThankBusDriverProbability)
    DefineUStructProperty(FScalableFloat, ThankBusDriverMinTime)
    DefineUStructProperty(FScalableFloat, ThankBusDriverMaxTime)
    bool ScheduleThankBusDriver(AActor* Bot);

    // The drop pick's branch without POI places (CL-9562734 0x13C35A0, Core's name; 21.40's
    // FindRandomClosestBuildingFoundation picks near a location instead): a random CachedBuildingFoundations entry's
    // location, the entry removed (RemoveAtSwap) so no two bots get the same one. False when none is left.
    bool PickBusDropFoundation(FVector& OutLocation);
    // The storm circle the drop keeps to on a playlist with bAircraftDropOnlyWithinSafeZone (Core's name); false on any
    // other, or before the circle is set. Both picks above keep to it when it has places inside.
    bool GetBusDropZone(FVector& OutCenter, float& OutRadius) const;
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
    // OnDestroyed as it adds one) and a container once searched (ABuildingContainer::SpawnLoot). Without it each bot
    // walked to every taken pickup and opened chest once before its evaluator's own blacklist dropped it.
    // Checked on 11.20 (CL-10297577): Add (0x1302060) and Remove (0x131B320) are still only called by
    // UpdateSupplyDropStatus (0x1491DE0). The evaluator's gather (0x12DF080) takes every element in range, filtered only
    // by its blacklists; its evaluate (0x12DB100) blacklists for good an element whose EntryState (element +0xD, set by
    // the add) is 1, and checks a pickup's item but never a container's searched state; no other user of the octree's id
    // map (+0x420) writes the state. So an opened chest left in the octree draws each bot once, and taking it out at the
    // search is the build's only way to stop that. RemoveInvalidChestFromOctreeProbability is 0 on 11.20, so Epic's later
    // service most likely kept such chests in with state 1 instead: either way bots don't walk to them.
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
    // The same stripped getter gives UFortAthenaAIBotEvaluator_ReachBeacon (11.40+) its CachedServerManager; its tick's
    // closest-beacon search (12.00 0x189A670) reads the manager's beacons unchecked, so a null one crashed the server as
    // soon as a henchman (BP_FrenchYedocPlayerController_C) ran the evaluator.
    // Redirects an evaluator's call to GetServerBotManager.
    static void HookEvaluatorCall(const wchar_t* Name, uint8_t* Call);

private:
    // Whether Core's forced bots fill a match that has no more places than its teams (Team Rumble's 2 teams of 20 for 40
    // players, 50v50, Teams of 20), so the players' teams need bots too. Epic's playlists with bots (solo, duos, squads)
    // have 100 teams for 100 players.
    bool FillsPlayersTeams() const;
    // The next bot's team and squad. A bot joins as its controller begins play (CL-9603448 0x13C6DF0): the manager's last
    // team while that has fewer than the playlist's MaxTeamSize, else (0x13C2020, 0x12F01C0) a team no player is on and
    // whose size is below the game mode's MaxTeamSize (a map option, 1 without it: an empty team). In Team Rumble that
    // was 20 bots on the other team, and "No more team for this Bot" for the other 19, which stayed without a team. Epic
    // gave no such playlist bots in 11.00, so where its later builds choose isn't known: Core sets the manager's last team
    // (Finder::ResolveBotTeamLive) to the team with the fewest players and bots before each bot, and the build places it.
    void PickNextBotTeam();
    void CacheBusDropFoundations();
    // 12.41's SetBotMutator (CL-12905909 0x19E65F0 -> 0x19C9080/0x19C9230) fills each BattleBusTagQueryPOIList /
    // SecondaryBattleBusTagQueryPOIList entry's ValidPOIVolumeList with the world's AFortPoiVolumes its POIFilterQuery
    // matches, and CachedValidPOIVolumeLocations with those volumes and the places its FindLocationsAroundPOIQuery EQS
    // finds in them. 11.00 lost the call with CreateServerBotManager. Without them the bot's own drop marker
    // (0x10A7F00, placed by the first pick) sends every later pick, and the free fall's, through the leader's marker
    // (0x109AD20 -> 0x13BEE80), which finds no cached volume and leaves the destination at FLT_MAX.
    void CacheBusDropPOIs();
    // The places CacheBusDropPOIs gives a POI volume (its foundations, at least MinPlaces of them) as a
    // CachedValidPOIVolumeLocations entry. True when the volume has one, already or now. bLeaveToQuery adds the volume
    // without places, for the build's own FindLocationsAroundPOIQuery.
    bool CachePOIVolumeLocations(AFortPoiVolume* Volume, bool bLeaveToQuery = false);
    // The world's POI volumes Core could shape (AFortPoiVolume::GetFallbackBox).
    void GetShapedPOIVolumes(TArray<AFortPoiVolume*>& OutVolumes) const;
    // OnGroundTagQueryPOIList's ValidPOIVolumeList (Core's name and best guess; 21.40's CacheValidPOIVolumes and
    // CacheMovingOnGroundPOILocations split the job differently. No 11.00 code fills it, and its setup most likely went
    // with CreateServerBotManager, as the bus lists' did, CacheBusDropPOIs). Each entry's empty list gets the shaped
    // volumes its POIFilterQuery matches, given their box as actor bounds (AFortPoiVolume::RestoreActorBounds, the
    // pick's distance) and cached places (the pick's destination, 0x13BF280). Run before any bot's SelectNextPOI
    // evaluator copies the list (SetBotMutator, RefillBusDropCaches). Without it the pick found no volume (0x1234840,
    // POINavigation Failed): bots never left their landing spot for another named location.
    void CacheOnGroundPOIs();
    // 11.00 adds only supply drops to the octree (UpdateSupplyDropStatus, CL-9562734 0x13D3E60, is AddLootActor's only
    // caller in 11.00 and 12.41), so UFortAthenaAIBotEvaluator_Loot's gather (0x123C800, the octree alone) found no chest,
    // ammo box or pickup and no bot ever looted. Epic's registration is compiled out (21.40 does it in
    // UAthenaAIServiceLoot, whose OnStart and MovingLoots track the world's loot). Core's name and best guess at Epic's
    // site: as the manager takes its bot mutator (SetBotMutator, where 12.41 sets up the bots' map data), the world's
    // searchable containers (a Treasure, Ammo or Llama SearchLootTierGroup, not floor loot) and pickups, and every pickup
    // spawned after (UWorld::OnActorSpawned: floor loot, chest loot, drops).
    void PopulateLootOctree();
    // Binds OnLootActorSpawned to the world's actor spawns once per world, for this manager.
    void BindLootActorSpawned(UWorld* World);
    static void OnLootActorSpawned(AActor* Actor);
    // LastNewPickupLootTime (21.40's UAthenaAIServiceLoot member; 11.00 keeps it unreflected on the manager at
    // Natives::UFortServerBotManagerAthena_LastNewPickupLootTimeOffset, +0xD70) = the world's time. Nothing in 11.00
    // writes it: Epic's writer went with the pickups' octree registration. UFortAthenaAIBotEvaluator_Loot's
    // interaction-status observer (CL-9562734 0x1244460), on a searched chest or supply drop, keeps the value and waits
    // without picking a new target; its update (slot 73, 0x1248B60) rescans as soon as the value passes the kept one. With
    // it never written the bot left the chest's drops behind until its time or distance rescan, by then elsewhere.
    void UpdateLastNewPickupLootTime();
    // SupportedItemTags from BotItemDataTable (21.40's UAthenaAIServicePlayerBots::BuildSupportedItemList, the class
    // that holds both there; Core's best guess at the body and site: nothing in 11.00 or 12.41 reads the table,
    // FFortBotItemDataTableRow's struct has no native user, and SupportedItemTags is written only by the constructor
    // and BeginDestroy's reset, 0x13BDF60). Each supported row's Tag, with its parents, as
    // FGameplayTagContainer::AddTag adds them. Run as the manager takes its bot mutator, before any bot spawns or
    // loots.
    void BuildSupportedItemList();
    // Core's best guess at Epic's site for UpdateSupplyDropStatus's timer (SetBotMutator, where 12.41 sets up the bots'
    // map data): the world's supply drops join CachedSupplyDrops, later ones as they spawn (OnLootActorSpawned), and a
    // looping FTimerManager timer at SupplyDropStatusUpdateRate runs UpdateSupplyDropStatus.
    void StartSupplyDropStatusUpdates();
    // A CachedSupplyDrops entry {SupplyDrop, not in the octree, where it is now}, once per supply drop. A destroyed
    // (opened) one leaves the list and the octree through BindLootActorDestroyed (where the octree's remove was found;
    // otherwise GC clears the entry's pointer, which UpdateSupplyDropStatus skips).
    void AddCachedSupplyDrop(AActor* SupplyDrop);
    void RemoveCachedSupplyDrop(AActor* SupplyDrop);
    // Core's native on the manager's class, bound to each pickup's AActor::OnDestroyed as it joins the octree.
    void BindLootActorDestroyed(AActor* LootActor);
    DECLARE_FUNCTION(execOnLootActorDestroyed);
    static inline UFunction* LootActorDestroyedFunction = nullptr;
    static void GetBotNameCall(UFortServerBotManagerAthena* This, FString& OutName);
    // 11.20 on.
    static void GetBotNameAndAccountIdCall(UFortServerBotManagerAthena* This, FString& OutName, FString& OutAccountId);
};
