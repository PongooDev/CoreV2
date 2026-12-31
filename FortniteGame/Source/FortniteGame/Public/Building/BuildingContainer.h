#pragma once

#include "Building/BuildingSMActor.h"
#include "Engine/CurveTable.h"
#include "GameplayEffect.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "UObject/Stack.h"

#include <vector>

class AFortPawn;
class AFortPickup;
class AFortPlayerController;
class UFortWorldItemDefinition;
class UWorld;

struct FFortSearchBounceData
{
    DefineUnrealStruct(FFortSearchBounceData, FortniteGame)

public:
    DefineUProperty(FVector, BounceNormal)
    DefineUProperty(uint32_t, SearchAnimationCount)
};

// From 11.00: another loot tier group a container may roll instead of its own (Tiered_Chest_Athena's and
// Tiered_Ammo_Athena's Loot_ApolloTreasure_Rare and Loot_ApolloAmmoBox_Rare, the rare chest and ammo box).
struct FRandomUpgradeData
{
    DefineUnrealStruct(FRandomUpgradeData, FortniteGame)

public:
    DefineUProperty(FName, LootTierGroupIfApplied)
    DefineUStructProperty(FScalableFloat, ChanceToApplyPerContainer)
    DefineUStructProperty(FScalableFloat, Enabled)
    static bool IsAvailable() { return StaticStruct() && Member_LootTierGroupIfApplied.IsAvailable() && Member_ChanceToApplyPerContainer.IsAvailable() && Member_Enabled.IsAvailable(); }
};

// A tier group a container opens with instead of its own for a looter whose tags match (14.00+: Tiered_Safe_Athena_Physics's
// Loot_Hightower_* groups, by the hero powers the looter has).
struct FLootTierGroupTagOverride
{
    DefineUnrealStruct(FLootTierGroupTagOverride, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, IsEnabled)
    DefineUProperty(FName, OverrideLootTierGroup)
    DefineUProperty(FGameplayTagQuery, PlayerTagQuery)
    static bool IsAvailable() { return StaticStruct() && Member_IsEnabled.IsAvailable() && Member_OverrideLootTierGroup.IsAvailable() && Member_PlayerTagQuery.IsAvailable(); }
};

class ABuildingContainer : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingContainer, FortniteGame)
    DefineUFunction(BounceContainer)
    DefineUFunction(SetSearchLootTierGroup)

public:
    DefineUProperty(FName, SearchLootTierGroup)
    DefineUStructArrayProperty(FRandomUpgradeData, PotentialRandomUpgrades)
    DefineUStructArrayProperty(FLootTierGroupTagOverride, LootTierGroupTagOverrideData)
    DefineUStructProperty(FChosenQuotaInfo, SearchLootTierChosenQuotaInfo)
    DefineUProperty(FName, ContainerLootTierKey)
    DefineUProperty(UFortWorldItemDefinition*, LootTestingData)
    DefineUProperty(float, LootNoiseRange)
    DefineUProperty(FVector, LootSpawnLocation)
    DefineUProperty(FVector, LootFinalLocation)
    DefineUProperty(uint8_t, HighestRarity)
    DefineBitfieldUProperty(bAlwaysShowContainer)
    DefineBitfieldUProperty(bAlwaysMaintainLoot)
    DefineBitfieldUProperty(bDestroyContainerOnSearch)
    DefineUProperty(float, LootedWeaponsDurabilityModifier)
    DefineUStructProperty(FFortSearchBounceData, SearchBounceData)
    // The search's time in seconds; the build's PostLoad points its table at the game data's.
    DefineUStructProperty(FCurveTableRowHandle, SearchSpeed)
    // From 2.4.2: Battle Royale's loot start, which no mesh set copies over (LootSpawnLocation is the mesh set's).
    DefineUProperty(FVector, LootSpawnLocation_Athena)
    // From 1.7.2 (Battle Royale): loot is tossed onto the ground, and floor loot is out from the start.
    DefineUProperty(FRotator, LootTossDirection_Athena)
    DefineUProperty(float, LootTossSpeed_Athena)
    DefineUProperty(float, LootTossConeHalfAngle_Athena)
    DefineBitfieldUProperty(bStartAlreadySearched_Athena)
    // The dungeons' treasure urns: the loot is tossed out, as Battle Royale's is.
    DefineBitfieldUProperty(bForceTossLootOnSpawn)
    // Passed to the build's container toss (UFortKismetLibrary::TossPickupFromContainer): the pickups get no minimap marker.
    DefineBitfieldUProperty(bForceHidePickupMinimapIndicator)
    // From 3.2: PostUpdate keeps the random list's next value here for InitializeTierGroupData's show roll.
    DefineUProperty(float, SavedReservedRandomValueResult)

    void PostLoad();
    void PostUpdate(EFortBuildingPersistentState State, FFortBuildingRandomList* RandomList);
    // 21.40 names only the bool's type; 3.2's PostUpdate passes false, and Core does not read it.
    void InitializeTierGroupData(EFortBuildingPersistentState State, bool bInitializeAgain);
    // 21.40's SpawnLoot(AFortPlayerPawn*, const EFortPickupSourceTypeFlag, const EFortPickupSpawnSource, const bool). The
    // builds' interaction passes the source type from 7.10 and the spawn source from 7.20
    // (Natives::ABuildingContainer_bSpawnLootTakes*); each loot pickup is marked with both (FFortCreatePickupData).
    bool SpawnLoot(AFortPawn* Looter, uint8_t InPickupSourceTypeFlag, uint8_t InPickupSpawnSource);
    void BounceContainer();
    // What the container's IFortInteractInterface::ServerOnAttemptInteract does once a pawn's search is done (3.0
    // 0xA3E4F0): unless it is already searched, its SpawnLoot (the game's, or Core's where the build strips it). For a
    // searcher without a player controller (Battle Royale's player bots, #233). True when loot came out.
    bool ServerOnAttemptInteract(AFortPawn* InteractingPawn);
    // 21.40's (slot 504) takes no searcher, nor do 3.5.1's callers (interaction 0xA70F30, OnDamageServer 0xA5DA10) or
    // 12.21's body. Season 1's takes the searching pawn: 1.7.2's IFortInteractInterface functions (0x483300,
    // 0x4B3D80) pass the interaction's Requester, and AKeepItemContainer's override (0x4A9530) reads its controller
    // to answer per player (1.11's Ammo_Spawn_C crashed on a stale rdx, #1189). A build whose virtual takes none
    // doesn't read the register.
    bool IsAlreadySearched(AFortPawn* Searcher);
    // 21.40's ABuildingContainer::GetSearchTime (virtual; 11.30 0x1734600): SearchSpeed's row at 0, 0 without one.
    float GetSearchTime();
    static bool HasSearchSpeed() { return Member_SearchSpeed.IsAvailable(); }
    static bool HasLootTierGroupTagOverrideData() { return Member_LootTierGroupTagOverrideData.IsAvailable() && FLootTierGroupTagOverride::IsAvailable(); }
    static bool HasPotentialRandomUpgrades() { return Member_PotentialRandomUpgrades.IsAvailable(); }
    static bool HasStartAlreadySearchedAthena() { return Member_bStartAlreadySearched_Athena.IsAvailable(); }
    static bool HasForceTossLootOnSpawn() { return Member_bForceTossLootOnSpawn.IsAvailable(); }
    static bool HasLootSpawnLocationAthena() { return Member_LootSpawnLocation_Athena.IsAvailable(); }
    static bool HasLootFinalLocation() { return Member_LootFinalLocation.IsAvailable(); }
    static bool HasSavedReservedRandomValueResult() { return Member_SavedReservedRandomValueResult.IsAvailable(); }

    static void HookVTables();
    static void HookNatives();
    static void LogWorldContainers(UWorld* World);
    // Core's: the world's chests whose class has a loot group of its own (16.00's bunker chests, Loot_AthenaTreasure_Prepper):
    // how many stand and have loot.
    static void LogChestsWithOwnLoot(UWorld* World);
    // The container's loot group has rows in the loot tables as they are now, and every one weighs 0. False without a
    // group or a row.
    bool IsLootTierGroupZeroed();
    // Picks the container's tier, and the mesh set with it, again from its group and the loot tables as they are now. False
    // when that tier drops nothing, which leaves the container searched and hidden.
    bool RollLootTierAgain(int32_t WorldLevel);
    // Rolls the world's container tiers and floor loot again, from the loot tables as they are now.
    static void RollAthenaLootAgain(UWorld* World);
    // The floor loot that waited for the match's playlist data (WaitForPlaylistData) rolls now, from the tables as they are.
    static void InitializeWaitingFloorLoot(UWorld* World, const wchar_t* Why);

    void ModifyLootDrops(TStructArray<FFortItemEntry>& LootDrops, AFortPlayerController* Looter);
    void OnPickupSpawn(AFortPickup* Pickup, const AFortPlayerController* Looter);
    void HideContainer();
    void SetSearched(AFortPawn* Searcher);
    // 21.40's protected virtuals after GetSearchTime (slots 521/522; 12.61 487/488, 12.00 484/485, 11.31 478/479), stubs in
    // every client. Their callers are intact: BeginPlay's Athena branch calls OnBecomeRelevant (11.31 on), and 21.40's
    // WorldReady and AthenaPostApplyPlaylistDataTables end on it unless the container is destroyed (+0x4F2 & 8, the bit
    // K2_DestroyActor tests); OnCeaseRelevant ends SetContainerSearched and starts HandleDestroyed (21.40 Die 0x1494C5080
    // -> HandleOutOfHealth -> HandleDestroyed) and EndPlay. Not a loot or existence roll: 21.40's
    // UAthenaAIServiceLoot::UnregisterChestLoot (0x1536CA8D0, drops the container from the bots' loot octree or marks it
    // searched) has no caller left in the client, and RegisterChestLoot only LookForExistingLootActors', so these most
    // likely were the per-container register and unregister. OnBecomeRelevant stays a stub: Core's PopulateLootOctree
    // (the bots mutator's start, Epic's LookForExistingLootActors moment) adds the world's containers, and the virtual
    // runs before any bot manager exists. OnCeaseRelevant is restored (HookVTables, Natives::
    // ABuildingContainer_OnCeaseRelevantIndex): the bus-time spawn-percent roll kills containers after the octree is
    // filled, and a killed one reaches HandleDestroyed.
    void OnCeaseRelevant();
    void OnFloorLootLevelShown();
    void OnFloorLootLevelHidden();

private:
    // Stays a member: it reads ABuildingSMActor's protected GetWorldManager/GetWorldLevel.
    void SpawnFloorLoot();
    static void PostLoadHK(ABuildingContainer* This);
    static void PostUpdateHK(ABuildingContainer* This, uint8_t State, FFortBuildingRandomList* RandomList);
    static void PostUpdateSuperHK(ABuildingContainer* This, uint8_t State, FFortBuildingRandomList* RandomList);
    static void InitializeTierGroupDataHK(ABuildingContainer* This, uint8_t State, bool bInitializeAgain);
    static bool SpawnLootHK(ABuildingContainer* This, AFortPawn* Looter, uint8_t InPickupSourceTypeFlag, uint8_t InPickupSpawnSource);
    static void OnCeaseRelevantHK(ABuildingContainer* This);
    static inline void (*PostLoadOG)(ABuildingContainer* This) = nullptr;
    static inline FNativeFuncPtr execSetSearchLootTierGroupOG = nullptr;
    DECLARE_FUNCTION(execSetSearchLootTierGroup);
    DECLARE_FUNCTION(execOnFloorLootLevelShown);
    DECLARE_FUNCTION(execOnFloorLootLevelHidden);
};
