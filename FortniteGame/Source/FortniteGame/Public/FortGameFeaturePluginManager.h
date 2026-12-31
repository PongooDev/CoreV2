#pragma once

#include "Containers/Array.h"
#include "Containers/ScriptMap.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class UCurveTable;
class UDataTable;

// The loot tables a game feature adds to the game mode's.
struct FFortGameFeatureLootTableData
{
    DefineUnrealStruct(FFortGameFeatureLootTableData, FortniteGame)
    DefineUProperty(TAssetPtr<UDataTable>, LootTierData)
    DefineUProperty(TAssetPtr<UDataTable>, LootPackageData)
};

// A table and what replaces it, by a tag of the playlist's (TMap<FGameplayTag, TSoftObjectPtr<table>>).
struct FFortGameFeatureDataBaseDataTableOverrides
{
    DefineUnrealStruct(FFortGameFeatureDataBaseDataTableOverrides, FortniteGame)
    DefineUProperty(TAssetPtr<UDataTable>, BaseTable)
    DefineUProperty(FScriptMap, PlaylistToOverrideTableMap)
};

struct FFortGameFeatureDataBaseCurveTableOverrides
{
    DefineUnrealStruct(FFortGameFeatureDataBaseCurveTableOverrides, FortniteGame)
    DefineUProperty(TAssetPtr<UCurveTable>, BaseTable)
    DefineUProperty(FScriptMap, PlaylistToOverrideTableMap)
};

// A GameFeatures plugin's data asset (/HighTower/GameFeatureData).
class UFortGameFeatureData : public UObject
{
    DefineUnrealClass(UFortGameFeatureData, FortniteGame)
    DefineUStructProperty(FFortGameFeatureLootTableData, DefaultLootTableData)
    // TMap<FGameplayTag, FFortGameFeatureLootTableData>, by a tag of the playlist's.
    DefineUProperty(FScriptMap, PlaylistOverrideLootTableData)
    // 14.00: the curves the plugin's items read, and by a tag of the playlist's (TMap<FGameplayTag,
    // TSoftObjectPtr<UCurveTable>>) the table that replaces them.
    DefineUProperty(TAssetPtr<UCurveTable>, DefaultGameData)
    DefineUProperty(FScriptMap, PlaylistOverrideGameData)
    // 15.21 and 16.00 have them, 14.20 doesn't: other tables a playlist replaces (16.00: the characters' services, sales and
    // quests, Arena's crafting formulas and bar prices).
    DefineUStructArrayProperty(FFortGameFeatureDataBaseDataTableOverrides, PlaylistBaseDataTableOverrides)
    DefineUStructArrayProperty(FFortGameFeatureDataBaseCurveTableOverrides, PlaylistBaseCurveTableOverrides)

public:
    // 14.00+. 13.20 to 13.40 have the loot tables without the curves, and are left as they are: 13.40's plugin rows all
    // have weight 0, 13.20's and 13.30's weren't read.
    static bool HasPlaylistTables()
    {
        return StaticClass() && FFortGameFeatureLootTableData::StaticStruct() && Member_DefaultLootTableData.IsAvailable() && Member_PlaylistOverrideLootTableData.IsAvailable()
            && Member_DefaultGameData.IsAvailable() && Member_PlaylistOverrideGameData.IsAvailable();
    }

    // The override whose tag the playlist has, else the defaults.
    const FFortGameFeatureLootTableData& GetLootTableData(const FGameplayTagContainer& PlaylistTags) const;
    // Copies the playlist's override over DefaultGameData, as ApplyPlaylistDataTables does with the playlist's own GameData;
    // without one DefaultGameData has its own rows back.
    void ApplyPlaylistGameData(const FGameplayTagContainer& PlaylistTags) const;
    // Core's name: the same for PlaylistBaseDataTableOverrides and PlaylistBaseCurveTableOverrides.
    void ApplyPlaylistBaseTables(const FGameplayTagContainer& PlaylistTags) const;
};

struct FGameFeaturePluginStateMachineProperties
{
    DefineMovedUnrealStruct(FGameFeaturePluginStateMachineProperties, GameFeatures, FortniteGame)
    // Set once the plugin's data is loaded. From 15.30 a UGameFeatureData, UFortGameFeatureData's base.
    DefineUProperty(UObject*, GameFeatureData)
};

// UGameFeaturePluginStateMachine from 15.30.
class UFortGameFeaturePluginStateMachine : public UObject
{
    DefineMovedRenamedUnrealClass(UFortGameFeaturePluginStateMachine, FortniteGame, UGameFeaturePluginStateMachine, GameFeatures)
    DefineUStructProperty(FGameFeaturePluginStateMachineProperties, StateProperties)
};

// From 12.00 (UGameFeaturesProjectPolicies in 21.40): loads the GameFeatures plugins (FortniteGame/Plugins/GameFeatures,
// 12.21's Hoagie, PhysicsProto and Template), which mounts their content roots (/Hoagie/).
class UFortGameFeaturePluginManager : public UObject
{
    DefineUnrealClass(UFortGameFeaturePluginManager, FortniteGame)
    // TMap<FString, UFortGameFeaturePluginStateMachine*>, by the plugin's URL. From 15.30 UGameFeaturesSubsystem has it.
    DefineUProperty(FScriptMap, GameFeaturePluginStateMachines)

public:
    // UFortGlobals' manager, from 15.30 the UGameFeaturesSubsystem's policies; null where there is none (yet).
    static UFortGameFeaturePluginManager* Get();
    // The data of every plugin that has it loaded.
    TArray<UFortGameFeatureData*> GetGameFeatureData() const;

    // The server's wait for its own game feature, before the manager's init (UEngine::Init's engine subsystems).
    static void Hook();
    // The pass of the plugins that aren't hotfixable, where it still waits after the code patches Hook() asked for were held.
    static void LoadBuiltInGameFeaturePluginsMissed();
    // Before the engine's Start loads the map: a start map (-CoreMap) in a game feature plugin needs the plugin registered.
    static void LoadBuiltInGameFeaturePluginsForStartMap();
};
