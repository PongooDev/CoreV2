#pragma once

#include "Components/ActorComponent.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/ScriptInterface.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaLivingWorldVolume;

// A kind of event (13.00's one row: Wildlife).
struct FFortAthenaLivingWorldCategory
{
    DefineUnrealStruct(FFortAthenaLivingWorldCategory, LagerRuntime)

public:
    DefineUProperty(TAssetPtr<UDataTable>, EventTable)
    DefineUProperty(int32_t, MaxCount)
    DefineUProperty(float, Weight)
    DefineUProperty(FGameplayTagContainer, RequirePlaylistTags)
};

// Something that may appear at a place (13.00: a Loot Shark at one POI's water).
struct FFortAthenaLivingWorldEvent
{
    DefineUnrealStruct(FFortAthenaLivingWorldEvent, LagerRuntime)

public:
    DefineUProperty(TAssetPtr<UObject>, EventData)
    DefineUProperty(int32_t, MaxCount)
    DefineUProperty(float, Weight)
    DefineUProperty(FGameplayTagContainer, RequirePlaylistTags)
};

struct FFortAthenaLivingWorldEventDataActorSpawnDescription
{
    DefineUnrealStruct(FFortAthenaLivingWorldEventDataActorSpawnDescription, LagerRuntime)

public:
    DefineUProperty(FGameplayTagQuery, SpawnerDataTagQuery)
    DefineUProperty(bool, bUseProviderTagOverrides)
    DefineUProperty(FGameplayTagQuery, ProviderFiltersTagQueryOverride)
};

class UFortAthenaLivingWorldEventData : public UObject
{
    DefineUnrealClass(UFortAthenaLivingWorldEventData, LagerRuntime)

public:
    DefineUProperty(FGameplayTagQuery, ProviderFiltersTagQuery)
    DefineUStructArrayProperty(FFortAthenaLivingWorldEventDataActorSpawnDescription, ActorDescriptions)
};

class UFortAthenaLivingWorldConfigData : public UObject
{
    DefineUnrealClass(UFortAthenaLivingWorldConfigData, LagerRuntime)

public:
    DefineUProperty(TAssetPtr<UDataTable>, CategoryTable)
    DefineUStructProperty(FScalableFloat, MaxActorCount)
    DefineUStructProperty(FScalableFloat, MaxEventSpawnPerTick)
    DefineUStructProperty(FScalableFloat, MinimumEventGenerationInterval)
};

// An event in the world, an element of the manager's EventInstances (13.00: 48 bytes, as OnSpawnedActorDestroy reads it
// at 0xFFFF8008C9385C60). It stays once its actors are gone, until NextRespawnTime lets it come again.
struct FFortAthenaLivingWorldEventInstance
{
    const FFortAthenaLivingWorldCategory* Category = nullptr;
    const FFortAthenaLivingWorldEvent* Event = nullptr;
    // What the build has here isn't known; nothing intact reads it.
    void* Unknown = nullptr;
    TArray<FWeakObjectPtr> SpawnedActors;
    float NextRespawnTime = 0.0f;
};

static_assert(sizeof(FFortAthenaLivingWorldEventInstance) == 0x30);

// The living world (13.00's Lager plugin, a game state component the plugin adds): 13.00's Loot Sharks. Initialize, which
// OnCurrentPlaylistLoaded's native inlines (13.00 0xFFFF8008C93857E0), the spawner data's preload and
// OnSpawnedActorDestroy are intact; what binds OnCurrentPlaylistLoaded, the tick, the event generation and the point
// providers' registration are stripped. 21.40 keeps GenerateEvents (0x1448381D0) and GenerateEventsFromCategories, which
// the ones here follow; its TrySpawnEvent is an empty stub.
//
// Initialize does nothing while LagerEnabled is 0: the build's own Default.Lager.Enable (AthenaGameData) is, and Epic's
// hotfix turned it on. Core-Backend serves that row.
class UFortAthenaLivingWorldManager : public UActorComponent
{
    DefineUnrealClass(UFortAthenaLivingWorldManager, LagerRuntime)
    DefineUFunction(OnCurrentPlaylistLoaded)
    DefineUFunction(OnSpawnedActorDestroy)
    DefineUFunction(LivingWorldManagerRegisterPointProvider)
    DefineUFunction(LivingWorldManagerUnregisterPointProvider)

public:
    DefineUProperty(TAssetPtr<UFortAthenaLivingWorldConfigData>, LagerConfig)
    DefineUProperty(TArray<FScriptInterface>, PointProviders)
    DefineUProperty(TArray<UClass*>, LoadedSpawnerDataClass)
    DefineUProperty(UObject*, CachedGameState)

    void BeginPlay();
    void LivingWorldManagerRegisterPointProvider(UObject* PointProvider);
    void LivingWorldManagerUnregisterPointProvider(UObject* PointProvider);
    void GenerateEvents();
    // Gives the world's volumes their place and hands them OnCurrentPlaylistLoaded; with bOnlyUnplaced only those that had
    // none, once the match starts and its last POI volumes are placed (AFortPoiManager::HandleMatchHasStarted).
    void PlaceVolumes(bool bOnlyUnplaced);
    // A volume began play after the first PlaceVolumes: the next generation pass places it, with the rest of its level.
    void HandleVolumeBeganPlay();

    // The manager of the world's game state, null without the plugin.
    static UFortAthenaLivingWorldManager* Get(const AActor* Actor);
    static void HookVTables();

private:
    static void BeginPlayHK(UFortAthenaLivingWorldManager* This);
    DECLARE_FUNCTION(execOnCurrentPlaylistLoaded);
    DECLARE_FUNCTION(execLivingWorldManagerRegisterPointProvider);
    DECLARE_FUNCTION(execLivingWorldManagerUnregisterPointProvider);

    void StartGeneration();
    int32_t GetTotalActorCount() const;
    int32_t NumCreaturesIn(const AFortAthenaLivingWorldVolume* Volume) const;
    void GenerateEventsFromCategories(const TArray<const FFortAthenaLivingWorldCategory*>& Categories, int32_t& InOutBudget);
    bool TrySpawnEvent(const FFortAthenaLivingWorldCategory* Category, const FFortAthenaLivingWorldEvent* Event, FFortAthenaLivingWorldEventInstance* Respawn);

    TArray<FFortAthenaLivingWorldEventInstance>& GetEventInstances() const;
    float& GetNextEventGenerationTime() const;
    const FGameplayTagContainer& GetCachedPlaylistContextTags() const;
};
