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
class AFortAthenaPatrolPath;
struct FFortAthenaLivingWorldPointProviderFilterRules;
class UEnvQuery;
class UEnvQueryInstanceBlueprintWrapper;
class UFortServerBotManagerAthena;

// A kind of event (13.00's one row: Wildlife; 14.00 adds Gasket, its bosses, henchmen and Stark robots).
struct FFortAthenaLivingWorldCategory
{
    DefineUnrealStruct(FFortAthenaLivingWorldCategory, LagerRuntime)

public:
    DefineUProperty(TAssetPtr<UDataTable>, EventTable)
    DefineUProperty(int32_t, MaxCount)
    // Priority from 15.10.
    DefineOptionalUProperty(float, Weight)
    DefineOptionalUProperty(float, Priority)
    // From 15.10: its actors don't count towards the config's MaxActorCount, which doesn't hold it back either.
    DefineOptionalUProperty(bool, bExcludeFromGlobalAIBudget)
    // Up to 16.20; 16.30 (CL-16163563) has RequirePlaylistTagQuery instead. MatchesPlaylist reads the one there is.
    DefineUProperty(FGameplayTagContainer, RequirePlaylistTags)
    DefineUProperty(FGameplayTagQuery, RequirePlaylistTagQuery)
    static bool HasPlaylistTags() { return Member_RequirePlaylistTags.IsAvailable(); }
    static bool HasPlaylistTagQuery() { return Member_RequirePlaylistTagQuery.IsAvailable(); }

    float GetPriority() const { return Member_Priority.IsAvailable() ? Priority : Weight; }
    bool IsExcludedFromGlobalAIBudget() const { return Member_bExcludeFromGlobalAIBudget.IsAvailable() && bExcludeFromGlobalAIBudget; }
};

// Something that may appear at a place (13.00: a Loot Shark at one POI's water).
struct FFortAthenaLivingWorldEvent
{
    DefineUnrealStruct(FFortAthenaLivingWorldEvent, LagerRuntime)

public:
    DefineUProperty(TAssetPtr<UObject>, EventData)
    // From 14.00, with MaxSpawnedCount: how often the event may come in one match (-1: no limit).
    DefineUStructProperty(FScalableFloat, IsEnabled)
    DefineUProperty(float, Weight)
    DefineUProperty(FGameplayTagContainer, RequirePlaylistTags)
    // From 15.00: only where the creatures around are fewer than the config's MaxActorDensity.
    DefineOptionalUProperty(bool, bCheckForActorDensity)
    // From 14.10: the event's place has to be inside the storm circle, and when it may come first: from a step of the
    // match and a storm circle on, a random delay after.
    DefineOptionalUProperty(bool, bOnlyInSafeZone)
    DefineOptionalUProperty(uint8_t, ActivationGamePhaseStep)
    DefineOptionalUProperty(int32_t, ActivationSafeZoneIndex)
    DefineOptionalUProperty(float, ActivationMinDelay)
    DefineOptionalUProperty(float, ActivationMaxDelay)

    int32_t GetMaxCount(int32_t SafeZonePhase) const;
    int32_t GetMaxSpawnedCount(int32_t SafeZonePhase) const;

    static bool HasIsEnabled() { return StaticStruct() && Member_IsEnabled.IsAvailable(); }

private:
    // One value up to 14.00, from 14.10 one for each storm circle.
    static inline Reflection::FMemberInfo Member_MaxCount{ &StaticReflectionOwner, TEXT("MaxCount"), sizeof(int32_t), Reflection::EMemberKind::Value };
    static inline Reflection::FMemberInfo Member_MaxCountPerPhase{ &StaticReflectionOwner, TEXT("MaxCount"), sizeof(TArray<float>), Reflection::EMemberKind::Value };
    static inline Reflection::FMemberInfo Member_MaxSpawnedCount{ &StaticReflectionOwner, TEXT("MaxSpawnedCount"), sizeof(int32_t), Reflection::EMemberKind::Value };
    static inline Reflection::FMemberInfo Member_MaxSpawnedCountPerPhase{ &StaticReflectionOwner, TEXT("MaxSpawnedCount"), sizeof(TArray<float>), Reflection::EMemberKind::Value };
};

struct FFortAthenaLivingWorldEventDataActorSpawnDescription
{
    DefineUnrealStruct(FFortAthenaLivingWorldEventDataActorSpawnDescription, LagerRuntime)

public:
    // 15.00 has things as well as characters (what an IO elevator may bring up in place of guards).
    DefineUProperty(TAssetSubclassOf<AActor>, ActorClass)
    static bool HasActorClass() { return Member_ActorClass.IsAvailable(); }
    // One spawner data by name, none in the rows of 13.00 to 15.10: those go by tag.
    DefineOptionalUProperty(TAssetSubclassOf<UObject>, SpawnerData)
    static bool HasSpawnerData() { return Member_SpawnerData.IsAvailable(); }
    DefineUProperty(FGameplayTagQuery, SpawnerDataTagQuery)
    DefineUProperty(bool, bUseProviderTagOverrides)
    DefineUProperty(FGameplayTagQuery, ProviderFiltersTagQueryOverride)
    // From 16.00: at one of the query's points round the event's place instead of a place of its own (a wolf's pack).
    DefineOptionalUProperty(bool, bSpawnAroundDefaultPoint)
    DefineOptionalUProperty(UEnvQuery*, SpawnAroundEnvironmentQuery)
    bool IsSpawnedAroundDefaultPoint() const { return Member_bSpawnAroundDefaultPoint.IsAvailable() && Member_SpawnAroundEnvironmentQuery.IsAvailable() && bSpawnAroundDefaultPoint; }
};

// One of several kinds of place an event may take, by weight.
struct FPointProviderFilterEntry
{
    DefineUnrealStruct(FPointProviderFilterEntry, LagerRuntime)

public:
    DefineUProperty(FGameplayTagQuery, ProviderFiltersTagQuery)
    DefineUStructProperty(FScalableFloat, Weight)
};

class UFortAthenaLivingWorldEventData : public UObject
{
    DefineUnrealClass(UFortAthenaLivingWorldEventData, LagerRuntime)

public:
    DefineUProperty(FGameplayTagQuery, ProviderFiltersTagQuery)
    // From 15.00, in place of the one query when there are any.
    DefineUStructArrayProperty(FPointProviderFilterEntry, ProviderFiltersEntries)
    static bool HasProviderFiltersEntries() { return Member_ProviderFiltersEntries.IsAvailable(); }
    // From 14.00: the phases of the day (a 32-bit mask, a bit for each EFortDayPhase, 0x7FFFFFFF by default: 14.60 0x13119C0)
    // and the water levels it may come in, -1 for any.
    DefineOptionalUProperty(int32_t, TimeOfDayFilters)
    DefineOptionalUProperty(float, WaterLevelIndexMin)
    DefineOptionalUProperty(float, WaterLevelIndexMax)
    static bool HasWorldFilters() { return Member_TimeOfDayFilters.IsAvailable() && Member_WaterLevelIndexMin.IsAvailable() && Member_WaterLevelIndexMax.IsAvailable(); }
    DefineUStructArrayProperty(FFortAthenaLivingWorldEventDataActorSpawnDescription, ActorDescriptions)
    // From 16.00: how many of the ActorDescriptions, from the first on, come at once. 0 in the events that leave them unset.
    DefineUStructProperty(FScalableFloat, MinActorCountToSpawn)
    DefineUStructProperty(FScalableFloat, MaxActorCountToSpawn)
    static bool HasActorCountToSpawn() { return Member_MinActorCountToSpawn.IsAvailable() && Member_MaxActorCountToSpawn.IsAvailable(); }
};

class UFortAthenaLivingWorldConfigData : public UObject
{
    DefineUnrealClass(UFortAthenaLivingWorldConfigData, LagerRuntime)

public:
    DefineUProperty(TAssetPtr<UDataTable>, CategoryTable)
    DefineUStructProperty(FScalableFloat, MaxActorCount)
    DefineUStructProperty(FScalableFloat, MaxEventSpawnPerTick)
    DefineUStructProperty(FScalableFloat, MinimumEventGenerationInterval)
    // From 15.00, for the events with bCheckForActorDensity.
    DefineUStructProperty(FScalableFloat, MaxActorDensity)
    DefineUStructProperty(FScalableFloat, DensityComputationDistance)
    static bool HasActorDensity() { return Member_MaxActorDensity.IsAvailable() && Member_DensityComputationDistance.IsAvailable(); }
};

// An event in the world, an element of the manager's EventInstances. It stays once its actors are gone, until
// NextRespawnTime lets it come again. Unreflected, and laid out as OnSpawnedActorDestroy reads it: 13.00
// (0xFFFF8008C9385C60) has 0x30 bytes, SpawnedActors at +0x18 and NextRespawnTime at +0x28; 14.00 (0x126A4D0) has 0x40, with
// one more array (+0x18, which nothing intact fills) before SpawnedActors (+0x28) and NextRespawnTime (+0x38). 16.00
// (0x397B960) has 0x48: SpawnedActors at +0x30, NextRespawnTime at +0x40 and the actor count its counts read at +0x44.
struct FFortAthenaLivingWorldEventInstance
{
    const FFortAthenaLivingWorldCategory* Category;
    const FFortAthenaLivingWorldEvent* Event;
    // 15.00's counts (0xB9B2A0, 0xB9B1E0, 0xB9B130) take an instance for as many actors as its event data describes.
    FWeakObjectPtr EventData;

    TArray<FWeakObjectPtr>& GetSpawnedActors() { return *reinterpret_cast<TArray<FWeakObjectPtr>*>(reinterpret_cast<uint8_t*>(this) + NextRespawnTimeOffset - sizeof(TArray<FWeakObjectPtr>)); }
    float& GetNextRespawnTime() { return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(this) + NextRespawnTimeOffset); }

    static bool HasActorCount() { return NextRespawnTimeOffset == 0x40; }
    int32_t& GetActorCount() { return *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(this) + NextRespawnTimeOffset + sizeof(float)); }

    static int32_t GetSize() { return NextRespawnTimeOffset + static_cast<int32_t>(sizeof(void*)); }

    static inline int32_t NextRespawnTimeOffset = 0x28;
};

// An event GenerateEventRequests has decided on and ProcessEventRequests is to spawn, an element of the manager's
// PendingEventRequests (21.40's names), the array before EventInstances (15.00 +0x260, 15.10 +0x278). Unreflected: 15.10's counts
// (0xBA5740, 0xBA5810, 0xBA58D0) step 0x28 bytes and read the first three members, the place fills the rest. 16.00's (0x39799F8,
// 0x3979A6C, 0x3979AD0) step 0x30 and add the actor count at +0x28.
struct FFortAthenaLivingWorldEventRequest
{
    const FFortAthenaLivingWorldCategory* Category = nullptr;
    const FFortAthenaLivingWorldEvent* Event = nullptr;
    FWeakObjectPtr EventData;
    FScriptInterface PointProvider;
    int32_t ActorCountToSpawn = 0;

    // Before 16.00 without ActorCountToSpawn: all of the event data's ActorDescriptions.
    static int32_t GetSize() { return FFortAthenaLivingWorldEventInstance::HasActorCount() ? 0x30 : 0x28; }
};
static_assert(sizeof(FFortAthenaLivingWorldEventRequest) == 0x30);

// What the manager keeps of each event while the world runs, the value of EventRuntimeDataMap (21.40's name), the map after
// EventInstances (15.00 +0x280), which Initialize fills. Unreflected; QueryEventBudget (0xB9F1E0) reads both members, and what
// sets them is stripped.
struct FFortAthenaLivingWorldEventRuntimeData
{
    // The world's time from which on the event may come, -1 before its step of the match and storm circle.
    float ActivationTime = -1.0f;
    // The actors of it asked for so far, less those that didn't spawn.
    int32_t SpawnedCount = 0;
    // What its places' tags have to match, and the places that do.
    uint8_t ProviderFilters[0x70]{};
};

// The living world (13.00's Lager plugin, a game state component the plugin adds): 13.00's Loot Sharks. Initialize, which
// OnCurrentPlaylistLoaded's native inlines (13.00 0xFFFF8008C93857E0), the spawner data's preload and
// OnSpawnedActorDestroy are intact; what binds OnCurrentPlaylistLoaded, the tick, the event generation and the point
// providers' registration are stripped. 21.40 keeps the generation, from GenerateEvents (0x1448381D0) to RegisterSpawnedEvent
// (0x1448510C0), and the ones here follow it. 15.10's counts and budget (0xBA5520 to 0xBA58D0, behind QueryEventBudget) are the same
// ones: in actors, an instance or a request standing for as many as its event data describes until it is released.
//
// Initialize does nothing while LagerEnabled is 0: the build's own Default.Lager.Enable (AthenaGameData) is, and Epic's
// hotfix turned it on. Core-Backend serves that row.
//
// 14.00's Gasket events (Doctor Doom, his henchmen, the Stark robots of the Quinjets' landing sites) take their places
// from patrol paths: OnPatrolPathAdded (0x1268BC0) makes each path an AFortAthenaPatrolPathPointProvider in
// RuntimePointProviderList, and all of that class is intact. Initialize gives it the paths already in the world (0x1269170)
// and binds it to the server bot manager's delegate (+0x6B8) for later ones, which AFortAthenaPatrolPath's
// OnCurrentPlaylistLoaded broadcasts; both ask GetServerBotManager, null in this build, which Core gives back to them.
//
// 15.00's IO elevators (BP_IO_Slider) ask QueryEventBudget as a player comes near, enable the places on their platform, call
// RequestEventGeneration and open their doors on whoever has come within 2 seconds. Both natives are intact, but the second
// only sets NextEventGenerationTime for the stripped tick.
//
// 16.00's wildlife comes from it too: PointProviders holds interfaces, an event has a number of actors of its own, and the
// density is counted on a grid (ActorDensityGrid, +0x420) that OnSpawnedActorDestroy still takes an actor out of but nothing
// adds to, so Core counts it from SpawnedPawns as before. Initialize (0x397A170, straight from OnCurrentPlaylistLoaded's native) walks
// the world's patrol paths itself (0x397923C) and binds nothing to the bot manager's delegate.
class UFortAthenaLivingWorldManager : public UActorComponent
{
    DefineUnrealClass(UFortAthenaLivingWorldManager, LagerRuntime)
    DefineUFunction(OnCurrentPlaylistLoaded)
    DefineUFunction(OnSpawnedActorDestroy)
    DefineUFunction(LivingWorldManagerRegisterPointProvider)
    DefineUFunction(LivingWorldManagerUnregisterPointProvider)
    DefineUFunction(OnPatrolPathAdded)
    DefineUFunction(RequestEventGeneration)

public:
    DefineOptionalUProperty(TAssetPtr<UFortAthenaLivingWorldConfigData>, LagerConfig)
    // From 15.10, where LagerConfig became DefaultLagerConfig: the one Initialize (0xBA62E0) chose, from LagerConfigOverrides
    // by the world and the playlist's tags or the default.
    DefineOptionalUProperty(UFortAthenaLivingWorldConfigData*, CachedConfig)
    // Actors, not interfaces (13.00 to 14.00 reflect an object as the inner): the garbage collector walks it so. From 16.00 an
    // array of FScriptInterface: only GetPointProviders and the registering read it.
    DefineUProperty(TArray<AActor*>, PointProviders)
    // From 14.00: the providers OnPatrolPathAdded made.
    DefineUProperty(TArray<AActor*>, RuntimePointProviderList)
    DefineUProperty(TArray<UClass*>, LoadedSpawnerDataClass)
    DefineUProperty(UObject*, CachedGameState)
    // From 15.00.
    DefineOptionalUProperty(UWorld*, CachedWorld)
    DefineUProperty(TArray<AActor*>, SpawnedPawns)
    // From 16.00: the actor the queries round a place run from, which Initialize spawns (Config->EQSActorHelperClass).
    DefineOptionalUProperty(AActor*, EQSHelper)

    void BeginPlay();
    void LivingWorldManagerRegisterPointProvider(UObject* PointProvider);
    void LivingWorldManagerUnregisterPointProvider(UObject* PointProvider);
    void GenerateEvents();
    void RequestEventGeneration();
    // Gives the world's volumes their place and hands them OnCurrentPlaylistLoaded; with bOnlyUnplaced only those that had
    // none, once the match starts and its last POI volumes are placed (AFortPoiManager::HandleMatchHasStarted).
    void PlaceVolumes(bool bOnlyUnplaced);
    // A volume began play after the first PlaceVolumes: the next generation pass places it, with the rest of its level.
    void HandleVolumeBeganPlay();
    // The island's navmesh is built (AthenaNavSystem.cpp).
    void OnNavigationGenerationFinished();
    // Whether an area's search may still find only a part of the island's navmesh: before the first storm
    // circle until it is built, after that until half of the areas' tiles are.
    bool IsIslandNavigationPending();
    // Whether its events are on: from then on a path's own OnCurrentPlaylistLoaded adds it (Initialize took the ones before).
    bool IsGenerating() const;
    void OnPatrolPathAdded(AFortAthenaPatrolPath* PatrolPath);

    // Whether one more creature at the place keeps to MaxActorDensity, as QueryEventBudget counts it (15.10 0xBA5220): the
    // SpawnedPawns within DensityComputationDistance and their own net cull distance.
    bool HasRoomForActorDensity(const FVector& Location) const;

    // "cheat spawnbosses" (Core's name): asks for the bosses of every boss event that is on, whatever the playlist, at their own
    // places, up to the event's count less those there. BossSpawnerData: the build's, loaded. False while the living world is off
    // or its spawner data isn't loaded.
    bool SpawnBosses(const TArray<UClass*>& BossSpawnerData, int32_t& OutRequested, int32_t& OutAlreadyThere, TArray<FString>& OutWithoutPlace);

    // The manager of the world's game state, null without the plugin.
    static UFortAthenaLivingWorldManager* Get(const AActor* Actor);
    static void HookVTables();

private:
    static void BeginPlayHK(UFortAthenaLivingWorldManager* This);
    static UFortServerBotManagerAthena* GetServerBotManagerForInitialize(const UObject* WorldContextObject);
    DECLARE_FUNCTION(execOnCurrentPlaylistLoaded);
    DECLARE_FUNCTION(execLivingWorldManagerRegisterPointProvider);
    DECLARE_FUNCTION(execLivingWorldManagerUnregisterPointProvider);
    DECLARE_FUNCTION(execRequestEventGeneration);
    DECLARE_FUNCTION(execOnEQSRequestFinished);

    static bool HasInterfacePointProviders();
    TArray<AActor*> GetPointProviders() const;
    void StartGeneration();
    UFortAthenaLivingWorldConfigData* GetLagerConfig() const;
    int32_t GetTotalActorCount() const;
    // Actors of the category or the event (null: any) there, waiting for their respawn time or asked for (15.10 0xBA5810, 0xBA58D0).
    int32_t GetActorCount(const FFortAthenaLivingWorldCategory* Category, const FFortAthenaLivingWorldEvent* Event) const;
    int32_t GetActorCount(int32_t EventInstanceIndex) const;
    // All that one request of the event may bring, and the fewest it comes with.
    int32_t GetActorCountToSpawn(const FFortAthenaLivingWorldEvent* Event) const;
    int32_t GetMinActorCountToSpawn(const FFortAthenaLivingWorldEvent* Event) const;
    UFortAthenaLivingWorldEventData* GetEventData(const FFortAthenaLivingWorldEvent* Event) const;
    void GenerateEventsFromCategories(const TArray<const FFortAthenaLivingWorldCategory*>& Categories);
    void ProcessCategory(const FFortAthenaLivingWorldCategory* Category);
    int32_t ComputeCategoryRemainingBudget(const FFortAthenaLivingWorldCategory* Category) const;
    void GenerateEventRequests(const FFortAthenaLivingWorldCategory* Category, const UDataTable* EventTable, int32_t RemainingBudget);
    void AddEventRequest(const FFortAthenaLivingWorldCategory* Category, const FFortAthenaLivingWorldEvent* Event, UFortAthenaLivingWorldEventData* EventData, AActor* PointProvider, int32_t ActorCountToSpawn);
    // Whether one of its actors is a boss (UFortAthenaAISpawnerData::IsBoss).
    bool IsBossEvent(UFortAthenaLivingWorldEventData* EventData) const;
    void ComputeActiveEvents(const UDataTable* EventTable, TArray<const FFortAthenaLivingWorldEvent*>& ActiveEvents, float& ActiveEventsTotalWeight);
    bool IsEventActive(const FFortAthenaLivingWorldEvent* Event) const;
    int32_t GetEventBudget(const FFortAthenaLivingWorldEvent* Event, const FFortAthenaLivingWorldEventRuntimeData& EventRuntimeData, int32_t CurrentSafeZonePhase) const;
    const FFortAthenaLivingWorldEvent* GetRandomEventFromEvents(const TArray<const FFortAthenaLivingWorldEvent*>& ActiveEvents, float ActiveEventsTotalWeight) const;
    void GetSpawnerDatasFromTagQuery(const FGameplayTagQuery& TagQuery, TArray<UClass*>& OutSpawnerDatas) const;
    // The places of any of the event's queries (21.40 keeps them in FLivingWorldEventRuntimeData::MatchingPointProviders).
    void GetMatchingPointProviders(UFortAthenaLivingWorldEventData* EventData, TArray<AActor*>& OutPointProviders) const;
    AActor* GetRandomPointProviderFromEventData(UFortAthenaLivingWorldEventData* EventData, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules) const;
    void GetPointProvidersFromTagQuery(const FGameplayTagQuery& TagQuery, TArray<AActor*>& OutPointProviders) const;
    bool HasActivePointProviders(const TArray<AActor*>& InPointProviders, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules) const;
    AActor* GetRandomPointProviderFromTagQuery(const FGameplayTagQuery& TagQuery, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules) const;
    bool GetValidLocation(AActor* PointProvider, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules, FVector& OutPosition, FRotator& OutRotation) const;
    bool WaitsForGround(const FVector& Location) const;
    void ProcessEventRequestsNextTick();
    void ProcessEventRequests();
    void CreateSpawnRequestFromEventRequest(const FFortAthenaLivingWorldEventRequest& Request);
    // 21.40's flow for bSpawnAroundDefaultPoint: PendingEQSRequests, one at a time since they share the EQSHelper.
    void ProcessEQSRequests();
    void OnEQSRequestFinished(UEnvQueryInstanceBlueprintWrapper* QueryInstance);
    // DefaultPosition: the place of the first actor, where it is known already. PointsAround: where those round it may go.
    void SpawnEventActors(const FFortAthenaLivingWorldEventRequest& Request, AActor* PointProvider, const FTransform* DefaultPosition, TArray<FVector> PointsAround);
    AActor* FindRequestedPointProvider(const FFortAthenaLivingWorldEventRequest& Request) const;
    // PointProvider is null once the request's is gone.
    void CancelEventRequest(const FFortAthenaLivingWorldEventRequest& Request, AActor* PointProvider);
    void OnActorSpawned(AActor* SpawnedActor, AActor* PointProvider, const FVector& PositionFromProvider = FVector());
    void RegisterSpawnedEvent(const FFortAthenaLivingWorldEventRequest& Request, const TArray<AActor*>& SpawnedActors);
    void ReleaseInstances();
    int32_t GetSafeZonePhase() const;
    void RegisterPatrolPathProviders();
    void RegisterWildlifeNavigationInvokers();
    void SearchGroundVolumes(bool bOnlyWithoutPoints);

    // The manager's own members from 15.00, Core's before.
    FFortAthenaLivingWorldEventRuntimeData& FindOrCreateEventRuntimeData(const FFortAthenaLivingWorldEvent* Event) const;
    TArray<FFortAthenaLivingWorldEventRequest> GetPendingEventRequests() const;
    FScriptArray& GetPendingEventRequestsArray() const;
    // The pending ones and those whose query round their place still runs.
    TArray<FFortAthenaLivingWorldEventRequest> GetOpenEventRequests() const;
    int32_t GetNumEventInstances() const;
    FFortAthenaLivingWorldEventInstance& GetEventInstance(int32_t Index) const;
    float& GetNextEventGenerationTime() const;
    const FGameplayTagContainer& GetCachedPlaylistContextTags() const;
};
