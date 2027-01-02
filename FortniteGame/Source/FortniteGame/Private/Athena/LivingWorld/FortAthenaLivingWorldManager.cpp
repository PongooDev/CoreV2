#include "pch.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/AI/FortAthenaPatrolPath.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/LivingWorld/FortAthenaPatrolPathPointProvider.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldVolume.h"
#include "AI/Navigation/NavigationSystem.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Building/BuildingFoundation.h"
#include "Components/BrushComponent.h"
#include "Creative/FortVolumeTimeOfDayComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogLivingWorld, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogLivingWorld)

// UActorComponent::BeginPlay, or the build's override of it.
static void (*BeginPlayOG)(UFortAthenaLivingWorldManager* This) = nullptr;
static FNativeFuncPtr OnCurrentPlaylistLoadedOG = nullptr;
static FWeakObjectPtr CurrentManager;
static UClass* PointProviderInterfaceClass = nullptr;
static UFunction* OnEQSRequestFinishedFunction = nullptr;
// EventInstances (21.40's name), unreflected: 13.00 +0x268, four pointers past CachedGameState, five with 15.00's CachedWorld
// (+0x270). CachedPlaylistContextTags
// (13.00 +0x2C0, 14.00 +0x308) is where OnCurrentPlaylistLoaded keeps its tags, NextEventGenerationTime right before it
// (Initialize sets both).
static int32_t EventInstancesOffset = -1;
static int32_t CachedPlaylistContextTagsOffset = -1;
static bool bPatrolPathDelegateBound = false;

// 21.40's FLivingWorldPendingEQSEventRequest: an event with a place, waiting for the points round it.
struct FLivingWorldPendingEQSEventRequest
{
    FFortAthenaLivingWorldEventRequest Request;
    FTransform DefaultPosition;
};

// The match's generation. The game's own is the component's tick (Initialize enables it), whose body is stripped; a
// timer at the interval that tick waited for does the same.
struct FLivingWorldGeneration
{
    FWeakObjectPtr Manager;
    FTimerHandle Timer;
    int32_t Places = 0;
    int32_t Spawned = 0;
    int32_t Passes = 0;
    bool bReported = false;
    bool bNewVolumes = false;
    // The generation RequestEventGeneration asked for, and the next frame that spawns some of the PendingEventRequests.
    FTimerHandle PassTimer;
    FTimerHandle RequestTimer;
    // Before 15.00, whose manager keeps both itself.
    TMap<const FFortAthenaLivingWorldEvent*, FFortAthenaLivingWorldEventRuntimeData> EventRuntimeDataMap;
    FScriptArray PendingEventRequests;
    TArray<FLivingWorldPendingEQSEventRequest> PendingEQSRequests;
    // The query of the first of them, while it runs.
    FWeakObjectPtr RunningQuery;
    // The volumes on the ground, and the storm circle they were last asked for their points in.
    TArray<FWeakObjectPtr> GroundVolumes;
    int32_t GroundVolumesPhase = 0;
    bool bNavigationGenerationFinished = false;
    // IsIslandNavigationPending at the last pass.
    bool bIslandNavigationPending = false;
    // Why an event didn't come (ELivingWorldRefusal's bits), so that the log has each reason once.
    TMap<const FFortAthenaLivingWorldEvent*, int32_t> Refusals;
    bool bSpawnerDataReported = false;
};

enum ELivingWorldRefusal
{
    NoSpawnerData = 1,
    NoPlace = 2,
    PlacesDisabled = 4,
    NoLocation = 8,
    NoGround = 16,
};

static FLivingWorldGeneration& Generation()
{
    static FLivingWorldGeneration Instance;
    return Instance;
}

// The manager's rows are kept as pointers (the intact OnSpawnedActorDestroy reads them), so their tables stay loaded.
template <class T>
static T* LoadAndKeep(const TAssetPtr<T>& Asset)
{
    T* const Loaded = Asset.LoadSynchronous();
    if (Loaded && !reinterpret_cast<UObject*>(Loaded)->IsRooted())
    {
        reinterpret_cast<UObject*>(Loaded)->AddToRoot();
    }
    return Loaded;
}

static bool MatchesPlaylist(const FGameplayTagContainer& Required, const FGameplayTagContainer& PlaylistContextTags)
{
    return Required.Num() == 0 || PlaylistContextTags.HasAny(Required);
}

static bool MatchesPlaylist(const FFortAthenaLivingWorldCategory* Category, const FGameplayTagContainer& PlaylistContextTags)
{
    if (FFortAthenaLivingWorldCategory::HasPlaylistTags())
    {
        return MatchesPlaylist(Category->RequirePlaylistTags, PlaylistContextTags);
    }
    if (FFortAthenaLivingWorldCategory::HasPlaylistTagQuery())
    {
        const FGameplayTagQuery& Query = Category->RequirePlaylistTagQuery;
        return Query.IsEmpty() || Query.Matches(PlaylistContextTags);
    }
    return true;
}

static UClass* GetActorClassFromSpawnDescription(const FFortAthenaLivingWorldEventDataActorSpawnDescription& Description)
{
    return Description.HasActorClass() ? static_cast<const TAssetSubclassOf<AActor>&>(Description.ActorClass).LoadSynchronous() : nullptr;
}

static UClass* GetSpawnerDataFromSpawnDescription(const FFortAthenaLivingWorldEventDataActorSpawnDescription& Description)
{
    return Description.HasSpawnerData() ? static_cast<const TAssetSubclassOf<UObject>&>(Description.SpawnerData).LoadSynchronous() : nullptr;
}

// The water subsystem's flood height in levels of 384 (15.10 0xBA6E40), -1 without one.
static float GetWaterLevelIndex(UWorld* World)
{
    static UClass* const SubsystemClass = FindObject<UClass>(nullptr, L"/Script/Water.WaterSubsystem");
    static UFunction* const GetOceanFloodHeight = SubsystemClass ? SubsystemClass->FindFunctionByName(FName(L"GetOceanFloodHeight", FNAME_Find)) : nullptr;
    UClass* const LibraryClass = GetOceanFloodHeight ? FindObject<UClass>(nullptr, L"/Script/Engine.SubsystemBlueprintLibrary") : nullptr;
    UObject* const Library = LibraryClass ? LibraryClass->GetDefaultObject() : nullptr;
    if (!Library)
    {
        return -1.0f;
    }
    Reflection::FParams Subsystem(Library->FindFunction(FName(L"GetWorldSubsystem", FNAME_Find)));
    if (!Subsystem.Set(L"ContextObject", static_cast<UObject*>(World)) || !Subsystem.Set(L"Class", reinterpret_cast<UObject*>(SubsystemClass)) || !Subsystem.Call(Library))
    {
        return -1.0f;
    }
    UObject* const WaterSubsystem = Subsystem.Take<UObject*>(L"ReturnValue");
    Reflection::FParams FloodHeight(GetOceanFloodHeight, true);
    return WaterSubsystem && FloodHeight.Call(WaterSubsystem) ? FloodHeight.Take<float>(L"ReturnValue") / 384.0f : -1.0f;
}

// 14.00's rows say so in the hotfixable Default.Lager.Event.*.Enabled (LagerGameData), 1 at 0 and 0 from 1 on.
static bool IsEventEnabled(const FFortAthenaLivingWorldEvent* Event)
{
    return !FFortAthenaLivingWorldEvent::HasIsEnabled() || Event->IsEnabled.GetValueAtLevel(0.0f) > 0.0f;
}

// As the intact OnSpawnedActorDestroy (14.10 0x12BA080) reads MinRespawnTime and MaxRespawnTime: the storm circle's own
// value, the last one once there are no more, 0 with none.
static int32_t GetValueForPhase(const TArray<float>& Values, int32_t SafeZonePhase)
{
    return Values.Num() > 0 ? static_cast<int32_t>(Values[FMath::Clamp(SafeZonePhase, 0, Values.Num() - 1)]) : 0;
}

int32_t FFortAthenaLivingWorldEvent::GetMaxCount(int32_t SafeZonePhase) const
{
    return Member_MaxCountPerPhase.IsAvailable() ? GetValueForPhase(Reflection::AccessMember<TArray<float>>(this, Member_MaxCountPerPhase), SafeZonePhase) : Reflection::AccessMember<int32_t>(this, Member_MaxCount);
}

int32_t FFortAthenaLivingWorldEvent::GetMaxSpawnedCount(int32_t SafeZonePhase) const
{
    if (Member_MaxSpawnedCountPerPhase.IsAvailable())
    {
        return GetValueForPhase(Reflection::AccessMember<TArray<float>>(this, Member_MaxSpawnedCountPerPhase), SafeZonePhase);
    }
    return Member_MaxSpawnedCount.IsAvailable() ? Reflection::AccessMember<int32_t>(this, Member_MaxSpawnedCount) : -1;
}

static FScriptArray& EventInstancesOf(const UFortAthenaLivingWorldManager* Manager)
{
    return *reinterpret_cast<FScriptArray*>(reinterpret_cast<uint8_t*>(const_cast<UFortAthenaLivingWorldManager*>(Manager)) + EventInstancesOffset);
}

int32_t UFortAthenaLivingWorldManager::GetNumEventInstances() const
{
    return EventInstancesOf(this).Num();
}

FFortAthenaLivingWorldEventInstance& UFortAthenaLivingWorldManager::GetEventInstance(int32_t Index) const
{
    return *reinterpret_cast<FFortAthenaLivingWorldEventInstance*>(static_cast<uint8_t*>(EventInstancesOf(this).GetData()) + static_cast<ptrdiff_t>(Index) * FFortAthenaLivingWorldEventInstance::GetSize());
}

FFortAthenaLivingWorldEventRuntimeData& UFortAthenaLivingWorldManager::FindOrCreateEventRuntimeData(const FFortAthenaLivingWorldEvent* Event) const
{
    if (Member_CachedWorld.IsAvailable())
    {
        using FEventMap = TMap<const FFortAthenaLivingWorldEvent*, FFortAthenaLivingWorldEventRuntimeData>;
        FEventMap& Events = *reinterpret_cast<FEventMap*>(reinterpret_cast<uint8_t*>(const_cast<UFortAthenaLivingWorldManager*>(this)) + EventInstancesOffset + sizeof(FScriptArray));
        for (auto& Pair : Events)
        {
            if (Pair.Key == Event)
            {
                return Pair.Value;
            }
        }
    }
    return Generation().EventRuntimeDataMap.FindOrAdd(Event);
}

FScriptArray& UFortAthenaLivingWorldManager::GetPendingEventRequestsArray() const
{
    if (!Member_CachedWorld.IsAvailable())
    {
        return Generation().PendingEventRequests;
    }
    return *reinterpret_cast<FScriptArray*>(reinterpret_cast<uint8_t*>(const_cast<UFortAthenaLivingWorldManager*>(this)) + EventInstancesOffset - sizeof(FScriptArray));
}

TArray<FFortAthenaLivingWorldEventRequest> UFortAthenaLivingWorldManager::GetPendingEventRequests() const
{
    FScriptArray& Array = GetPendingEventRequestsArray();
    const int32_t Size = FFortAthenaLivingWorldEventRequest::GetSize();
    TArray<FFortAthenaLivingWorldEventRequest> Requests;
    for (int32_t Index = 0; Index < Array.Num(); ++Index)
    {
        FFortAthenaLivingWorldEventRequest Request;
        FMemory::Memcpy(&Request, static_cast<const uint8_t*>(Array.GetData()) + static_cast<size_t>(Index) * Size, Size);
        if (!FFortAthenaLivingWorldEventInstance::HasActorCount())
        {
            Request.ActorCountToSpawn = GetActorCountToSpawn(Request.Event);
        }
        Requests.Add(Request);
    }
    return Requests;
}

TArray<FFortAthenaLivingWorldEventRequest> UFortAthenaLivingWorldManager::GetOpenEventRequests() const
{
    TArray<FFortAthenaLivingWorldEventRequest> Requests = GetPendingEventRequests();
    for (const FLivingWorldPendingEQSEventRequest& Pending : Generation().PendingEQSRequests)
    {
        Requests.Add(Pending.Request);
    }
    return Requests;
}

bool UFortAthenaLivingWorldManager::HasInterfacePointProviders()
{
    static const bool bInterfaces = []()
    {
        const UArrayProperty* const Property = StaticClass() ? static_cast<const UArrayProperty*>(StaticClass()->FindPropertyByName(FName(L"PointProviders", FNAME_Find))) : nullptr;
        const UProperty* const Inner = Property ? static_cast<UProperty*>(Property->Inner) : nullptr;
        return Inner && static_cast<int32_t>(Inner->ElementSize) == static_cast<int32_t>(sizeof(FScriptInterface));
    }();
    return bInterfaces;
}

TArray<AActor*> UFortAthenaLivingWorldManager::GetPointProviders() const
{
    if (!HasInterfacePointProviders())
    {
        return PointProviders;
    }
    TArray<AActor*> Actors;
    for (const FScriptInterface& Provider : reinterpret_cast<const TArray<FScriptInterface>&>(static_cast<const TArray<AActor*>&>(PointProviders)))
    {
        Actors.Add(reinterpret_cast<AActor*>(Provider.GetObject()));
    }
    return Actors;
}

UFortAthenaLivingWorldEventData* UFortAthenaLivingWorldManager::GetEventData(const FFortAthenaLivingWorldEvent* Event) const
{
    UObject* const EventData = LoadAndKeep(Event->EventData);
    return EventData && EventData->IsA(UFortAthenaLivingWorldEventData::StaticClass()) ? static_cast<UFortAthenaLivingWorldEventData*>(EventData) : nullptr;
}

int32_t UFortAthenaLivingWorldManager::GetActorCountToSpawn(const FFortAthenaLivingWorldEvent* Event) const
{
    UFortAthenaLivingWorldEventData* const EventData = Event ? GetEventData(Event) : nullptr;
    if (!EventData)
    {
        return 0;
    }
    const int32_t Descriptions = EventData->ActorDescriptions.Num();
    const int32_t MaxCount = UFortAthenaLivingWorldEventData::HasActorCountToSpawn() ? static_cast<int32_t>(EventData->MaxActorCountToSpawn.GetValueAtLevel(0.0f)) : 0;
    return MaxCount > 0 ? FMath::Min(MaxCount, Descriptions) : Descriptions;
}

int32_t UFortAthenaLivingWorldManager::GetMinActorCountToSpawn(const FFortAthenaLivingWorldEvent* Event) const
{
    const int32_t MaxCount = GetActorCountToSpawn(Event);
    const int32_t MinCount = MaxCount > 0 && UFortAthenaLivingWorldEventData::HasActorCountToSpawn() ? static_cast<int32_t>(GetEventData(Event)->MinActorCountToSpawn.GetValueAtLevel(0.0f)) : 0;
    return MinCount > 0 ? FMath::Min(MinCount, MaxCount) : MaxCount;
}

int32_t UFortAthenaLivingWorldManager::GetActorCount(int32_t EventInstanceIndex) const
{
    FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(EventInstanceIndex);
    return FFortAthenaLivingWorldEventInstance::HasActorCount() ? Instance.GetActorCount() : GetActorCountToSpawn(Instance.Event);
}

float& UFortAthenaLivingWorldManager::GetNextEventGenerationTime() const
{
    return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(const_cast<UFortAthenaLivingWorldManager*>(this)) + CachedPlaylistContextTagsOffset - sizeof(void*));
}

const FGameplayTagContainer& UFortAthenaLivingWorldManager::GetCachedPlaylistContextTags() const
{
    return *reinterpret_cast<const FGameplayTagContainer*>(reinterpret_cast<const uint8_t*>(this) + CachedPlaylistContextTagsOffset);
}

UFortAthenaLivingWorldManager* UFortAthenaLivingWorldManager::Get(const AActor* Actor)
{
    // The one that last began play, while its game state is still the world's.
    UWorld* const World = Actor && CurrentManager.Get() ? Actor->GetWorld() : nullptr;
    UFortAthenaLivingWorldManager* const Manager = static_cast<UFortAthenaLivingWorldManager*>(CurrentManager.Get());
    return World && reinterpret_cast<const UObject*>(Manager->GetOwner()) == reinterpret_cast<const UObject*>(World->GetGameState()) ? Manager : nullptr;
}

void UFortAthenaLivingWorldManager::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    AFortGameStateAthena* const GameState = Owner && Owner->Role == ROLE_Authority ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(Owner)) : nullptr;
    UFunction* const Handler = FindStaticFunction_OnCurrentPlaylistLoaded();
    if (!GameState || !Handler || !AFortGameStateAthena::HasCurrentPlaylistLoaded())
    {
        return;
    }
    // 15.00's Initialize (0xB9BCB0) does nothing without CachedWorld, and nothing left in the build sets it or CachedGameState.
    if (Member_CachedWorld.IsAvailable() && Member_CachedGameState.IsAvailable())
    {
        CachedWorld = Owner->GetWorld();
        CachedGameState = reinterpret_cast<UObject*>(GameState);
    }
    CurrentManager = FWeakObjectPtr(this);
    FMulticastScriptDelegate& PlaylistLoaded = GameState->OnCurrentPlaylistLoaded;
    PlaylistLoaded.AddUniqueDynamic(this, Handler->GetFName());
    // The plugin may come up after the playlist did.
    UFortPlaylistAthena* const Playlist = AFortGameStateAthena::HasPlaylistDataLoadState() && GameState->bPlaylistDataIsLoaded ? GameState->GetCurrentPlaylist() : nullptr;
    if (Playlist)
    {
        const FGameplayTagContainer Tags = Playlist->GameplayTagContainer;
        Reflection::FParams Params(Handler, true);
        Params.Set(L"PlaylistName", Playlist->GetFName());
        Params.CopyStruct(L"PlaylistContextTags", &Tags);
        Params.Call(this);
    }
#endif
}

void UFortAthenaLivingWorldManager::BeginPlayHK(UFortAthenaLivingWorldManager* This)
{
    This->BeginPlay();
}

DEFINE_FUNCTION(UFortAthenaLivingWorldManager::execOnCurrentPlaylistLoaded)
{
    OnCurrentPlaylistLoadedOG(Context, TheStack, RESULT_PARAM);
    static_cast<UFortAthenaLivingWorldManager*>(Context)->StartGeneration();
}

void UFortAthenaLivingWorldManager::StartGeneration()
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    UWorld* const World = Owner ? Owner->GetWorld() : nullptr;
    UFortAthenaLivingWorldConfigData* const Config = World ? GetLagerConfig() : nullptr;
    FLivingWorldGeneration& Match = Generation();
    if (World)
    {
        World->GetTimerManager().ClearTimer(Match.Timer);
        World->GetTimerManager().ClearTimer(Match.PassTimer);
        World->GetTimerManager().ClearTimer(Match.RequestTimer);
    }
    Match.PendingEventRequests.Empty();
    Match = FLivingWorldGeneration();
    // Initialize sets the time of the first generation once it is enabled and has its config.
    if (!Config || GetNextEventGenerationTime() <= 0.0f)
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: off (LagerEnabled is 0 without the hotfix of Default.Lager.Enable), so none of its creatures"));
        return;
    }
    Match.Manager = FWeakObjectPtr(this);
    PlaceVolumes(false);
    RegisterWildlifeNavigationInvokers();
    const float Interval = FMath::Max(1.0f, Config->MinimumEventGenerationInterval.GetValueAtLevel(0.0f));
    World->GetTimerManager().SetTimer(Match.Timer, FTimerDelegate::CreateLambda([WeakManager = Match.Manager]()
    {
        if (UObject* const Manager = WeakManager.Get())
        {
            static_cast<UFortAthenaLivingWorldManager*>(Manager)->GenerateEvents();
        }
    }), Interval, true);
    UE_LOG(LogLivingWorld, Log, TEXT("Living world: on, an event at most every %.0f s, %d patrol paths are places for them, later ones come %s"), Interval,
        Member_RuntimePointProviderList.IsAvailable() ? RuntimePointProviderList.Num() : 0, bPatrolPathDelegateBound ? L"through the bot manager" : L"from their BeginPlay");
#endif
}

// Epic's only sets NextEventGenerationTime to now, for the tick to see in the same frame or the next one.
void UFortAthenaLivingWorldManager::RequestEventGeneration()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetOwner()->GetWorld();
    FLivingWorldGeneration& Match = Generation();
    if (Match.Manager.Get() != this || !World)
    {
        return;
    }
    FTimerManager& TimerManager = World->GetTimerManager();
    TimerManager.ClearTimer(Match.PassTimer);
    Match.PassTimer = TimerManager.SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakManager = Match.Manager]()
    {
        if (UObject* const Manager = WeakManager.Get())
        {
            static_cast<UFortAthenaLivingWorldManager*>(Manager)->GenerateEvents();
        }
    }));
#endif
}

DEFINE_FUNCTION(UFortAthenaLivingWorldManager::execRequestEventGeneration)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortAthenaLivingWorldManager* const Manager = static_cast<UFortAthenaLivingWorldManager*>(Context);
    if (UWorld* const World = Manager->GetOwner()->GetWorld())
    {
        Manager->GetNextEventGenerationTime() = World->GetTimeSeconds();
    }
    Manager->RequestEventGeneration();
    P_NATIVE_END;
}

void UFortAthenaLivingWorldManager::HandleVolumeBeganPlay()
{
    FLivingWorldGeneration& Match = Generation();
    Match.bNewVolumes = Match.bNewVolumes || Match.Manager.Get() == this;
}

bool UFortAthenaLivingWorldManager::IsGenerating() const
{
    return Generation().Manager.Get() == this;
}

void UFortAthenaLivingWorldManager::OnPatrolPathAdded(AFortAthenaPatrolPath* PatrolPath)
{
#if WITH_SERVER_CODE
    // The bot manager's delegate has called it already, unless there was no bot manager yet to bind it to.
    UFunction* const Function = !bPatrolPathDelegateBound && IsGenerating() ? FindStaticFunction_OnPatrolPathAdded() : nullptr;
    if (Function && PatrolPath)
    {
        Reflection::FParams Params(Function, true);
        if (Params.Set(L"PatrolPath", PatrolPath))
        {
            Params.Call(this);
        }
    }
#endif
}

UFortServerBotManagerAthena* UFortAthenaLivingWorldManager::GetServerBotManagerForInitialize(const UObject* WorldContextObject)
{
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(WorldContextObject);
    bPatrolPathDelegateBound = BotManager != nullptr;
    return BotManager;
}

void UFortAthenaLivingWorldManager::PlaceVolumes(bool bOnlyUnplaced)
{
#if WITH_SERVER_CODE
    FLivingWorldGeneration& Match = Generation();
    UWorld* const World = GetOwner()->GetWorld();
    // Each volume binds the game state's OnCurrentPlaylistLoaded itself on Epic's server (its BeginPlay, stripped); the
    // manager's hands it on here, once the volume has its shape.
    UFunction* const VolumeHandler = AFortAthenaLivingWorldVolume::FindStaticFunction_OnCurrentPlaylistLoaded();
    if (Match.Manager.Get() != this || !World || !VolumeHandler)
    {
        return;
    }
    const double Start = FPlatformTime::Seconds();
    // One walk for the three classes: each costs 30 to 45 ms on 13.00, and the second time players are in the warmup.
    TArray<AFortPoiVolume*> PoiVolumes;
    TArray<ABuildingFoundation*> Foundations;
    TArray<AFortAthenaLivingWorldVolume*> LivingWorldVolumes;
    for (TObjectIterator<AActor> It; It; ++It)
    {
        UObject* const Object = reinterpret_cast<UObject*>(*It);
        AFortPoiVolume* const PoiVolume = Cast<AFortPoiVolume>(Object);
        ABuildingFoundation* const Foundation = Cast<ABuildingFoundation>(Object);
        AFortAthenaLivingWorldVolume* const Volume = Cast<AFortAthenaLivingWorldVolume>(Object);
        if ((!PoiVolume && !Foundation && !Volume) || It->GetWorld() != World)
        {
            continue;
        }
        if (PoiVolume)
        {
            PoiVolumes.Add(PoiVolume);
        }
        if (Foundation)
        {
            Foundations.Add(Foundation);
        }
        if (Volume)
        {
            LivingWorldVolumes.Add(Volume);
        }
    }
    int32_t Volumes = 0;
    int32_t Placed = 0;
    FString Unplaced;
    for (AFortAthenaLivingWorldVolume* const Volume : LivingWorldVolumes)
    {
        if (reinterpret_cast<UObject*>(Volume)->IsPendingKill() || (bOnlyUnplaced && Volume->GetBrushComponent()))
        {
            continue;
        }
        ++Volumes;
        if (Volume->RestoreBrush(PoiVolumes, Foundations))
        {
            ++Placed;
            Reflection::FParams(VolumeHandler, true).Call(reinterpret_cast<UObject*>(Volume));
            if (!Volume->IsForWater())
            {
                Match.GroundVolumes.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Volume)));
            }
        }
        else
        {
            Unplaced += FString::Printf(L"%s%s", Unplaced.IsEmpty() ? L"" : L", ", *Volume->GetName());
        }
    }
    Match.Places += Placed;
    Match.bReported = Match.bReported && Placed == 0;
    if (Volumes > 0)
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %d of %d areas placed by their POI volumes in %.0f ms%s%s"), Placed, Volumes, (FPlatformTime::Seconds() - Start) * 1000.0, Unplaced.IsEmpty() ? L"" : L"; no place known for ", *Unplaced);
    }
#endif
}

void UFortAthenaLivingWorldManager::LivingWorldManagerRegisterPointProvider(UObject* PointProvider)
{
#if WITH_SERVER_CODE
    if (PointProvider && Natives::UObject_GetInterfaceAddress(PointProvider, PointProviderInterfaceClass))
    {
        AActor* const Added = reinterpret_cast<AActor*>(PointProvider);
        if (GetPointProviders().Contains(Added))
        {
            return;
        }
        TArray<AActor*>& Providers = PointProviders;
        if (HasInterfacePointProviders())
        {
            reinterpret_cast<TArray<FScriptInterface>&>(Providers).Add(FScriptInterface(PointProvider, Natives::UObject_GetInterfaceAddress(PointProvider, PointProviderInterfaceClass)));
        }
        else
        {
            Providers.Add(Added);
        }
        if (!AFortAthenaLivingWorldVolume::FindStaticFunction_OnPointProviderRegistered())
        {
            return;
        }
        // From 14.10 every provider hears of a new one (the interface's OnPointProviderRegistered, which only the volumes
        // answer). Epic's order is unknown: a new volume hears of those before it as well.
        const TArray<AActor*> Registered = GetPointProviders();
        AFortAthenaLivingWorldVolume* const AddedVolume = Cast<AFortAthenaLivingWorldVolume>(PointProvider);
        for (AActor* const Provider : Registered)
        {
            AFortAthenaLivingWorldVolume* const Volume = Provider != Added ? Cast<AFortAthenaLivingWorldVolume>(reinterpret_cast<UObject*>(Provider)) : nullptr;
            if (Volume)
            {
                Volume->OnPointProviderRegistered(Added);
            }
            if (AddedVolume && Provider != Added && GetPointProviders().Contains(Added))
            {
                AddedVolume->OnPointProviderRegistered(Provider);
            }
        }
    }
#endif
}

void UFortAthenaLivingWorldManager::RegisterPatrolPathProviders()
{
#if WITH_SERVER_CODE
    // Epic's OnPatrolPathAdded registers each provider it makes: 14.10's (0x12B7DC0) still ends in the GetWorld() that led
    // to the manager, with the call behind it stripped. The bot manager's delegate calls that function directly, so the
    // next generation pass does it.
    if (!Member_RuntimePointProviderList.IsAvailable() || !AFortAthenaLivingWorldVolume::StaticClass() || !AFortAthenaLivingWorldVolume::FindStaticFunction_OnPointProviderRegistered())
    {
        return;
    }
    const TArray<AActor*> Providers = RuntimePointProviderList;
    for (AActor* const Provider : Providers)
    {
        if (Provider && !reinterpret_cast<UObject*>(Provider)->IsPendingKill())
        {
            LivingWorldManagerRegisterPointProvider(reinterpret_cast<UObject*>(Provider));
        }
    }
#endif
}

int32_t UFortAthenaLivingWorldManager::GetSafeZonePhase() const
{
    // The manager is a component of the game state. CachedGameState isn't there to read: 14.10 took storm circle 1 for 0.
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetOwner()));
    return GameState ? static_cast<int32_t>(GameState->SafeZonePhase) : 0;
}

bool UFortAthenaLivingWorldManager::IsEventActive(const FFortAthenaLivingWorldEvent* Event) const
{
    // 15.10's (0xBA6E40), which the intact QueryEventBudget calls: the step and the circle are from then on.
    if (!IsEventEnabled(Event) || !MatchesPlaylist(Event->RequirePlaylistTags, GetCachedPlaylistContextTags()))
    {
        return false;
    }
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetOwner()));
    UFortAthenaLivingWorldEventData* const EventData = GetEventData(Event);
    if (!GameState || !EventData)
    {
        return false;
    }
    if (UFortAthenaLivingWorldEventData::HasWorldFilters())
    {
        const AFortTimeOfDayManager* const TimeOfDayManager = AFortTimeOfDayManager::HasCurrentDayNightPhase() ? static_cast<AFortTimeOfDayManager*>(GameState->FortTimeOfDayManager) : nullptr;
        const int32_t TimeOfDayFilters = EventData->TimeOfDayFilters;
        // No phase at all would mean never: taken as no filter.
        if (TimeOfDayManager && TimeOfDayFilters != 0 && (TimeOfDayFilters & (1 << TimeOfDayManager->CurrentDayNightPhase)) == 0)
        {
            return false;
        }
        const float WaterLevelIndexMin = EventData->WaterLevelIndexMin;
        const float WaterLevelIndexMax = EventData->WaterLevelIndexMax;
        if (WaterLevelIndexMin != -1.0f || WaterLevelIndexMax != -1.0f)
        {
            const float WaterLevelIndex = GetWaterLevelIndex(GetOwner()->GetWorld());
            if (WaterLevelIndex != -1.0f && ((WaterLevelIndexMin != -1.0f && WaterLevelIndex < WaterLevelIndexMin) || (WaterLevelIndexMax != -1.0f && WaterLevelIndex > WaterLevelIndexMax)))
            {
                return false;
            }
        }
    }
    const uint8_t Step = AFortGameStateAthena::HasGamePhaseStep() ? static_cast<uint8_t>(GameState->GamePhaseStep) : 0;
    return Step >= Event->ActivationGamePhaseStep && GetSafeZonePhase() >= Event->ActivationSafeZoneIndex;
}

void UFortAthenaLivingWorldManager::LivingWorldManagerUnregisterPointProvider(UObject* PointProvider)
{
#if WITH_SERVER_CODE
    TArray<AActor*>& Providers = PointProviders;
    if (HasInterfacePointProviders())
    {
        TArray<FScriptInterface>& Interfaces = reinterpret_cast<TArray<FScriptInterface>&>(Providers);
        for (int32_t Index = Interfaces.Num() - 1; Index >= 0; --Index)
        {
            if (Interfaces[Index].GetObject() == PointProvider)
            {
                Interfaces.RemoveAt(Index);
            }
        }
        return;
    }
    for (int32_t Index = Providers.Num() - 1; Index >= 0; --Index)
    {
        if (Providers[Index] == reinterpret_cast<AActor*>(PointProvider))
        {
            Providers.RemoveAt(Index);
        }
    }
#endif
}

DEFINE_FUNCTION(UFortAthenaLivingWorldManager::execLivingWorldManagerRegisterPointProvider)
{
    P_GET_OBJECT(UObject, PointProvider);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortAthenaLivingWorldManager*>(Context)->LivingWorldManagerRegisterPointProvider(PointProvider);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortAthenaLivingWorldManager::execLivingWorldManagerUnregisterPointProvider)
{
    P_GET_OBJECT(UObject, PointProvider);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortAthenaLivingWorldManager*>(Context)->LivingWorldManagerUnregisterPointProvider(PointProvider);
    P_NATIVE_END;
}

UFortAthenaLivingWorldConfigData* UFortAthenaLivingWorldManager::GetLagerConfig() const
{
    return Member_CachedConfig.IsAvailable() ? static_cast<UFortAthenaLivingWorldConfigData*>(CachedConfig) : LoadAndKeep(LagerConfig);
}

int32_t UFortAthenaLivingWorldManager::GetTotalActorCount() const
{
    int32_t Count = 0;
    for (int32_t Index = 0; Index < GetNumEventInstances(); ++Index)
    {
        const FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(Index);
        Count += Instance.Category && Instance.Category->IsExcludedFromGlobalAIBudget() ? 0 : GetActorCount(Index);
    }
    for (const FFortAthenaLivingWorldEventRequest& Request : GetOpenEventRequests())
    {
        Count += Request.Category && Request.Category->IsExcludedFromGlobalAIBudget() ? 0 : Request.ActorCountToSpawn;
    }
    return Count;
}

int32_t UFortAthenaLivingWorldManager::GetActorCount(const FFortAthenaLivingWorldCategory* Category, const FFortAthenaLivingWorldEvent* Event) const
{
    int32_t Count = 0;
    for (int32_t Index = 0; Index < GetNumEventInstances(); ++Index)
    {
        const FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(Index);
        Count += (!Category || Instance.Category == Category) && (!Event || Instance.Event == Event) ? GetActorCount(Index) : 0;
    }
    for (const FFortAthenaLivingWorldEventRequest& Request : GetOpenEventRequests())
    {
        Count += (!Category || Request.Category == Category) && (!Event || Request.Event == Event) ? Request.ActorCountToSpawn : 0;
    }
    return Count;
}

bool UFortAthenaLivingWorldManager::HasRoomForActorDensity(const FVector& Location) const
{
    UFortAthenaLivingWorldConfigData* const Config = GetLagerConfig();
    if (!Config || !UFortAthenaLivingWorldConfigData::HasActorDensity() || !Member_SpawnedPawns.IsAvailable())
    {
        return true;
    }
    // 16.00's volumes ask for hundreds of points at once, so the pawns are looked up once a frame, and again after each spawn.
    struct FReach
    {
        FVector Location;
        float DistanceSquared;
    };
    static TArray<FReach> Reaches;
    static const UFortAthenaLivingWorldManager* ReachesOwner = nullptr;
    static float ReachesTime = -1.0f;
    static int32_t ReachesPawns = -1;
    static float MaxActorDensity = 0.0f;
    const TArray<AActor*>& Pawns = SpawnedPawns;
    const float Now = GetOwner()->GetWorld()->GetTimeSeconds();
    if (ReachesOwner != this || ReachesTime != Now || ReachesPawns != Pawns.Num())
    {
        ReachesOwner = this;
        ReachesTime = Now;
        ReachesPawns = Pawns.Num();
        MaxActorDensity = Config->MaxActorDensity.GetValueAtLevel(0.0f);
        const float Distance = Config->DensityComputationDistance.GetValueAtLevel(0.0f);
        Reaches.Empty();
        for (AActor* const SpawnedPawn : Pawns)
        {
            if (SpawnedPawn)
            {
                const float Reach = FMath::Sqrt(SpawnedPawn->NetCullDistanceSquared) + Distance;
                Reaches.Add({ SpawnedPawn->GetTransform().GetLocation(), Reach * Reach });
            }
        }
    }
    float ActorDensity = 0.0f;
    for (const FReach& Reach : Reaches)
    {
        const FVector Offset = Reach.Location - Location;
        ActorDensity += Offset.X * Offset.X + Offset.Y * Offset.Y <= Reach.DistanceSquared ? 1.0f : 0.0f;
    }
    return ActorDensity < MaxActorDensity;
}

// A volume on the ground takes its points from the island's navmesh, which has no tiles yet as the playlist loads (Epic's
// server had them by then). So every one of them searches again once the island is built: what it found before may be a part.
void UFortAthenaLivingWorldManager::OnNavigationGenerationFinished()
{
#if WITH_SERVER_CODE
    if (IsGenerating())
    {
        Generation().bNavigationGenerationFinished = true;
        SearchGroundVolumes(false);
    }
#endif
}

bool UFortAthenaLivingWorldManager::IsIslandNavigationPending()
{
#if WITH_SERVER_CODE
    if (!IsGenerating() || Generation().bNavigationGenerationFinished)
    {
        return false;
    }
    if (GetSafeZonePhase() <= 0)
    {
        return true;
    }
    // A match without a warmup (16.00's Battle Lab) is in storm circle 1 seconds after its first tile, and all its wildlife
    // came to the 50 points of that start: 18 frogs on one. After a warmup and a bus half of the tiles are there by then.
    FBox Area;
    for (const FWeakObjectPtr& GroundVolume : Generation().GroundVolumes)
    {
        const AFortAthenaLivingWorldVolume* const Volume = Cast<AFortAthenaLivingWorldVolume>(GroundVolume.Get());
        if (Volume && Volume->GetBrushComponent())
        {
            const FBoxSphereBounds Bounds = Volume->GetBrushComponent()->GetBounds();
            Area += FBox(Bounds.Origin - Bounds.BoxExtent, Bounds.Origin + Bounds.BoxExtent);
        }
    }
    return UAthenaNavSystem::GetPlayerBotTilesShare(GetOwner()->GetWorld(), Area) < 0.5f;
#else
    return false;
#endif
}

void UFortAthenaLivingWorldManager::SearchGroundVolumes(bool bOnlyWithoutPoints)
{
#if WITH_SERVER_CODE
    UFunction* const VolumeHandler = Generation().GroundVolumes.Num() > 0 ? AFortAthenaLivingWorldVolume::FindStaticFunction_OnCurrentPlaylistLoaded() : nullptr;
    if (!VolumeHandler)
    {
        return;
    }
    for (const FWeakObjectPtr& GroundVolume : Generation().GroundVolumes)
    {
        AFortAthenaLivingWorldVolume* const Volume = Cast<AFortAthenaLivingWorldVolume>(GroundVolume.Get());
        if (Volume && (!bOnlyWithoutPoints || Volume->GetValidPoints().Num() == 0))
        {
            // It only runs the query (14.10 0x12B9430): the creatures and their counts are the manager's.
            Reflection::FParams(VolumeHandler, true).Call(reinterpret_cast<UObject*>(Volume));
        }
    }
#endif
}

void UFortAthenaLivingWorldManager::GenerateEvents()
{
#if WITH_SERVER_CODE
    if (Generation().bNewVolumes)
    {
        Generation().bNewVolumes = false;
        PlaceVolumes(true);
    }
    // A first match on a PC builds the island for longer than 14.10's ground events wait, which is until the first storm
    // circle (0 tiles as the playlist loads, 34214 as the bus starts): until it is built each circle is another try.
    // So is the pass by which enough of it is built.
    const bool bWasPending = Generation().bIslandNavigationPending;
    Generation().bIslandNavigationPending = IsIslandNavigationPending();
    if (!Generation().bNavigationGenerationFinished
        && (GetSafeZonePhase() > Generation().GroundVolumesPhase || (bWasPending && !Generation().bIslandNavigationPending)))
    {
        Generation().GroundVolumesPhase = GetSafeZonePhase();
        SearchGroundVolumes(true);
    }
    RegisterPatrolPathProviders();
    // Epic's tick releases them each frame. What is free again matters to a generation only.
    ReleaseInstances();
    UFortAthenaLivingWorldConfigData* const Config = GetLagerConfig();
    UDataTable* const CategoryTable = Config ? LoadAndKeep(Config->CategoryTable) : nullptr;
    // The spawner data's preload (Initialize) is asynchronous.
    if (!CategoryTable || LoadedSpawnerDataClass.Num() == 0 || !UFortServerBotManagerAthena::GetServerBotManager(GetOwner()))
    {
        return;
    }
    FLivingWorldGeneration& Match = Generation();
    ++Match.Passes;
    if (!Match.bSpawnerDataReported)
    {
        Match.bSpawnerDataReported = true;
        FString Names;
        for (UClass* const SpawnerClass : LoadedSpawnerDataClass)
        {
            Names += FString::Printf(L" %s", SpawnerClass ? *SpawnerClass->GetName() : L"none");
        }
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %d spawner data loaded:%s"), LoadedSpawnerDataClass.Num(), *Names);
    }
    if (static_cast<int32_t>(Config->MaxActorCount.GetValueAtLevel(0.0f)) - GetTotalActorCount() > 0)
    {
        TArray<const FFortAthenaLivingWorldCategory*> Categories;
        for (auto& Pair : CategoryTable->GetRowMap())
        {
            Categories.Add(reinterpret_cast<const FFortAthenaLivingWorldCategory*>(Pair.Value));
        }
        GenerateEventsFromCategories(Categories);
    }
    if (GetPendingEventRequestsArray().Num() > 0)
    {
        ProcessEventRequestsNextTick();
        return;
    }
    // The first pass with no room or nothing left to add; the queries behind the points take a few frames each.
    if (!Match.bReported && Match.Passes > 2)
    {
        Match.bReported = true;
        // Their behaviour tree swims along a navmesh: without one they stay where they spawned.
        int32_t OnNavMesh = 0;
        for (int32_t Index = 0; Index < GetNumEventInstances(); ++Index)
        {
            for (const FWeakObjectPtr& Spawned : GetEventInstance(Index).GetSpawnedActors())
            {
                FVector Projected;
                AActor* const Creature = reinterpret_cast<AActor*>(Spawned.Get());
                OnNavMesh += Creature && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(Creature), Creature->GetTransform().GetLocation(), Projected, nullptr, FVector(500.0f, 500.0f, 500.0f)) ? 1 : 0;
            }
        }
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %d areas placed (%d with water to spawn in), %d patrol paths, %d creatures spawned, %d of those there with navmesh by them"), Match.Places, GetPointProviders().Num(),
            Member_RuntimePointProviderList.IsAvailable() ? RuntimePointProviderList.Num() : 0, Match.Spawned, OnNavMesh);
    }
#endif
}

void UFortAthenaLivingWorldManager::GenerateEventsFromCategories(const TArray<const FFortAthenaLivingWorldCategory*>& Categories)
{
#if WITH_SERVER_CODE
    // The enabled categories whose playlist tags match, the first in priority first (21.40 0x1448386E0).
    TArray<const FFortAthenaLivingWorldCategory*> ActiveCategories;
    for (const FFortAthenaLivingWorldCategory* const Category : Categories)
    {
        if (Category && MatchesPlaylist(Category, GetCachedPlaylistContextTags()))
        {
            int32_t Index = 0;
            while (Index < ActiveCategories.Num() && ActiveCategories[Index]->GetPriority() >= Category->GetPriority())
            {
                ++Index;
            }
            ActiveCategories.Insert(Category, Index);
        }
    }
    for (const FFortAthenaLivingWorldCategory* const Category : ActiveCategories)
    {
        ProcessCategory(Category);
    }
#endif
}

void UFortAthenaLivingWorldManager::ProcessCategory(const FFortAthenaLivingWorldCategory* Category)
{
    UDataTable* const EventTable = LoadAndKeep(Category->EventTable);
    const int32_t RemainingBudget = EventTable ? ComputeCategoryRemainingBudget(Category) : 0;
    if (RemainingBudget > 0)
    {
        GenerateEventRequests(Category, EventTable, RemainingBudget);
    }
}

int32_t UFortAthenaLivingWorldManager::ComputeCategoryRemainingBudget(const FFortAthenaLivingWorldCategory* Category) const
{
    const int32_t Remaining = FMath::Max(0, Category->MaxCount - GetActorCount(Category, nullptr));
    if (Category->IsExcludedFromGlobalAIBudget())
    {
        return Remaining;
    }
    return FMath::Min(Remaining, FMath::Max(0, static_cast<int32_t>(GetLagerConfig()->MaxActorCount.GetValueAtLevel(0.0f)) - GetTotalActorCount()));
}

void UFortAthenaLivingWorldManager::ComputeActiveEvents(const UDataTable* EventTable, TArray<const FFortAthenaLivingWorldEvent*>& ActiveEvents, float& ActiveEventsTotalWeight)
{
    const float Now = GetOwner()->GetWorld()->GetTimeSeconds();
    for (auto& Pair : EventTable->GetRowMap())
    {
        const FFortAthenaLivingWorldEvent* const Event = reinterpret_cast<const FFortAthenaLivingWorldEvent*>(Pair.Value);
        if (Event->Weight <= 0.0f || !IsEventActive(Event))
        {
            continue;
        }
        float& ActivationTime = FindOrCreateEventRuntimeData(Event).ActivationTime;
        if (ActivationTime < 0.0f)
        {
            const float MinDelay = Event->ActivationMinDelay;
            ActivationTime = Now + MinDelay + FMath::FRand() * FMath::Max(0.0f, Event->ActivationMaxDelay - MinDelay);
        }
        if (Now >= ActivationTime)
        {
            ActiveEvents.Add(Event);
            ActiveEventsTotalWeight += Event->Weight;
        }
    }
}

int32_t UFortAthenaLivingWorldManager::GetEventBudget(const FFortAthenaLivingWorldEvent* Event, const FFortAthenaLivingWorldEventRuntimeData& EventRuntimeData, int32_t CurrentSafeZonePhase) const
{
    const int32_t Budget = FMath::Max(0, Event->GetMaxCount(CurrentSafeZonePhase) - GetActorCount(nullptr, Event));
    const int32_t MaxSpawnedCount = Event->GetMaxSpawnedCount(CurrentSafeZonePhase);
    return MaxSpawnedCount == -1 ? Budget : FMath::Min(Budget, FMath::Max(0, MaxSpawnedCount - EventRuntimeData.SpawnedCount));
}

const FFortAthenaLivingWorldEvent* UFortAthenaLivingWorldManager::GetRandomEventFromEvents(const TArray<const FFortAthenaLivingWorldEvent*>& ActiveEvents, float ActiveEventsTotalWeight) const
{
    float Roll = FMath::FRand() * ActiveEventsTotalWeight;
    for (const FFortAthenaLivingWorldEvent* const Event : ActiveEvents)
    {
        Roll -= Event->Weight;
        if (Roll <= 0.0f)
        {
            return Event;
        }
    }
    return ActiveEvents.Num() > 0 ? ActiveEvents[ActiveEvents.Num() - 1] : nullptr;
}

void UFortAthenaLivingWorldManager::GetSpawnerDatasFromTagQuery(const FGameplayTagQuery& TagQuery, TArray<UClass*>& OutSpawnerDatas) const
{
    for (UClass* const SpawnerClass : LoadedSpawnerDataClass)
    {
        const UFortAthenaAISpawnerData* const Default = SpawnerClass ? static_cast<const UFortAthenaAISpawnerData*>(SpawnerClass->GetDefaultObject()) : nullptr;
        if (Default && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Default->DescriptorTag, TagQuery))
        {
            OutSpawnerDatas.Add(SpawnerClass);
        }
    }
}

static AFortAthenaPatrolPathPointProvider* CastToPathProvider(AActor* PointProvider)
{
    return AFortAthenaPatrolPathPointProvider::IsAvailable() ? Cast<AFortAthenaPatrolPathPointProvider>(reinterpret_cast<UObject*>(PointProvider)) : nullptr;
}

// Not Epic's: on Epic's servers the navmesh is there with the island, before any creature. Core builds its tiles in the match, and
// 16.00's farm animals come to their coops and pens (Athena.AI.SpawnLocation.World.ChickenCoop, .FarmPen) seconds into the
// warmup. So the tiles around those places are asked for before them.
void UFortAthenaLivingWorldManager::RegisterWildlifeNavigationInvokers()
{
#if WITH_SERVER_CODE
    if (!Member_RuntimePointProviderList.IsAvailable() || !AFortAthenaPatrolPathPointProvider::IsAvailable())
    {
        return;
    }
    int32_t Places = 0;
    for (AActor* const Provider : TArray<AActor*>(RuntimePointProviderList))
    {
        AFortAthenaPatrolPathPointProvider* const PathProvider = Provider ? CastToPathProvider(Provider) : nullptr;
        const bool bWildlife = PathProvider && PathProvider->FiltersTags.GameplayTags.ContainsByPredicate([](const FGameplayTag& Tag) { return Tag.TagName.ToString().Contains(L"SpawnLocation.World."); });
        AFortAthenaPatrolPath* const Path = bWildlife ? PathProvider->GetPatrolPath() : nullptr;
        if (!Path)
        {
            continue;
        }
        ++Places;
        for (AActor* const Point : TArray<AActor*>(Path->PatrolPoints))
        {
            if (Point)
            {
                UAthenaNavSystem::RegisterPlayerBotNavigationInvoker(Point);
            }
        }
    }
    if (Places > 0)
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: the navmesh around %d places of the wildlife is built first"), Places);
    }
#endif
}

void UFortAthenaLivingWorldManager::GetMatchingPointProviders(UFortAthenaLivingWorldEventData* EventData, TArray<AActor*>& OutPointProviders) const
{
    bool bEntries = false;
    if (UFortAthenaLivingWorldEventData::HasProviderFiltersEntries())
    {
        // Initialize (15.10 0xBA6700) leaves out those with an empty query.
        TStructArray<FPointProviderFilterEntry>& Entries = EventData->ProviderFiltersEntries;
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            const FGameplayTagQuery& TagQuery = Entries[Index].ProviderFiltersTagQuery;
            if (TagQuery.IsEmpty())
            {
                continue;
            }
            bEntries = true;
            TArray<AActor*> Matching;
            GetPointProvidersFromTagQuery(TagQuery, Matching);
            for (AActor* const PointProvider : Matching)
            {
                OutPointProviders.AddUnique(PointProvider);
            }
        }
    }
    if (!bEntries)
    {
        GetPointProvidersFromTagQuery(EventData->ProviderFiltersTagQuery, OutPointProviders);
    }
}

// 21.40's GetRandomPointProviderFromEventRuntimeData: one of the event's queries by weight, then any of its places that is on.
AActor* UFortAthenaLivingWorldManager::GetRandomPointProviderFromEventData(UFortAthenaLivingWorldEventData* EventData, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules) const
{
    if (UFortAthenaLivingWorldEventData::HasProviderFiltersEntries())
    {
        TStructArray<FPointProviderFilterEntry>& Entries = EventData->ProviderFiltersEntries;
        float TotalWeight = 0.0f;
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            const FGameplayTagQuery& TagQuery = Entries[Index].ProviderFiltersTagQuery;
            TotalWeight += TagQuery.IsEmpty() ? 0.0f : Entries[Index].Weight.GetValueAtLevel(0.0f);
        }
        float Roll = FMath::FRand() * TotalWeight;
        for (int32_t Index = 0; Index < Entries.Num() && TotalWeight > 0.0f; ++Index)
        {
            const FGameplayTagQuery& TagQuery = Entries[Index].ProviderFiltersTagQuery;
            Roll -= TagQuery.IsEmpty() ? 0.0f : Entries[Index].Weight.GetValueAtLevel(0.0f);
            if (!TagQuery.IsEmpty() && Roll <= 0.0f)
            {
                return GetRandomPointProviderFromTagQuery(TagQuery, ProviderFilterRules);
            }
        }
    }
    return GetRandomPointProviderFromTagQuery(EventData->ProviderFiltersTagQuery, ProviderFilterRules);
}

void UFortAthenaLivingWorldManager::GetPointProvidersFromTagQuery(const FGameplayTagQuery& TagQuery, TArray<AActor*>& OutPointProviders) const
{
    // The registered ones, and the paths' that OnPatrolPathAdded made (14.00 never registers those).
    TArray<AActor*> Providers = GetPointProviders();
    if (Member_RuntimePointProviderList.IsAvailable())
    {
        for (AActor* const Provider : static_cast<const TArray<AActor*>&>(RuntimePointProviderList))
        {
            Providers.AddUnique(Provider);
        }
    }
    for (AActor* const Provider : Providers)
    {
        UObject* const Object = reinterpret_cast<UObject*>(Provider);
        if (!Object || Object->IsPendingKill())
        {
            continue;
        }
        const AFortAthenaLivingWorldVolume* const Volume = Cast<AFortAthenaLivingWorldVolume>(Object);
        const AFortAthenaPatrolPathPointProvider* const PathProvider = CastToPathProvider(Provider);
        const FGameplayTagContainer* const FiltersTags = Volume ? &static_cast<const FGameplayTagContainer&>(Volume->FiltersTags) : PathProvider ? &static_cast<const FGameplayTagContainer&>(PathProvider->FiltersTags) : nullptr;
        if (FiltersTags && (TagQuery.IsEmpty() || UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(*FiltersTags, TagQuery)))
        {
            OutPointProviders.Add(Provider);
        }
    }
}

static bool IsPointProviderEnabled(AActor* PointProvider, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules)
{
    AFortAthenaPatrolPathPointProvider* const PathProvider = CastToPathProvider(PointProvider);
    return PathProvider ? PathProvider->IsEnabled(ProviderFilterRules) : reinterpret_cast<AFortAthenaLivingWorldVolume*>(PointProvider)->IsEnabled(ProviderFilterRules);
}

bool UFortAthenaLivingWorldManager::HasActivePointProviders(const TArray<AActor*>& InPointProviders, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules) const
{
    return InPointProviders.ContainsByPredicate([&ProviderFilterRules](AActor* PointProvider) { return IsPointProviderEnabled(PointProvider, ProviderFilterRules); });
}

AActor* UFortAthenaLivingWorldManager::GetRandomPointProviderFromTagQuery(const FGameplayTagQuery& TagQuery, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules) const
{
    TArray<AActor*> Matching;
    GetPointProvidersFromTagQuery(TagQuery, Matching);
    TArray<AActor*> ValidPointProviders;
    for (AActor* const PointProvider : Matching)
    {
        if (IsPointProviderEnabled(PointProvider, ProviderFilterRules))
        {
            ValidPointProviders.Add(PointProvider);
        }
    }
    return ValidPointProviders.Num() > 0 ? ValidPointProviders[FMath::RandRange(0, ValidPointProviders.Num() - 1)] : nullptr;
}

// Why an event has to wait, once for each reason.
static void ReportRefusal(const FFortAthenaLivingWorldEvent* Event, const UFortAthenaLivingWorldEventData* EventData, int32_t Refusal, int32_t SafeZonePhase)
{
    int32_t& Reported = Generation().Refusals.FindOrAdd(Event);
    if ((Refusal & ~Reported) != 0)
    {
        Reported |= Refusal;
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s has to wait in storm circle %d:%s%s%s%s%s"), *EventData->GetName(), SafeZonePhase,
            (Refusal & NoSpawnerData) != 0 ? L" its spawner data isn't loaded" : L"", (Refusal & NoPlace) != 0 ? L" none of its places is registered" : L"",
            (Refusal & PlacesDisabled) != 0 ? L" its places are full, without points, outside the storm circle or among too many others" : L"", (Refusal & NoLocation) != 0 ? L" its place has no point in the storm circle" : L"",
            (Refusal & NoGround) != 0 ? L" the plot under its place has no level yet" : L"");
    }
}

void UFortAthenaLivingWorldManager::GenerateEventRequests(const FFortAthenaLivingWorldCategory* Category, const UDataTable* EventTable, int32_t RemainingBudget)
{
#if WITH_SERVER_CODE
    TArray<const FFortAthenaLivingWorldEvent*> ActiveEvents;
    float ActiveEventsTotalWeight = 0.0f;
    ComputeActiveEvents(EventTable, ActiveEvents, ActiveEventsTotalWeight);
    const int32_t CurrentSafeZonePhase = GetSafeZonePhase();
    int32_t ActorCount = 0;
    // One draw for each actor there is room for, whether it finds an event or takes one out (21.40 0x144837A57).
    for (int32_t Draw = 0; Draw < RemainingBudget && ActiveEvents.Num() > 0; ++Draw)
    {
        const FFortAthenaLivingWorldEvent* const Event = GetRandomEventFromEvents(ActiveEvents, ActiveEventsTotalWeight);
        UFortAthenaLivingWorldEventData* const EventData = GetEventData(Event);
        const FFortAthenaLivingWorldPointProviderFilterRules ProviderFilterRules{ Event->bOnlyInSafeZone, Event->bCheckForActorDensity };
        const int32_t EventBudget = FMath::Min(GetEventBudget(Event, FindOrCreateEventRuntimeData(Event), CurrentSafeZonePhase), RemainingBudget - ActorCount);
        // What picks the number between the two is stripped: any of them, as far as the budget allows.
        const int32_t MinActorCount = GetMinActorCountToSpawn(Event);
        const int32_t ActorCountToSpawn = FMath::Max(MinActorCount, FMath::Min(EventBudget, FMath::RandRange(MinActorCount, GetActorCountToSpawn(Event))));
        bool bCanSpawn = ActorCountToSpawn > 0 && ActorCountToSpawn <= EventBudget;
        if (bCanSpawn)
        {
            // 21.40's ComputeActiveRuntimeSpawnData: what each description asks for is loaded, and one of the event's places is on.
            int32_t Refusal = 0;
            TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
            for (int32_t Index = 0; Index < Descriptions.Num(); ++Index)
            {
                TArray<UClass*> SpawnerDatas;
                if (!GetActorClassFromSpawnDescription(Descriptions[Index]) && !GetSpawnerDataFromSpawnDescription(Descriptions[Index]))
                {
                    GetSpawnerDatasFromTagQuery(Descriptions[Index].SpawnerDataTagQuery, SpawnerDatas);
                    Refusal |= SpawnerDatas.Num() == 0 ? NoSpawnerData : 0;
                }
            }
            TArray<AActor*> MatchingPointProviders;
            GetMatchingPointProviders(EventData, MatchingPointProviders);
            Refusal |= MatchingPointProviders.Num() == 0 ? NoPlace : HasActivePointProviders(MatchingPointProviders, ProviderFilterRules) ? 0 : PlacesDisabled;
            bCanSpawn = Refusal == 0;
            if (!bCanSpawn)
            {
                ReportRefusal(Event, EventData, Refusal, CurrentSafeZonePhase);
            }
        }
        if (!bCanSpawn)
        {
            ActiveEvents.RemoveSingle(Event);
            ActiveEventsTotalWeight -= Event->Weight;
            continue;
        }
        AActor* const PointProvider = GetRandomPointProviderFromEventData(EventData, ProviderFilterRules);
        if (!PointProvider)
        {
            continue;
        }
        AddEventRequest(Category, Event, EventData, PointProvider, ActorCountToSpawn);
        ActorCount += ActorCountToSpawn;
    }
#endif
}

void UFortAthenaLivingWorldManager::AddEventRequest(const FFortAthenaLivingWorldCategory* Category, const FFortAthenaLivingWorldEvent* Event, UFortAthenaLivingWorldEventData* EventData, AActor* PointProvider, int32_t ActorCountToSpawn)
{
#if WITH_SERVER_CODE
    // A path counts its creatures from the request on (MaxConcurrentUsage).
    if (AFortAthenaPatrolPathPointProvider* const PathProvider = CastToPathProvider(PointProvider))
    {
        for (int32_t Index = 0; Index < ActorCountToSpawn; ++Index)
        {
            PathProvider->OnEventRequested();
        }
    }
    FFortAthenaLivingWorldEventRequest Request;
    Request.Category = Category;
    Request.Event = Event;
    Request.EventData = FWeakObjectPtr(reinterpret_cast<UObject*>(EventData));
    Request.PointProvider = FScriptInterface(reinterpret_cast<UObject*>(PointProvider), Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(PointProvider), PointProviderInterfaceClass));
    Request.ActorCountToSpawn = ActorCountToSpawn;
    FScriptArray& PendingEventRequests = GetPendingEventRequestsArray();
    const int32_t RequestSize = FFortAthenaLivingWorldEventRequest::GetSize();
    const int32_t RequestIndex = PendingEventRequests.AddZeroed(1, RequestSize);
    FMemory::Memcpy(static_cast<uint8_t*>(PendingEventRequests.GetData()) + static_cast<size_t>(RequestIndex) * RequestSize, &Request, RequestSize);
    FindOrCreateEventRuntimeData(Event).SpawnedCount += ActorCountToSpawn;
#endif
}

bool UFortAthenaLivingWorldManager::IsBossEvent(UFortAthenaLivingWorldEventData* EventData) const
{
    TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
    for (int32_t Index = 0; Index < Descriptions.Num(); ++Index)
    {
        TArray<UClass*> SpawnerDatas;
        if (UClass* const SpawnerData = GetSpawnerDataFromSpawnDescription(Descriptions[Index]))
        {
            SpawnerDatas.Add(SpawnerData);
        }
        else if (!GetActorClassFromSpawnDescription(Descriptions[Index]) && !Descriptions[Index].SpawnerDataTagQuery.IsEmpty())
        {
            GetSpawnerDatasFromTagQuery(Descriptions[Index].SpawnerDataTagQuery, SpawnerDatas);
        }
        if (SpawnerDatas.ContainsByPredicate([](const UClass* SpawnerData) { return UFortAthenaAISpawnerData::IsBoss(SpawnerData); }))
        {
            return true;
        }
    }
    return false;
}

// Core's, for "cheat spawnbosses": the season's boss events in a match whose playlist has no category for them, or whose bosses are
// gone. The rows that are off belong to other seasons or days. The requests go the generation's own way, MaxEventSpawnPerTick a
// frame, so the spawns are spread out and the bosses count and patrol as the match's own do.
bool UFortAthenaLivingWorldManager::SpawnBosses(const TArray<UClass*>& BossSpawnerData, int32_t& OutRequested, int32_t& OutAlreadyThere, TArray<FString>& OutWithoutPlace)
{
#if WITH_SERVER_CODE
    OutRequested = 0;
    OutAlreadyThere = 0;
    UFortAthenaLivingWorldConfigData* const Config = IsGenerating() ? GetLagerConfig() : nullptr;
    UDataTable* const CategoryTable = Config ? LoadAndKeep(Config->CategoryTable) : nullptr;
    if (!CategoryTable || LoadedSpawnerDataClass.Num() == 0 || !UFortServerBotManagerAthena::GetServerBotManager(GetOwner()))
    {
        return false;
    }
    // Initialize loads the spawner data of the playlist's own categories only (15.21's Team Rumble: no Mandalorian, no Predator).
    for (UClass* const SpawnerData : BossSpawnerData)
    {
        LoadedSpawnerDataClass.AddUnique(SpawnerData);
    }
    RegisterPatrolPathProviders();
    ReleaseInstances();
    const int32_t CurrentSafeZonePhase = GetSafeZonePhase();
    TArray<const FFortAthenaLivingWorldEvent*> Seen;
    for (auto& CategoryPair : CategoryTable->GetRowMap())
    {
        const FFortAthenaLivingWorldCategory* const Category = reinterpret_cast<const FFortAthenaLivingWorldCategory*>(CategoryPair.Value);
        UDataTable* const EventTable = Category ? LoadAndKeep(Category->EventTable) : nullptr;
        if (!EventTable)
        {
            continue;
        }
        for (auto& Pair : EventTable->GetRowMap())
        {
            const FFortAthenaLivingWorldEvent* const Event = reinterpret_cast<const FFortAthenaLivingWorldEvent*>(Pair.Value);
            UFortAthenaLivingWorldEventData* const EventData = Event && Event->Weight > 0.0f && IsEventEnabled(Event) && !Seen.Contains(Event) ? GetEventData(Event) : nullptr;
            const int32_t ActorCountToSpawn = EventData && IsBossEvent(EventData) ? GetActorCountToSpawn(Event) : 0;
            if (ActorCountToSpawn <= 0)
            {
                continue;
            }
            Seen.Add(Event);
            // The living and the asked for. An instance whose boss is gone still takes up the generation's own count.
            int32_t Count = 0;
            for (int32_t Index = 0; Index < GetNumEventInstances(); ++Index)
            {
                FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(Index);
                Count += Instance.Event == Event && Instance.GetSpawnedActors().ContainsByPredicate([](const FWeakObjectPtr& Spawned)
                {
                    // An eliminated one's pawn stays for some seconds.
                    AFortPawn* const Pawn = Cast<AFortPawn>(Spawned.Get());
                    return Pawn && !Pawn->IsDead();
                }) ? 1 : 0;
            }
            for (const FFortAthenaLivingWorldEventRequest& Request : GetOpenEventRequests())
            {
                Count += Request.Event == Event ? 1 : 0;
            }
            OutAlreadyThere += Count;
            const int32_t MaxCount = FMath::Max(1, FMath::Max(Event->GetMaxCount(0), Event->GetMaxCount(CurrentSafeZonePhase)) / ActorCountToSpawn);
            TArray<AActor*> Places;
            GetMatchingPointProviders(EventData, Places);
            bool bPlaced = Count > 0;
            while (Count < MaxCount)
            {
                // Once requested, a path is on only while it has room for one more.
                TArray<AActor*> Free;
                for (AActor* const Place : Places)
                {
                    if (IsPointProviderEnabled(Place, { Event->bOnlyInSafeZone, false }))
                    {
                        Free.Add(Place);
                    }
                }
                if (Free.Num() == 0)
                {
                    break;
                }
                AActor* const Place = Free[FMath::RandRange(0, Free.Num() - 1)];
                Places.RemoveSingle(Place);
                AddEventRequest(Category, Event, EventData, Place, ActorCountToSpawn);
                ++Count;
                ++OutRequested;
                bPlaced = true;
            }
            UE_LOG(LogLivingWorld, Log, TEXT("Living world: bosses of %s: %d of %d there or asked for, %d places left"), *EventData->GetName(), Count, MaxCount, Places.Num());
            if (!bPlaced)
            {
                OutWithoutPlace.Add(EventData->GetName());
            }
        }
    }
    if (GetPendingEventRequestsArray().Num() > 0)
    {
        ProcessEventRequestsNextTick();
    }
    return true;
#else
    return false;
#endif
}

// Epic's component tick does this each frame, MaxEventSpawnPerTick at a time. The build's has no tick of its own (15.10's vtable
// has UActorComponent's), so the engine's timers give the frames there is something to do in.
void UFortAthenaLivingWorldManager::ProcessEventRequestsNextTick()
{
#if WITH_SERVER_CODE
    FLivingWorldGeneration& Match = Generation();
    FTimerManager& TimerManager = GetOwner()->GetWorld()->GetTimerManager();
    TimerManager.ClearTimer(Match.RequestTimer);
    Match.RequestTimer = TimerManager.SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakManager = Match.Manager]()
    {
        if (UObject* const Manager = WeakManager.Get())
        {
            static_cast<UFortAthenaLivingWorldManager*>(Manager)->ProcessEventRequests();
        }
    }));
#endif
}

void UFortAthenaLivingWorldManager::ProcessEventRequests()
{
#if WITH_SERVER_CODE
    UFortAthenaLivingWorldConfigData* const Config = GetLagerConfig();
    // A copy: what spawns may ask for more, which comes after these.
    const TArray<FFortAthenaLivingWorldEventRequest> Requests = GetPendingEventRequests();
    const int32_t Count = FMath::Min(Requests.Num(), Config ? FMath::Max(1, static_cast<int32_t>(Config->MaxEventSpawnPerTick.GetValueAtLevel(0.0f))) : 0);
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        CreateSpawnRequestFromEventRequest(Requests[Index]);
    }
    FScriptArray& PendingEventRequests = GetPendingEventRequestsArray();
    PendingEventRequests.Remove(0, Count, FFortAthenaLivingWorldEventRequest::GetSize());
    if (Count > 0 && PendingEventRequests.Num() > 0)
    {
        ProcessEventRequestsNextTick();
    }
#endif
}

void UFortAthenaLivingWorldManager::CancelEventRequest(const FFortAthenaLivingWorldEventRequest& Request, AActor* PointProvider)
{
    const int32_t ActorCountToSpawn = Request.ActorCountToSpawn;
    if (AFortAthenaPatrolPathPointProvider* const PathProvider = CastToPathProvider(PointProvider))
    {
        for (int32_t Index = 0; Index < ActorCountToSpawn; ++Index)
        {
            PathProvider->OnSpawnedActorFailed();
        }
    }
    FindOrCreateEventRuntimeData(Request.Event).SpawnedCount -= ActorCountToSpawn;
}

// 21.40's (0x144831580) gives one request with all of the event's actors to the AI spawner system and hears of each in
// OnActorSpawned. These builds have no such system: the intact SpawnAI makes the pawn at once.
void UFortAthenaLivingWorldManager::CreateSpawnRequestFromEventRequest(const FFortAthenaLivingWorldEventRequest& Request)
{
#if WITH_SERVER_CODE
    const FFortAthenaLivingWorldEvent* const Event = Request.Event;
    UFortAthenaLivingWorldEventData* const EventData = GetEventData(Event);
    AActor* const PointProvider = FindRequestedPointProvider(Request);
    if (!UFortServerBotManagerAthena::GetServerBotManager(GetOwner()) || !PointProvider)
    {
        CancelEventRequest(Request, PointProvider);
        return;
    }
    bool bAround = false;
    TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
    for (int32_t Index = 0; Index < FMath::Min(Request.ActorCountToSpawn, Descriptions.Num()); ++Index)
    {
        bAround |= Descriptions[Index].IsSpawnedAroundDefaultPoint();
    }
    if (!bAround)
    {
        SpawnEventActors(Request, PointProvider, nullptr, TArray<FVector>());
        return;
    }
    FVector Position;
    FRotator Rotation;
    if (!GetValidLocation(PointProvider, { Event->bOnlyInSafeZone, Event->bCheckForActorDensity }, Position, Rotation))
    {
        ReportRefusal(Event, EventData, NoLocation, GetSafeZonePhase());
        CancelEventRequest(Request, PointProvider);
        return;
    }
    FLivingWorldPendingEQSEventRequest Pending;
    Pending.Request = Request;
    Pending.DefaultPosition.Translation = Position;
    Pending.DefaultPosition.Rotation = Rotation.Quaternion();
    Generation().PendingEQSRequests.Add(Pending);
    ProcessEQSRequests();
#endif
}

// The request isn't reflected, so its place may be gone, or switched off (an elevator that went down again).
AActor* UFortAthenaLivingWorldManager::FindRequestedPointProvider(const FFortAthenaLivingWorldEventRequest& Request) const
{
    TArray<AActor*> MatchingPointProviders;
    if (UFortAthenaLivingWorldEventData* const EventData = GetEventData(Request.Event))
    {
        GetMatchingPointProviders(EventData, MatchingPointProviders);
    }
    AActor* const Requested = reinterpret_cast<AActor*>(Request.PointProvider.GetObject());
    return MatchingPointProviders.Contains(Requested) ? Requested : nullptr;
}

// 21.40's (0x14484E910) runs from the tick and gives a query up after a while. Here the query's own end starts the next one.
void UFortAthenaLivingWorldManager::ProcessEQSRequests()
{
#if WITH_SERVER_CODE
    FLivingWorldGeneration& Match = Generation();
    while (Match.PendingEQSRequests.Num() > 0 && !Match.RunningQuery.Get())
    {
        const FLivingWorldPendingEQSEventRequest Pending = Match.PendingEQSRequests[0];
        UFortAthenaLivingWorldEventData* const EventData = GetEventData(Pending.Request.Event);
        UEnvQuery* Query = nullptr;
        if (EventData)
        {
            TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
            for (int32_t Index = 0; Index < Descriptions.Num() && !Query; ++Index)
            {
                Query = Descriptions[Index].IsSpawnedAroundDefaultPoint() ? static_cast<UEnvQuery*>(Descriptions[Index].SpawnAroundEnvironmentQuery) : nullptr;
            }
        }
        AActor* const Helper = Member_EQSHelper.IsAvailable() ? static_cast<AActor*>(EQSHelper) : nullptr;
        UEnvQueryInstanceBlueprintWrapper* Instance = nullptr;
        if (Query && Helper && OnEQSRequestFinishedFunction && Helper->SetActorLocation(Pending.DefaultPosition.GetLocation()))
        {
            Instance = UEnvQueryManager::RunEQSQuery(reinterpret_cast<UObject*>(GetOwner()), Query, reinterpret_cast<UObject*>(Helper), EEnvQueryRunMode::AllMatching, nullptr);
        }
        if (!Instance || UEnvQueryManager::IsQueryRunning(Instance) == TOptional<bool>(false))
        {
            // Without the points they all come up at the place itself.
            OnEQSRequestFinished(nullptr);
            continue;
        }
        Match.RunningQuery = FWeakObjectPtr(Instance);
        FMulticastScriptDelegate& Finished = Instance->OnQueryFinishedEvent;
        Finished.AddUniqueDynamic(this, OnEQSRequestFinishedFunction->GetFName());
    }
#endif
}

void UFortAthenaLivingWorldManager::OnEQSRequestFinished(UEnvQueryInstanceBlueprintWrapper* QueryInstance)
{
#if WITH_SERVER_CODE
    FLivingWorldGeneration& Match = Generation();
    // One of an earlier match's.
    if (Match.PendingEQSRequests.Num() == 0 || (QueryInstance && Match.RunningQuery.Get() != reinterpret_cast<UObject*>(QueryInstance)))
    {
        return;
    }
    Match.RunningQuery = FWeakObjectPtr();
    const FLivingWorldPendingEQSEventRequest Pending = Match.PendingEQSRequests[0];
    Match.PendingEQSRequests.RemoveAt(0);
    AActor* const PointProvider = FindRequestedPointProvider(Pending.Request);
    if (!PointProvider || !UFortServerBotManagerAthena::GetServerBotManager(GetOwner()))
    {
        CancelEventRequest(Pending.Request, PointProvider);
        return;
    }
    SpawnEventActors(Pending.Request, PointProvider, &Pending.DefaultPosition, QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>());
#endif
}

DEFINE_FUNCTION(UFortAthenaLivingWorldManager::execOnEQSRequestFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortAthenaLivingWorldManager* const Manager = static_cast<UFortAthenaLivingWorldManager*>(Context);
    if (Manager->IsGenerating())
    {
        Manager->OnEQSRequestFinished(QueryInstance);
        Manager->ProcessEQSRequests();
    }
    P_NATIVE_END;
}

void UFortAthenaLivingWorldManager::SpawnEventActors(const FFortAthenaLivingWorldEventRequest& Request, AActor* PointProvider, const FTransform* DefaultPosition, TArray<FVector> PointsAround)
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    const FFortAthenaLivingWorldEvent* const Event = Request.Event;
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(Owner);
    UFortAthenaLivingWorldEventData* const EventData = GetEventData(Event);
    const FFortAthenaLivingWorldPointProviderFilterRules ProviderFilterRules{ Event->bOnlyInSafeZone, Event->bCheckForActorDensity };
    TArray<AActor*> SpawnedActors;
    TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
    for (int32_t Index = 0; Index < FMath::Min(Request.ActorCountToSpawn, Descriptions.Num()); ++Index)
    {
        const FFortAthenaLivingWorldEventDataActorSpawnDescription& Description = Descriptions[Index];
        AActor* Place = PointProvider;
        if (Description.bUseProviderTagOverrides)
        {
            Place = GetRandomPointProviderFromTagQuery(Description.ProviderFiltersTagQueryOverride, ProviderFilterRules);
            if (AFortAthenaPatrolPathPointProvider* const PathProvider = CastToPathProvider(PointProvider))
            {
                PathProvider->OnSpawnedActorFailed();
            }
            if (AFortAthenaPatrolPathPointProvider* const PathProvider = Place ? CastToPathProvider(Place) : nullptr)
            {
                PathProvider->OnEventRequested();
            }
        }
        FVector SpawnLocation;
        FRotator SpawnRotation;
        if (DefaultPosition && Place == PointProvider && (Index == 0 || Description.IsSpawnedAroundDefaultPoint()))
        {
            SpawnLocation = DefaultPosition->GetLocation();
            SpawnRotation = DefaultPosition->Rotation.Rotator();
            if (Index > 0 && PointsAround.Num() > 0)
            {
                const int32_t Point = FMath::RandRange(0, PointsAround.Num() - 1);
                SpawnLocation = PointsAround[Point];
                PointsAround.RemoveAt(Point);
            }
        }
        else if (!Place || !GetValidLocation(Place, ProviderFilterRules, SpawnLocation, SpawnRotation))
        {
            ReportRefusal(Event, EventData, NoLocation, GetSafeZonePhase());
            OnActorSpawned(nullptr, Place);
            continue;
        }
        // Not spawned, so a later generation asks for it again.
        if (CastToPathProvider(Place) && WaitsForGround(SpawnLocation))
        {
            ReportRefusal(Event, EventData, NoGround, GetSafeZonePhase());
            OnActorSpawned(nullptr, Place);
            continue;
        }
        AActor* SpawnedActor = nullptr;
        if (UClass* const ActorClass = GetActorClassFromSpawnDescription(Description))
        {
            FTransform SpawnTransform = CastToPathProvider(Place) ? Place->GetTransform() : FTransform();
            SpawnTransform.Translation = SpawnLocation;
            SpawnedActor = Owner->GetWorld()->SpawnActor(ActorClass, &SpawnTransform);
        }
        else
        {
            TArray<UClass*> SpawnerDatas;
            if (UClass* const SpawnerData = GetSpawnerDataFromSpawnDescription(Description))
            {
                SpawnerDatas.Add(SpawnerData);
            }
            else
            {
                GetSpawnerDatasFromTagQuery(Description.SpawnerDataTagQuery, SpawnerDatas);
            }
            UObject* const ComponentList = SpawnerDatas.Num() > 0 ? UFortAthenaAISpawnerData::CreateComponentListFromClass(SpawnerDatas[FMath::RandRange(0, SpawnerDatas.Num() - 1)], reinterpret_cast<UObject*>(BotManager)) : nullptr;
            APawn* const Pawn = ComponentList ? BotManager->SpawnAI(SpawnLocation, SpawnRotation, ComponentList) : nullptr;
            if (Pawn)
            {
                UAthenaNavSystem::RegisterCreatureNavigationInvoker(reinterpret_cast<AActor*>(Pawn));
                SpawnedActor = reinterpret_cast<AActor*>(Pawn);
            }
        }
        OnActorSpawned(SpawnedActor, Place, SpawnLocation);
        if (!SpawnedActor)
        {
            UE_LOG(LogLivingWorld, Warning, TEXT("Living world: %s didn't spawn at %s (%.0f, %.0f, %.0f)"), *EventData->GetName(), *Place->GetName(), SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z);
            continue;
        }
        SpawnedActors.Add(SpawnedActor);
        FVector Bed;
        const bool bBed = UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(Owner), SpawnLocation + FVector(0.0f, 0.0f, 50000.0f), SpawnLocation - FVector(0.0f, 0.0f, 50000.0f), 0, false, false, Bed);
        const FVector At = SpawnedActor->GetTransform().GetLocation();
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s of %s spawned at %s (%.0f, %.0f, %.0f), asked for at (%.0f, %.0f, %.0f), the bed at %s"), *SpawnedActor->GetName(), *EventData->GetName(), *Place->GetName(),
            At.X, At.Y, At.Z, SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z, bBed ? *FString::Printf(L"%.0f", Bed.Z) : L"no depth found");
    }
    RegisterSpawnedEvent(Request, SpawnedActors);
#endif
}

// Whether Location stands on a dynamic plot whose level isn't in yet. The Colossal Coliseum (15.00 on) has no ground of its own:
// Apollo_Arena_Swap turns on one of the three or four LF_Apollo_9x12_ArenaFloor plots, all StartDisabled in one spot, up to half
// a second after the initial navigation lock goes, and the first generation is before that. The Gladiator then stood on the
// terrain 290 under the arena for the whole match (#1269). The plots are picked before the bus, so nothing waits longer.
bool UFortAthenaLivingWorldManager::WaitsForGround(const FVector& Location) const
{
    UWorld* const World = GetOwner()->GetWorld();
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetOwner()));
    if (!GameState || GameState->GamePhase > EAthenaGamePhase::GetWarmup() || !ABuildingFoundation::HasLevelStreamInfo() || !ULevel::HasIsVisible())
    {
        return false;
    }
    TOptional<float> PlotHeight;
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(reinterpret_cast<UObject*>(World), ABuildingFoundation::StaticClass()))
    {
        ABuildingFoundation* const Foundation = reinterpret_cast<ABuildingFoundation*>(Actor);
        if (Foundation->DynamicFoundationType == static_cast<uint8_t>(EDynamicFoundationType::Static))
        {
            continue;
        }
        // The plot's slab (the arena's is 32 high, just under its floor), so only its outline counts.
        const FBox Box = Foundation->StreamingBoundingBox;
        const FVector Local = Foundation->GetTransform().InverseTransformPosition(Location);
        if (!Box.IsValid || Local.X < Box.Min.X || Local.X > Box.Max.X || Local.Y < Box.Min.Y || Local.Y > Box.Max.Y || Local.Z < 0.0f)
        {
            continue;
        }
        const ULevelStreaming* const Streaming = Foundation->LevelStreamInfo;
        const ULevel* const Level = Streaming ? static_cast<ULevel*>(Streaming->LoadedLevel) : nullptr;
        if (Level && Level->bIsVisible)
        {
            return false;
        }
        const float Height = Foundation->GetTransform().GetLocation().Z;
        PlotHeight = FMath::Max(PlotHeight.Get(Height), Height);
    }
    // A plot the calendar leaves off can have the map's own ground at its height.
    FVector Ground;
    return PlotHeight.IsSet() && !(UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(World), Location, Location - FVector(0.0f, 0.0f, 50000.0f), 0, false, false, Ground) && Ground.Z >= PlotHeight.GetValue() - 10.0f);
}

bool UFortAthenaLivingWorldManager::GetValidLocation(AActor* PointProvider, const FFortAthenaLivingWorldPointProviderFilterRules& ProviderFilterRules, FVector& OutPosition, FRotator& OutRotation) const
{
    static UFunction* const Function = PointProviderInterfaceClass->FindFunctionByName(FName(L"GetValidLocation", FNAME_Find));
    // The build's own answers no to every place asked for with a density (its check is stripped), so it isn't told of it.
    if (ProviderFilterRules.bCheckForActorDensity && CastToPathProvider(PointProvider) && !HasRoomForActorDensity(PointProvider->GetTransform().GetLocation()))
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    const bool bCheckForActorDensity = ProviderFilterRules.bCheckForActorDensity && !CastToPathProvider(PointProvider) && AFortAthenaLivingWorldVolume::ChecksActorDensity();
    FFortAthenaLivingWorldPointProviderFilterRules::Set(Params, { ProviderFilterRules.bOnlyInSafeZone, bCheckForActorDensity });
    if (!Function || !Params.Call(reinterpret_cast<UObject*>(PointProvider)) || !Params.Take<bool>(L"ReturnValue"))
    {
        return false;
    }
    OutPosition = Params.Take<FVector>(L"OutPosition");
    // SpawnAI turns down the rotation its callers leave unset, and the volumes have none: any way round. A patrol path's is its
    // first point's.
    OutRotation = FRotator(0.0f, 1.0f + FMath::FRand() * 358.0f, 0.0f);
    if (CastToPathProvider(PointProvider))
    {
        const FRotator PointRotation = Params.Take<FRotator>(L"OutRotation");
        OutRotation = FMath::Abs(PointRotation.Yaw) > 0.01f ? FRotator(0.0f, PointRotation.Yaw, 0.0f) : FRotator(0.0f, 0.1f, 0.0f);
    }
    return true;
}

void UFortAthenaLivingWorldManager::OnActorSpawned(AActor* SpawnedActor, AActor* PointProvider, const FVector& PositionFromProvider)
{
#if WITH_SERVER_CODE
    AFortAthenaPatrolPathPointProvider* const PathProvider = PointProvider ? CastToPathProvider(PointProvider) : nullptr;
    if (!SpawnedActor)
    {
        if (PathProvider)
        {
            PathProvider->OnSpawnedActorFailed();
        }
        return;
    }
    APawn* const Pawn = Cast<APawn>(reinterpret_cast<UObject*>(SpawnedActor));
    if (PathProvider)
    {
        // Gives the pawn's controller the path to patrol, and the path back once the pawn is gone.
        PathProvider->OnSpawnedActor(SpawnedActor, PositionFromProvider);
        // CheckForBotBrainActivation does this for those there before the bus; a Quinjet's robots come after.
        AFortAthenaPatrolPath* const Path = Pawn ? PathProvider->GetPatrolPath() : nullptr;
        if (Path)
        {
            UAthenaNavSystem::RegisterPatrolPathNavigationInvokers(Path->PatrolPoints);
            // Theirs too, where the brain already runs: the first move can come before the tiles around the path.
            if (AFortAthenaAIBotController* const Controller = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))))
            {
                UFortServerBotManagerAthena::KeepNpcPatrolling(Controller);
            }
        }
    }
    // Nothing the build keeps binds it.
    SpawnedActor->OnDestroyed.AddUniqueDynamic(this, FindStaticFunction_OnSpawnedActorDestroy()->GetFName());
    if (Pawn && Member_SpawnedPawns.IsAvailable())
    {
        // QueryEventBudget's density counts these; the intact OnSpawnedActorDestroy takes them out.
        SpawnedPawns.Add(SpawnedActor);
    }
#endif
}

void UFortAthenaLivingWorldManager::RegisterSpawnedEvent(const FFortAthenaLivingWorldEventRequest& Request, const TArray<AActor*>& SpawnedActors)
{
#if WITH_SERVER_CODE
    FindOrCreateEventRuntimeData(Request.Event).SpawnedCount -= Request.ActorCountToSpawn - SpawnedActors.Num();
    if (SpawnedActors.Num() == 0)
    {
        return;
    }
    Generation().Spawned += SpawnedActors.Num();
    FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(EventInstancesOf(this).AddZeroed(1, FFortAthenaLivingWorldEventInstance::GetSize()));
    Instance.Category = Request.Category;
    Instance.Event = Request.Event;
    Instance.EventData = Member_CachedWorld.IsAvailable() ? Request.EventData : FWeakObjectPtr();
    if (FFortAthenaLivingWorldEventInstance::HasActorCount())
    {
        Instance.GetActorCount() = SpawnedActors.Num();
    }
    for (AActor* const SpawnedActor : SpawnedActors)
    {
        Instance.GetSpawnedActors().Add(FWeakObjectPtr(reinterpret_cast<UObject*>(SpawnedActor)));
    }
#endif
}

void UFortAthenaLivingWorldManager::ReleaseInstances()
{
#if WITH_SERVER_CODE
    // The intact OnSpawnedActorDestroy sets NextRespawnTime once the last of an instance's actors is gone. Until then, and up to
    // that time, the instance takes up its event's MaxCount.
    const float Now = GetOwner()->GetWorld()->GetTimeSeconds();
    for (int32_t Index = GetNumEventInstances() - 1; Index >= 0; --Index)
    {
        FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(Index);
        if (Instance.GetSpawnedActors().Num() == 0 && Now >= Instance.GetNextRespawnTime())
        {
            Instance.GetSpawnedActors().Empty();
            EventInstancesOf(this).Remove(Index, 1, FFortAthenaLivingWorldEventInstance::GetSize());
        }
    }
#endif
}

void UFortAthenaLivingWorldManager::HookVTables()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    bHooked = true;
    UFunction* const PlaylistLoaded = StaticClass() ? FindStaticFunction_OnCurrentPlaylistLoaded() : nullptr;
    if (!PlaylistLoaded)
    {
        return;
    }
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UFunction* const ActorDestroyed = FindStaticFunction_OnSpawnedActorDestroy();
    UFunction* const Register = FindStaticFunction_LivingWorldManagerRegisterPointProvider();
    UFunction* const Unregister = FindStaticFunction_LivingWorldManagerUnregisterPointProvider();
    PointProviderInterfaceClass = FindObject<UClass>(nullptr, L"/Script/LagerRuntime.FortAthenaLivingWorldPointProviderInterface");
    const int32_t BeginPlayIndex = Natives::UActorComponent_BeginPlayIndex;
    if (!Default || BeginPlayIndex < 0 || !ActorDestroyed || !Register || !Unregister || !PointProviderInterfaceClass || (!Member_LagerConfig.IsAvailable() && !Member_CachedConfig.IsAvailable()) || !Member_PointProviders.IsAvailable()
        || !Member_LoadedSpawnerDataClass.IsAvailable() || !Member_CachedGameState.IsAvailable() || !UFortAthenaAISpawnerData::HasDescriptorTag() || !AActor::HasOnDestroyed()
        || !UFortServerBotManagerAthena::HasSpawnAI())
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: UFortAthenaLivingWorldManager's members or natives aren't all in this build (component BeginPlay slot %d), so its creatures don't spawn"), BeginPlayIndex);
        return;
    }
    // EventInstances: OnSpawnedActorDestroy's body (13.00 0xFFFF8008C9385C60) reads its data and count.
    const int32_t Expected = Member_CachedGameState.GetOffsetChecked() + (Member_CachedConfig.IsAvailable() ? 6 : Member_CachedWorld.IsAvailable() ? 5 : 4) * static_cast<int32_t>(sizeof(void*));
    for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(ActorDestroyed->GetNativeFunc())))
    {
        const uintptr_t End = Finder::FunctionEnd(Body);
        bool bData = false;
        bool bNum = false;
        for (uintptr_t Code = Body; End > Body && Code + sizeof(int32_t) <= End; ++Code)
        {
            const int32_t Value = *reinterpret_cast<const int32_t*>(Code);
            bData |= Value == Expected;
            bNum |= Value == Expected + static_cast<int32_t>(sizeof(void*));
        }
        if (bData && bNum)
        {
            EventInstancesOffset = Expected;
        }
    }
    // An instance's NextRespawnTime: the only float that body stores indexed (movss [rdi+rsi+28h], xmm0; 14.00 +38h).
    // 13.x's are known (13.00): the members between them and CachedGameState, and the instance, grew in 14.00.
    const bool bGrown = Member_RuntimePointProviderList.IsAvailable();
    int32_t RespawnTimeStores = bGrown ? 0 : 1;
    // CachedPlaylistContextTags: the only member past EventInstances whose address OnCurrentPlaylistLoaded's body takes (13.20
    // 0xD55870: lea rcx, [rbx+2C0h]; 14.00 0x126A110: +308h), to copy the playlist's tags into it.
    const int32_t MembersEnd = StaticClass()->GetPropertiesSize() - static_cast<int32_t>(sizeof(FGameplayTagContainer));
    for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(ActorDestroyed->GetNativeFunc())))
    {
        const uintptr_t End = Finder::FunctionEnd(Body);
        for (uintptr_t Code = Body; bGrown && End > Body && Code + 6 <= End; ++Code)
        {
            const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Code);
            if (Bytes[0] == 0xF3 && Bytes[1] == 0x0F && Bytes[2] == 0x11 && Bytes[3] == 0x44 && Bytes[4] == 0x37 && (Bytes[5] == 0x28 || Bytes[5] == 0x38))
            {
                FFortAthenaLivingWorldEventInstance::NextRespawnTimeOffset = Bytes[5];
                ++RespawnTimeStores;
            }
        }
    }
    // 16.00 (0x397B960) has the instance's address in a register: movss [rsi+40h], xmm1.
    const bool bRespawnTimeIndexed = RespawnTimeStores > 0;
    for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(ActorDestroyed->GetNativeFunc())))
    {
        const uintptr_t End = Finder::FunctionEnd(Body);
        for (uintptr_t Code = Body; !bRespawnTimeIndexed && End > Body && Code + 5 <= End; ++Code)
        {
            const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Code);
            if (Bytes[0] == 0xF3 && Bytes[1] == 0x0F && Bytes[2] == 0x11 && (Bytes[3] & 0xC0) == 0x40 && (Bytes[3] & 7) != 4 && (Bytes[3] & 7) != 5 && Bytes[4] == 0x40)
            {
                FFortAthenaLivingWorldEventInstance::NextRespawnTimeOffset = Bytes[4];
                ++RespawnTimeStores;
            }
        }
    }
    CachedPlaylistContextTagsOffset = Expected + 0x58;
    int32_t TagsTaken = bGrown ? 0 : 1;
    const auto FindTagsTaken = [&TagsTaken, Expected, MembersEnd](uintptr_t Body)
    {
        const uintptr_t End = Finder::FunctionEnd(Body);
        for (uintptr_t Code = Body; End > Body && End - Body < 0x400 && Code + 7 <= End; ++Code)
        {
            const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Code);
            const int32_t Value = *reinterpret_cast<const int32_t*>(Bytes + 3);
            if (Bytes[0] == 0x48 && Bytes[1] == 0x8D && (Bytes[2] & 0xC0) == 0x80 && Value > Expected + static_cast<int32_t>(sizeof(FScriptArray)) && Value <= MembersEnd)
            {
                CachedPlaylistContextTagsOffset = Value;
                ++TagsTaken;
            }
        }
    };
    const bool bBodyInExec = FFortAthenaLivingWorldEventInstance::HasActorCount();
    if (bGrown && bBodyInExec)
    {
        // 16.00 has the body inlined in its exec (0x397ED68: lea rcx, [rdi+350h]).
        FindTagsTaken(reinterpret_cast<uintptr_t>(PlaylistLoaded->GetNativeFunc()));
    }
    for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(PlaylistLoaded->GetNativeFunc())))
    {
        // The parameter's clean-up functions are called as well; the body is the short one that asks for LagerEnabled.
        if (bGrown && !bBodyInExec)
        {
            FindTagsTaken(Body);
        }
    }
    if (EventInstancesOffset < 0 || RespawnTimeStores != 1 || TagsTaken != 1 || CachedPlaylistContextTagsOffset > MembersEnd)
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: UFortAthenaLivingWorldManager's EventInstances isn't at +0x%X, or its instances' NextRespawnTime (%d) or CachedPlaylistContextTags (%d) isn't found, so its creatures don't spawn"),
            Expected, RespawnTimeStores, TagsTaken);
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    if (!Natives::UObject_GetInterfaceAddress || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()) || !AFortAthenaLivingWorldVolume::HookNatives())
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: the living world's volumes or natives aren't found, so its creatures don't spawn"));
        return;
    }
    if (bGrown)
    {
        // Initialize (14.00 0x1269870), which OnCurrentPlaylistLoaded's body calls (13.x's has it inlined, without the paths).
        uint8_t* BotManagerCall = nullptr;
        for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(PlaylistLoaded->GetNativeFunc())))
        {
            for (const auto& [InnerSite, Initialize] : Finder::DecodedDirectCalls(Body))
            {
                BotManagerCall = BotManagerCall ? BotManagerCall : AFortAthenaPatrolPath::FindServerBotManagerCall(Initialize);
            }
        }
        if (BotManagerCall)
        {
            Hooks::RedirectCall(L"UFortAthenaLivingWorldManager::Initialize GetServerBotManager", BotManagerCall, reinterpret_cast<void*>(&GetServerBotManagerForInitialize));
        }
        AFortAthenaPatrolPath::HookVTables();
        AFortAthenaPatrolPathPointProvider::HookNatives();
    }
    if (UFortAthenaLivingWorldEventData::HasActorCountToSpawn() && Finder::ResolveClassFunctionMap() && UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent())
    {
        if (const UFunction* const Signature = UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature())
        {
            OnEQSRequestFinishedFunction = StaticClass()->AddNativeFunction(L"OnEQSRequestFinished", &execOnEQSRequestFinished, Signature);
        }
    }
    if (UFunction* const Request = FindStaticFunction_RequestEventGeneration())
    {
        Request->SetNativeFunc(&execRequestEventGeneration);
    }
    OnCurrentPlaylistLoadedOG = PlaylistLoaded->GetNativeFunc();
    PlaylistLoaded->SetNativeFunc(&execOnCurrentPlaylistLoaded);
    Register->SetNativeFunc(&execLivingWorldManagerRegisterPointProvider);
    Unregister->SetNativeFunc(&execLivingWorldManagerUnregisterPointProvider);
    Hooks::SwapVTable(L"UFortAthenaLivingWorldManager::BeginPlay", *reinterpret_cast<void***>(Default), BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
    UE_LOG(LogLivingWorld, Log, TEXT("Finder: UFortAthenaLivingWorldManager's server half is stripped, restored: BeginPlay (slot 0x%X) binds OnCurrentPlaylistLoaded, its volumes register, and events are generated (EventInstances +0x%X of 0x%X bytes each, playlist tags +0x%X)"),
        BeginPlayIndex, EventInstancesOffset, FFortAthenaLivingWorldEventInstance::GetSize(), CachedPlaylistContextTagsOffset);
#endif
}
