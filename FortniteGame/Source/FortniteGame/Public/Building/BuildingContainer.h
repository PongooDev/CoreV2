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

class ABuildingContainer : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingContainer, FortniteGame)
    DefineUFunction(BounceContainer)

public:
    DefineUProperty(FName, SearchLootTierGroup)
    DefineUStructArrayProperty(FRandomUpgradeData, PotentialRandomUpgrades)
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
    bool IsAlreadySearched(AFortPawn* Looter);
    // 21.40's ABuildingContainer::GetSearchTime (virtual; 11.30 0x1734600): SearchSpeed's row at 0, 0 without one.
    float GetSearchTime();
    static bool HasSearchSpeed() { return Member_SearchSpeed.IsAvailable(); }

    static void HookVTables();
    static void LogWorldContainers(UWorld* World);
    // Rolls the world's container tiers and floor loot again, from the loot tables as they are now.
    static void RollAthenaLootAgain(UWorld* World);
    // The floor loot that waited for the match's playlist data (WaitForPlaylistData) rolls now, from the tables as they are.
    static void InitializeWaitingFloorLoot(UWorld* World, const wchar_t* Why);

private:
    void ModifyLootDrops(TStructArray<FFortItemEntry>& LootDrops, AFortPlayerController* Looter);
    void OnPickupSpawn(AFortPickup* Pickup, AFortPlayerController* Looter);
    void HideContainer();
    void SetSearched(AFortPawn* Searcher);
    void UpdateReplicatedLootTier();
    FName GetSearchLootTierGroup();
    bool HasPotentialRandomUpgrades();
    bool IsRandomUpgradeApplied();
    // 0 to 1, from the odds AthenaGameData has now.
    float GetRandomUpgradeChance();
    void ApplyRandomUpgrade();
    void ApplyRandomUpgradeAgain(float RolledChance);
    static void LogRandomUpgrades(UWorld* World);
    bool StartsAlreadySearched();
    // Save the World's: the game mode has no loot in containers of this class (AFortGameModePvE).
    bool StartsAlreadySearchedInZone();
    bool TossesLoot();
    float& SavedReservedRandomValue();
    void SpawnFloorLoot();
    // True when the floor loot waits for the container's level to be shown (OnFloorLootLevelShown).
    bool WaitForLevelShown();
    // True when the floor loot waits for the match's playlist data (InitializeWaitingFloorLoot).
    bool WaitForPlaylistData();
    void OnFloorLootLevelShown();
    void OnFloorLootLevelHidden();
    FVector GetAthenaTossForward();
    float GetAthenaLootFront();
    FVector GetAthenaLootSpawnLocation();
    FVector GetAthenaLootTossVelocity();
    FVector GetAthenaLootFinalLocation();

    static void PostLoadHK(ABuildingContainer* This);
    static void PostUpdateHK(ABuildingContainer* This, uint8_t State, FFortBuildingRandomList* RandomList);
    static void PostUpdateSuperHK(ABuildingContainer* This, uint8_t State, FFortBuildingRandomList* RandomList);
    static void InitializeTierGroupDataHK(ABuildingContainer* This, uint8_t State, bool bInitializeAgain);
    static bool SpawnLootHK(ABuildingContainer* This, AFortPawn* Looter, uint8_t InPickupSourceTypeFlag, uint8_t InPickupSpawnSource);
    static inline void (*PostLoadOG)(ABuildingContainer* This) = nullptr;
    // Core's native for ULevelStreaming::OnLevelShown (WaitForLevelShown).
    static inline UFunction* FloorLootLevelShownHandler = nullptr;
    DECLARE_FUNCTION(execOnFloorLootLevelShown);
    // Core's native for ULevelStreaming::OnLevelHidden, bound with the class default object (SpawnFloorLoot).
    static inline UFunction* FloorLootLevelHiddenHandler = nullptr;
    DECLARE_FUNCTION(execOnFloorLootLevelHidden);
};
