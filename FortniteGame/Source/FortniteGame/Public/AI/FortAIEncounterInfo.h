#pragma once

#include "Containers/Array.h"
#include "GameplayTagContainer.h"
#include "Heroes/FortHeroType.h"
#include "Items/FortItemDefinition.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "StructArray.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ScriptDelegates.h"

struct FFortGameplayEffectDeliveryInfo
{
    DefineUnrealStruct(FFortGameplayEffectDeliveryInfo, FortniteGame)

public:
    DefineUStructArrayProperty(FGameplayEffectApplicationInfo, GameplayEffects)

    static bool IsAvailable() { return Member_GameplayEffects.IsAvailable(); }
};

class UFortGameplayModifierItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortGameplayModifierItemDefinition, FortniteGame)

public:
    DefineUStructArrayProperty(FFortGameplayEffectDeliveryInfo, PersistentGameplayEffects)
    static bool HasPersistentGameplayEffects() { return Member_PersistentGameplayEffects.IsAvailable() && FFortGameplayEffectDeliveryInfo::IsAvailable(); }
};

class AActor;
class AFortAIDirector;
class AFortAIPawn;
class UFortAIAssignment;
class UFortAIAssignmentSettings;

// A goal actor of an encounter and the data manager that tracks what happens to it.
struct FFortGoalActorEncounterDataManagerPair
{
    AActor* GoalActor;
    AActor* EncounterDataManager;
};
static_assert(sizeof(FFortGoalActorEncounterDataManagerPair) == 0x10);

struct FFortAIPawnVariantDefinition
{
    DefineUnrealStruct(FFortAIPawnVariantDefinition, FortniteGame)

public:
    DefineUProperty(UClass*, PawnClass)
};

class UFortAIPawnVariant : public UObject
{
    DefineUnrealClass(UFortAIPawnVariant, FortniteGame)

public:
    DefineUStructArrayProperty(FFortAIPawnVariantDefinition, PawnVariantDefinitions)
};

struct FSpawnGroupEnemy
{
    DefineUnrealStruct(FSpawnGroupEnemy, FortniteGame)

public:
    // A UFortAIPawnVariant class.
    DefineUProperty(UClass*, EnemyVariantClass)
};

class UFortAISpawnGroup : public UObject
{
    DefineUnrealClass(UFortAISpawnGroup, FortniteGame)

public:
    DefineUStructArrayProperty(FSpawnGroupEnemy, EnemiesToSpawn)
    DefineUProperty(FGameplayTagContainer, SpawnGroupGameplayTags)

    // The tags of enemy EnemyIndex's pawn, added to OutTags (4.0 0x9028E0): the class defaults of the first pawn class
    // its variant lists. Nothing for an index out of range.
    void GetEnemyGameplayTags(int32_t EnemyIndex, FGameplayTagContainer& OutTags) const;
};

// 4.0: a row of /Game/AIDirector/BaseLootDrops, which the AI director's BaseLootDropData names. The row whose
// AITagsContainer the pawn's tags all have, of the highest priority, is what the pawn drops.
struct FFortAIBaseLootDropRow
{
    DefineUnrealStruct(FFortAIBaseLootDropRow, FortniteGame)

public:
    DefineUProperty(int32_t, Priority)
    DefineUProperty(float, WorldItemDropChance)
    DefineUProperty(FName, WorldItemLootTierGroup)
    DefineUProperty(float, AccountItemDropChance)
    DefineUProperty(FName, AccountItemLootTierGroup)
    DefineUProperty(FGameplayTagContainer, AITagsContainer)
    // 4.2: one ItemDropChance for every tier group of the row, in place of the world and account item chances.
    DefineUProperty(float, ItemDropChance)
    // 12.21 (and 21.40's FFortAIPawnLootDropData::WorldItemInstancedTierGroup): world items each player gets their own
    // roll of (Uncommon, Rare and Mini-Boss rows), dropped with UFortKismetLibrary::DropInstancedLoot.
    DefineUProperty(FName, WorldItemInstancedLootTierGroup)

    static bool HasItemDropChance() { return Member_ItemDropChance.IsAvailable(); }
    static bool HasWorldItemInstancedLootTierGroup() { return Member_WorldItemInstancedLootTierGroup.IsAvailable(); }
};

// 4.0: a row of /Game/AIDirector/LootDropsModifiers: the chances of the encounter's pawns that have its tags, scaled.
struct FFortAILootDropModifierRow
{
    DefineUnrealStruct(FFortAILootDropModifierRow, FortniteGame)

public:
    DefineUProperty(int32_t, Priority)
    DefineUProperty(float, WorldItemDropChanceMultiplier)
    DefineUProperty(float, AccountItemDropChanceMultiplier)
    DefineUProperty(FGameplayTagContainer, AITagsContainer)
    // 4.2's one multiplier, for its row's ItemDropChance.
    DefineUProperty(float, ItemDropChanceMultiplier)
    // 6.20 (CL-4497486): the world items the pawns with the row's tags drop instead of their base row's, when set.
    DefineUProperty(FName, WorldItemLootTierGroup)

    static bool HasWorldItemLootTierGroup() { return Member_WorldItemLootTierGroup.IsAvailable(); }
};

// 4.0's FFortAIPawnLootDropData (a pending spawn's LootDropData): what a pawn may drop when it dies. 4.2 has one
// LootDropChance for all its tier groups (GetAIPawnLootDropData at 0x8B3AE0); bSingleChance marks that shape, with both
// chances below set to it.
struct FFortAIPawnLootDropData
{
    bool bSingleChance = false;
    float WorldItemLootDropChance = 0.0f;
    FName WorldItemTierGroup;
    // 21.40's WorldItemInstancedTierGroup; None where the build's rows have no instanced group.
    FName WorldItemInstancedTierGroup;
    float AccountItemLootDropChance = 0.0f;
    FName AccountItemTierGroup;
};

struct FFortAISpawnGroupUpgrade
{
    DefineUnrealStruct(FFortAISpawnGroupUpgrade, FortniteGame)

public:
    DefineUProperty(FName, AdditionalModifiersLootTierGroup)
};

struct FSpawnGroupInstanceInfo
{
    DefineUnrealStruct(FSpawnGroupInstanceInfo, FortniteGame)

public:
    DefineUProperty(UFortAISpawnGroup*, SpawnGroup)
    DefineUProperty(FGuid, GroupGuid)
    // The upgrade's UpgradeTags (a Mini-Boss upgrade's Encounter.PopulationCategory.MiniBoss).
    DefineUProperty(FGameplayTagContainer, UpgradeTags)
    DefineUProperty(TArray<UFortItemDefinition*>, ModifiersForAllPawns)

private:
    friend class UFortAIEncounterInfo;
    DefineUProperty(int32_t, TotalGroupCost)
    DefineUProperty(FScriptArray, PawnUpgrades)
};

// An encounter's limit on the pawns it spawns in all (its PawnNumberLimit, -1 for none: the encounter's constructor's).
class UFortDifficultyOptionEncounter_SpawnLimitPawns : public UObject
{
    DefineUnrealClass(UFortDifficultyOptionEncounter_SpawnLimitPawns, FortniteGame)

public:
    DefineUProperty(int32_t, PawnNumberLimit)
};

// What a mission or a rift overrides in the AI encounters it starts.
struct FFortEncounterSettings
{
    DefineUnrealStruct(FFortEncounterSettings, FortniteGame)

public:
    DefineUProperty(bool, bRiftsDestroyPlayerBuiltBuildings)
    // 8.20 (not in 8.00).
    DefineOptionalUProperty(float, AIDespawnDistanceOverride)
    // UFortDifficultyOptionCategoryEncounters: the encounter's difficulty options these override (a Creative creature
    // spawner's creature type, count, timing and limit).
    DefineUProperty(TArray<UObject*>, InjectedOverrideCategories)

    // Adds OptionClass's category option (a UFortDifficultyOptionEncounter subclass's) to InjectedOverrideCategories, with
    // the build's own code (Natives::FFortEncounterSettings_InjectOverrideCategory). False where that isn't found.
    bool InjectOverrideCategory(UClass* OptionClass);
};

class UFortAIEncounterInfo : public UObject
{
    DefineUnrealClass(UFortAIEncounterInfo, FortniteGame)
    DefineUFunction(SpawnAIGroup)
    DefineUFunction(CreateEncounterAssignment)
    DefineUFunction(OnGoalTakeDamage)

public:
    DefineOptionalUProperty(AFortAIDirector*, MyAIDirector)
    DefineOptionalUProperty(AActor*, TargetObjective)
    DefineUProperty(TArray<FFortGoalActorEncounterDataManagerPair>, DataManagers)
    DefineUProperty(FMulticastScriptDelegate, OnEncounterEnemySpawned)
    // AssociatedMission, a weak pointer reflection doesn't have, lies 0x10 before it (16.00: +0x9A0 and +0x9B0).
    DefineOptionalUProperty(FMulticastScriptDelegate, OnEncounterRampStarted)
    static bool HasOnEncounterEnemySpawned() { return Member_OnEncounterEnemySpawned.IsAvailable(); }
    static ptrdiff_t AssociatedMissionOffset() { return Member_OnEncounterRampStarted.IsAvailable() ? Member_OnEncounterRampStarted.GetOffsetChecked() - 0x10 : -1; }
    DefineUProperty(TArray<UObject*>, EncounterAssignments)
    // What an assignment of this encounter that names no settings gets before the goal manager's default.
    DefineOptionalUProperty(UFortAIAssignmentSettings*, DefaultEncounterAssignmentSettings)
    static bool HasDefaultEncounterAssignmentSettings() { return Member_DefaultEncounterAssignmentSettings.IsAvailable(); }
    static int32_t EncounterAssignmentsOffset() { return Member_EncounterAssignments.IsAvailable() ? static_cast<int32_t>(Member_EncounterAssignments.GetOffsetChecked()) : -1; }
    DefineUStructArrayProperty(FFortAISpawnGroupUpgrade, AvailableUpgrades)
    DefineUStructArrayProperty(FSpawnGroupInstanceInfo, ActiveSpawnGroups)
    // 4.0: the director's BaseLootDropData and the LootDropModifiers rows whose requirements the encounter meets, copied
    // in when it starts. Empty without UFortRuntimeOptions::bEnableSTWLootDrops.
    DefineUStructArrayProperty(FFortAIBaseLootDropRow, BaseLootDropRows)
    DefineUStructArrayProperty(FFortAILootDropModifierRow, LootDropModifierRows)
    static bool HasLootDropRows() { return Member_BaseLootDropRows.IsAvailable() && Member_LootDropModifierRows.IsAvailable(); }
    DefineUProperty(FGameplayTagContainer, ModifierTags)
    DefineUProperty(FGameplayTagContainer, GameContextTags)
    // For the log: its EFortEncounterState (4 Active, 5 ReplacingRifts) and its rifts.
    DefineOptionalUProperty(uint8_t, EncounterState)
    DefineOptionalUProperty(int32_t, NumRiftsToUse)
    DefineOptionalUProperty(int32_t, NumRiftsUsed)

    // Queues the group's enemies with the AI director, at SpawnLocation (native, BlueprintCallable). False when the build
    // has no such function.
    bool SpawnAIGroup(const UFortAISpawnGroup* SpawnGroupToSpawn, const FVector& SpawnLocation, const FRotator& SpawnRotation, bool bAllowAssigningToExternalSpawners);

    // 4.0 0x8BFD60: the base row and the modifier row (each the highest priority one whose AITagsContainer AITags has
    // all of) as the pawn's loot drop data, each chance the base row's times the modifier's, clamped to 0..1. Left as
    // it is when no base row matches.
    void GetAIPawnLootDropData(const FGameplayTagContainer& AITags, FFortAIPawnLootDropData& OutLootDropData) const;
    // The tags a pawn of this encounter is given its loot drop data for, as the encounter's spawn queue gathers them
    // (4.0 0x8DABE0): the encounter's, the group's upgrade tags and spawn group tags, and the enemy's own.
    void GetAIPawnLootDropTags(const AFortAIPawn* Pawn, FGameplayTagContainer& OutAITags) const;

    void RollSpawnGroupUpgradeModifiers(const FGuid& GroupGuid, const FFortAISpawnGroupUpgrade& Upgrade, float DifficultyLevel, const FGameplayTagContainer& EnemyTags);

    static void HookCallSites();
    // 16.00: gives CreateEncounterAssignment its goal manager again, and InitializeEncounter what it did with the primary
    // assignment.
    static void HookEncounterAssignments();
    // The middle of the primary assignment's goal actors, false without one (15.50 0x1FA7320; the name is Core's).
    bool GetPrimaryGoalsCenter(FVector& OutCenter);
    // The encounter's assignment of the Encounter type without tags (15.50 0x1FAA3F0; Core's name).
    UFortAIAssignment* GetPrimaryAssignment();

private:
    // Where a pawn spawns and which way it faces (15.50 0x1FAB2B0, 16.00 0x4033114).
    static bool FindSpawnTransformCall(UFortAIEncounterInfo* This, void* SpawnGroup, uint8_t* SpawnPoint);
    static inline bool (*FindSpawnTransformOG)(UFortAIEncounterInfo* This, void* SpawnGroup, uint8_t* SpawnPoint) = nullptr;
    static UFortAIAssignment* InitializePrimaryAssignmentCall(UFortAIEncounterInfo* This, UFortAIAssignmentSettings* AssignmentSettings, AActor* GoalActor);
    static inline UFortAIAssignment* (*CreateEncounterAssignmentOG)(UFortAIEncounterInfo* This, UFortAIAssignmentSettings* AssignmentSettings, AActor* GoalActor) = nullptr;
    static void TryUpgradeSpawnGroupCall(UFortAIEncounterInfo* This, const FGuid& GroupGuid, bool bForEnemySpawner);
    static int32_t GetSpawnGroupCostCall(UFortAISpawnGroup* SpawnGroup, const FFortAISpawnGroupUpgrade* Upgrade, float DifficultyLevel, int32_t NumPlayers);
    static void PickPawnUpgradeCall(const FFortAISpawnGroupUpgrade* Upgrade, const FGameplayTagContainer& EnemyTags, int32_t NumPlayers, void* OutPawnUpgrade);
};
