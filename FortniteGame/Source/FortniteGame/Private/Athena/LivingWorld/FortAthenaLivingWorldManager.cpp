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
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogLivingWorld, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogLivingWorld)

// UActorComponent::BeginPlay, or the build's override of it.
static void (*BeginPlayOG)(UFortAthenaLivingWorldManager* This) = nullptr;
static FNativeFuncPtr OnCurrentPlaylistLoadedOG = nullptr;
static FWeakObjectPtr CurrentManager;
static UClass* PointProviderInterfaceClass = nullptr;
// EventInstances (21.40's name), unreflected: 13.00 +0x268, four pointers past CachedGameState, five with 15.00's CachedWorld
// (+0x270). CachedPlaylistContextTags
// (13.00 +0x2C0, 14.00 +0x308) is where OnCurrentPlaylistLoaded keeps its tags, NextEventGenerationTime right before it
// (Initialize sets both).
static int32_t EventInstancesOffset = -1;
static int32_t CachedPlaylistContextTagsOffset = -1;
static bool bPatrolPathDelegateBound = false;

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
    // The next pass of an event generation that isn't through yet (15.00's RequestEventGeneration).
    FTimerHandle PassTimer;
    // 🟡 A best guess. How often each event has come, for its MaxSpawnedCount. No build keeps the code that reads that, so "in one match" is
    // read from 14.00's rows: Doctor Doom's has MaxCount 1 and MaxSpawnedCount 1 but a respawn time of 10 to 15 s, so a limit
    // on those alive would bring him back; the sharks', which do come back, have -1. A henchman row has 4 and 4 or 2 and 2,
    // a Quinjet site's 5 and 5.
    TMap<const FFortAthenaLivingWorldEvent*, int32_t> SpawnedCounts;
    // The volumes on the ground, and the storm circle they were last asked for their points in.
    TArray<FWeakObjectPtr> GroundVolumes;
    int32_t GroundVolumesPhase = 0;
    bool bNavigationGenerationFinished = false;
    // When each event with an activation may come, once its step and storm circle are there.
    TMap<const FFortAthenaLivingWorldEvent*, float> ActivationTimes;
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

FFortAthenaLivingWorldEventRuntimeData* UFortAthenaLivingWorldManager::GetEventRuntimeData(const FFortAthenaLivingWorldEvent* Event) const
{
    if (!Member_CachedWorld.IsAvailable())
    {
        return nullptr;
    }
    using FEventMap = TMap<const FFortAthenaLivingWorldEvent*, FFortAthenaLivingWorldEventRuntimeData>;
    FEventMap& Events = *reinterpret_cast<FEventMap*>(reinterpret_cast<uint8_t*>(const_cast<UFortAthenaLivingWorldManager*>(this)) + EventInstancesOffset + sizeof(FScriptArray));
    for (auto& Pair : Events)
    {
        if (Pair.Key == Event)
        {
            return &Pair.Value;
        }
    }
    return nullptr;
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
    }
    Match = FLivingWorldGeneration();
    // Initialize sets the time of the first generation once it is enabled and has its config.
    if (!Config || GetNextEventGenerationTime() <= 0.0f)
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: off (LagerEnabled is 0 without the hotfix of Default.Lager.Enable), so none of its creatures"));
        return;
    }
    Match.Manager = FWeakObjectPtr(this);
    PlaceVolumes(false);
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

// MinimumEventGenerationInterval is between two generations and MaxEventSpawnPerTick (1) for each tick of one: Epic's kept
// what was still to come in a queue (15.00 +0x260, which its counts read as well). Here each tick is a pass of its own, until
// one adds nothing.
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
        TArray<AActor*>& Providers = PointProviders;
        AActor* const Added = reinterpret_cast<AActor*>(PointProvider);
        if (Providers.Contains(Added))
        {
            return;
        }
        Providers.Add(Added);
        if (!AFortAthenaLivingWorldVolume::FindStaticFunction_OnPointProviderRegistered())
        {
            return;
        }
        // From 14.10 every provider hears of a new one (the interface's OnPointProviderRegistered, which only the volumes
        // answer). Epic's order is unknown: a new volume hears of those before it as well.
        const TArray<AActor*> Registered = Providers;
        AFortAthenaLivingWorldVolume* const AddedVolume = Cast<AFortAthenaLivingWorldVolume>(PointProvider);
        for (AActor* const Provider : Registered)
        {
            AFortAthenaLivingWorldVolume* const Volume = Provider != Added ? Cast<AFortAthenaLivingWorldVolume>(reinterpret_cast<UObject*>(Provider)) : nullptr;
            if (Volume)
            {
                Volume->OnPointProviderRegistered(Added);
            }
            if (AddedVolume && Provider != Added && Providers.Contains(Added))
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
#if WITH_SERVER_CODE
    const float MaxDelay = Event->ActivationMaxDelay;
    FFortAthenaLivingWorldEventRuntimeData* const RuntimeData = GetEventRuntimeData(Event);
    if (Event->ActivationGamePhaseStep == 0 && Event->ActivationSafeZoneIndex <= 0 && MaxDelay <= 0.0f)
    {
        if (RuntimeData && RuntimeData->ActivationTime < 0.0f)
        {
            RuntimeData->ActivationTime = GetOwner()->GetWorld()->GetTimeSeconds();
        }
        return true;
    }
    // 🟡 A best guess: no build keeps what reads the activation. The step and the circle are taken as "from then on", the
    // delay as counted from the moment both are there.
    const float Now = GetOwner()->GetWorld()->GetTimeSeconds();
    TMap<const FFortAthenaLivingWorldEvent*, float>& Times = Generation().ActivationTimes;
    if (const float* const Time = Times.Find(Event))
    {
        return Now >= *Time;
    }
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GetOwner()));
    const uint8_t Step = GameState && AFortGameStateAthena::HasGamePhaseStep() ? static_cast<uint8_t>(GameState->GamePhaseStep) : 0;
    if (Step < Event->ActivationGamePhaseStep || GetSafeZonePhase() < Event->ActivationSafeZoneIndex)
    {
        return false;
    }
    const float MinDelay = Event->ActivationMinDelay;
    const float ActivationTime = Now + MinDelay + FMath::FRand() * FMath::Max(0.0f, MaxDelay - MinDelay);
    Times.Add(Event, ActivationTime);
    if (RuntimeData)
    {
        RuntimeData->ActivationTime = ActivationTime;
    }
    return false;
#else
    return false;
#endif
}

void UFortAthenaLivingWorldManager::LivingWorldManagerUnregisterPointProvider(UObject* PointProvider)
{
#if WITH_SERVER_CODE
    TArray<AActor*>& Providers = PointProviders;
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
        Count += Instance.Category && Instance.Category->IsExcludedFromGlobalAIBudget() ? 0 : const_cast<FFortAthenaLivingWorldEventInstance&>(Instance).GetSpawnedActors().Num();
    }
    return Count;
}

int32_t UFortAthenaLivingWorldManager::NumCreaturesIn(const AFortAthenaLivingWorldVolume* Volume) const
{
    UPrimitiveComponent* const Component = Volume->GetBrushComponent();
    if (!Component)
    {
        return 0;
    }
    const FBoxSphereBounds& Bounds = Component->GetBounds();
    int32_t Count = 0;
    for (int32_t Index = 0; Index < GetNumEventInstances(); ++Index)
    {
        for (const FWeakObjectPtr& Spawned : GetEventInstance(Index).GetSpawnedActors())
        {
            if (AActor* const Creature = reinterpret_cast<AActor*>(Spawned.Get()))
            {
                const FVector Offset = Creature->GetTransform().GetLocation() - Bounds.Origin;
                Count += FMath::Abs(Offset.X) <= Bounds.BoxExtent.X && FMath::Abs(Offset.Y) <= Bounds.BoxExtent.Y ? 1 : 0;
            }
        }
    }
    return Count;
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
    if (!Generation().bNavigationGenerationFinished && GetSafeZonePhase() > Generation().GroundVolumesPhase)
    {
        Generation().GroundVolumesPhase = GetSafeZonePhase();
        SearchGroundVolumes(true);
    }
    RegisterPatrolPathProviders();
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
    const int32_t MaxActors = static_cast<int32_t>(Config->MaxActorCount.GetValueAtLevel(0.0f));
    int32_t Budget = FMath::Max(1, static_cast<int32_t>(Config->MaxEventSpawnPerTick.GetValueAtLevel(0.0f)));
    const int32_t Wanted = Budget;
    TArray<const FFortAthenaLivingWorldCategory*> Categories;
    for (auto& Pair : CategoryTable->GetRowMap())
    {
        Categories.Add(reinterpret_cast<const FFortAthenaLivingWorldCategory*>(Pair.Value));
    }
    GenerateEventsFromCategories(Categories, Budget, MaxActors - GetTotalActorCount());
    Match.Spawned += Wanted - Budget;
    if (Budget < Wanted && FindStaticFunction_RequestEventGeneration())
    {
        RequestEventGeneration();
    }
    // The first pass with no room or nothing left to add; the queries behind the points take a few frames each.
    if (!Match.bReported && Match.Passes > 2 && Budget == Wanted)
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
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %d areas placed (%d with water to spawn in), %d patrol paths, %d creatures spawned, %d of those there with navmesh by them"), Match.Places, PointProviders.Num(),
            Member_RuntimePointProviderList.IsAvailable() ? RuntimePointProviderList.Num() : 0, Match.Spawned, OnNavMesh);
    }
#endif
}

void UFortAthenaLivingWorldManager::GenerateEventsFromCategories(const TArray<const FFortAthenaLivingWorldCategory*>& Categories, int32_t& InOutBudget, int32_t GlobalAIBudget)
{
#if WITH_SERVER_CODE
    // 21.40's: the enabled categories whose playlist tags match, the heaviest first (0x1448386E0), each given to
    // ProcessCategory, whose choice of event is stripped: by weight here.
    TArray<const FFortAthenaLivingWorldCategory*> ActiveCategories;
    for (const FFortAthenaLivingWorldCategory* const Category : Categories)
    {
        if (Category && MatchesPlaylist(Category->RequirePlaylistTags, GetCachedPlaylistContextTags()))
        {
            int32_t Index = 0;
            while (Index < ActiveCategories.Num() && ActiveCategories[Index]->GetPriority() >= Category->GetPriority())
            {
                ++Index;
            }
            ActiveCategories.Insert(Category, Index);
        }
    }
    AActor* const Owner = GetOwner();
    const float Now = Owner->GetWorld()->GetTimeSeconds();
    const int32_t SafeZonePhase = GetSafeZonePhase();
    for (const FFortAthenaLivingWorldCategory* const Category : ActiveCategories)
    {
        UDataTable* const EventTable = LoadAndKeep(Category->EventTable);
        if (!EventTable)
        {
            continue;
        }
        TArray<const FFortAthenaLivingWorldEvent*> Candidates;
        for (auto& Pair : EventTable->GetRowMap())
        {
            const FFortAthenaLivingWorldEvent* const Event = reinterpret_cast<const FFortAthenaLivingWorldEvent*>(Pair.Value);
            if (Event->Weight > 0.0f && IsEventEnabled(Event) && MatchesPlaylist(Event->RequirePlaylistTags, GetCachedPlaylistContextTags()) && IsEventActive(Event))
            {
                Candidates.Add(Event);
            }
        }
        const bool bGlobalBudget = !Category->IsExcludedFromGlobalAIBudget();
        while (InOutBudget > 0 && (!bGlobalBudget || GlobalAIBudget > 0) && Candidates.Num() > 0)
        {
            float Total = 0.0f;
            for (const FFortAthenaLivingWorldEvent* const Event : Candidates)
            {
                Total += Event->Weight;
            }
            float Roll = FMath::FRand() * Total;
            int32_t Picked = 0;
            while (Picked < Candidates.Num() - 1 && (Roll -= Candidates[Picked]->Weight) > 0.0f)
            {
                ++Picked;
            }
            const FFortAthenaLivingWorldEvent* const Event = Candidates[Picked];
            Candidates.RemoveAt(Picked);

            int32_t InCategory = 0;
            int32_t OfEvent = 0;
            FFortAthenaLivingWorldEventInstance* Respawn = nullptr;
            for (int32_t Index = 0; Index < GetNumEventInstances(); ++Index)
            {
                FFortAthenaLivingWorldEventInstance& Instance = GetEventInstance(Index);
                InCategory += Instance.Category == Category ? Instance.GetSpawnedActors().Num() : 0;
                if (Instance.Event == Event)
                {
                    ++OfEvent;
                    Respawn = Instance.GetSpawnedActors().Num() == 0 && Instance.GetNextRespawnTime() <= Now ? &Instance : Respawn;
                }
            }
            if (InCategory >= Category->MaxCount)
            {
                break;
            }
            const int32_t MaxSpawnedCount = Event->GetMaxSpawnedCount(SafeZonePhase);
            int32_t& SpawnedCount = Generation().SpawnedCounts.FindOrAdd(Event);
            if ((MaxSpawnedCount < 0 || SpawnedCount < MaxSpawnedCount) && (Respawn || OfEvent < Event->GetMaxCount(SafeZonePhase)) && TrySpawnEvent(Category, Event, Respawn))
            {
                ++SpawnedCount;
                --InOutBudget;
                GlobalAIBudget -= bGlobalBudget ? 1 : 0;
                if (FFortAthenaLivingWorldEventRuntimeData* const RuntimeData = GetEventRuntimeData(Event))
                {
                    RuntimeData->SpawnedCount = SpawnedCount;
                }
                if (SpawnedCount == MaxSpawnedCount)
                {
                    UE_LOG(LogLivingWorld, Log, TEXT("Living world: all %d of %s have come, %.0f s into the world"), SpawnedCount, *Event->EventData.ToStringReference().ToString(), Now);
                }
            }
        }
    }
#endif
}

bool UFortAthenaLivingWorldManager::TrySpawnEvent(const FFortAthenaLivingWorldCategory* Category, const FFortAthenaLivingWorldEvent* Event, FFortAthenaLivingWorldEventInstance* Respawn)
{
#if WITH_SERVER_CODE
    // 🟡 A best guess: no build keeps the body (21.40's is an empty stub). It follows the event's data (what to spawn, and
    // the tags of the places it may be at) and the intact neighbours: the providers' GetValidLocation,
    // CreateComponentListFromClass, SpawnAI, and OnSpawnedActorDestroy, which expects the actors in the event's instance
    // and is bound by nothing the build keeps.
    AActor* const Owner = GetOwner();
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(Owner);
    UFortAthenaLivingWorldEventData* const EventData = static_cast<UFortAthenaLivingWorldEventData*>(LoadAndKeep(Event->EventData));
    UFunction* const GetValidLocation = PointProviderInterfaceClass->FindFunctionByName(FName(L"GetValidLocation", FNAME_Find));
    if (!BotManager || !EventData || !EventData->IsA(UFortAthenaLivingWorldEventData::StaticClass()) || !GetValidLocation)
    {
        return false;
    }
    const bool bOnlyInSafeZone = Event->bOnlyInSafeZone;
    TArray<FWeakObjectPtr> Actors;
    int32_t Refusal = 0;
    TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
    for (int32_t Index = 0; Index < Descriptions.Num(); ++Index)
    {
        const FFortAthenaLivingWorldEventDataActorSpawnDescription& Description = Descriptions[Index];
        const FGameplayTagQuery& PlaceQuery = Description.bUseProviderTagOverrides ? Description.ProviderFiltersTagQueryOverride : EventData->ProviderFiltersTagQuery;
        // The rows name their spawner data by tag only (13.00 to 15.00: SpawnerData is empty).
        UClass* const ActorClass = Description.HasActorClass() ? static_cast<const TAssetSubclassOf<AActor>&>(Description.ActorClass).LoadSynchronous() : nullptr;
        TArray<UClass*> SpawnerClasses;
        for (UClass* const SpawnerClass : LoadedSpawnerDataClass)
        {
            const UFortAthenaAISpawnerData* const Default = SpawnerClass ? static_cast<const UFortAthenaAISpawnerData*>(SpawnerClass->GetDefaultObject()) : nullptr;
            if (Default && !ActorClass && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Default->DescriptorTag, Description.SpawnerDataTagQuery))
            {
                SpawnerClasses.Add(SpawnerClass);
            }
        }
        // Which of the matching places is a guess as well: one with the fewest creatures in it, so that the three events
        // Rickety Rig's garbage islands share don't meet at one island.
        TArray<UObject*> Places;
        int32_t Matching = 0;
        int32_t Fewest = INT_MAX;
        if (Member_RuntimePointProviderList.IsAvailable() && AFortAthenaPatrolPathPointProvider::IsAvailable())
        {
            // The manager's own, and from 15.00 the levels' that are enabled.
            TArray<AActor*> PathProviders = RuntimePointProviderList;
            for (AActor* const Provider : static_cast<const TArray<AActor*>&>(PointProviders))
            {
                PathProviders.AddUnique(Provider);
            }
            for (AActor* const Provider : PathProviders)
            {
                AFortAthenaPatrolPathPointProvider* const Place = Cast<AFortAthenaPatrolPathPointProvider>(reinterpret_cast<UObject*>(Provider));
                if (Place && !reinterpret_cast<UObject*>(Place)->IsPendingKill() && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Place->FiltersTags, PlaceQuery))
                {
                    ++Matching;
                    if (Place->IsEnabled(bOnlyInSafeZone))
                    {
                        Places.Add(reinterpret_cast<UObject*>(Place));
                    }
                }
            }
        }
        for (AActor* const Provider : static_cast<const TArray<AActor*>&>(PointProviders))
        {
            UObject* const Place = reinterpret_cast<UObject*>(Provider);
            if (Place && !Place->IsPendingKill() && Place->IsA(AFortAthenaLivingWorldVolume::StaticClass())
                && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(reinterpret_cast<AFortAthenaLivingWorldVolume*>(Place)->FiltersTags, PlaceQuery))
            {
                ++Matching;
                if (!reinterpret_cast<AFortAthenaLivingWorldVolume*>(Place)->IsEnabled(bOnlyInSafeZone))
                {
                    continue;
                }
                const int32_t Creatures = NumCreaturesIn(reinterpret_cast<AFortAthenaLivingWorldVolume*>(Place));
                if (Creatures < Fewest)
                {
                    Places.Empty();
                    Fewest = Creatures;
                }
                if (Creatures == Fewest)
                {
                    Places.Add(Place);
                }
            }
        }
        const bool bNothingToSpawn = !ActorClass && SpawnerClasses.Num() == 0;
        if (bNothingToSpawn || Places.Num() == 0)
        {
            Refusal |= bNothingToSpawn ? NoSpawnerData : Matching == 0 ? NoPlace : PlacesDisabled;
            continue;
        }
        UObject* const Place = Places[FMath::RandRange(0, Places.Num() - 1)];
        Reflection::FParams Location(GetValidLocation, true);
        FFortAthenaLivingWorldPointProviderFilterRules::Set(Location, bOnlyInSafeZone);
        if (!Location.Call(Place) || !Location.Take<bool>(L"ReturnValue"))
        {
            Refusal |= NoLocation;
            continue;
        }
        // SpawnAI turns down the rotation its callers leave unset, and the volumes have none: any way round.
        const FVector SpawnLocation = Location.Take<FVector>(L"OutPosition");
        FRotator SpawnRotation(0.0f, 1.0f + FMath::FRand() * 358.0f, 0.0f);
        // A patrol path's is its first point's. The path counts its creatures from the request on (MaxConcurrentUsage).
        AFortAthenaPatrolPathPointProvider* const PathProvider = AFortAthenaPatrolPathPointProvider::StaticClass() ? Cast<AFortAthenaPatrolPathPointProvider>(Place) : nullptr;
        if (PathProvider)
        {
            const FRotator PointRotation = Location.Take<FRotator>(L"OutRotation");
            SpawnRotation = FMath::Abs(PointRotation.Yaw) > 0.01f ? FRotator(0.0f, PointRotation.Yaw, 0.0f) : FRotator(0.0f, 0.1f, 0.0f);
            PathProvider->OnEventRequested();
        }
        if (ActorClass)
        {
            FTransform SpawnTransform = PathProvider ? PathProvider->GetTransform() : FTransform();
            SpawnTransform.Translation = SpawnLocation;
            AActor* const Spawned = Owner->GetWorld()->SpawnActor(ActorClass, &SpawnTransform);
            if (PathProvider)
            {
                Spawned ? PathProvider->OnSpawnedActor(Spawned) : PathProvider->OnSpawnedActorFailed();
            }
            if (Spawned)
            {
                Spawned->OnDestroyed.AddUniqueDynamic(this, FindStaticFunction_OnSpawnedActorDestroy()->GetFName());
                Actors.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Spawned)));
                UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s at %s (%.0f, %.0f, %.0f)"), *Spawned->GetName(), *Place->GetName(), SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z);
            }
            continue;
        }
        UObject* const ComponentList = UFortAthenaAISpawnerData::CreateComponentListFromClass(SpawnerClasses[FMath::RandRange(0, SpawnerClasses.Num() - 1)], reinterpret_cast<UObject*>(BotManager));
        FVector Bed;
        const bool bBed = UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(Owner), SpawnLocation + FVector(0.0f, 0.0f, 50000.0f), SpawnLocation - FVector(0.0f, 0.0f, 50000.0f), 0, false, false, Bed);
        APawn* const Pawn = ComponentList ? BotManager->SpawnAI(SpawnLocation, SpawnRotation, ComponentList) : nullptr;
        if (!Pawn)
        {
            if (PathProvider)
            {
                PathProvider->OnSpawnedActorFailed();
            }
            UE_LOG(LogLivingWorld, Warning, TEXT("Living world: %s didn't spawn at %s (%.0f, %.0f, %.0f)"), *EventData->GetName(), *Place->GetName(), SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z);
            continue;
        }
        UAthenaNavSystem::RegisterCreatureNavigationInvoker(reinterpret_cast<AActor*>(Pawn));
        if (PathProvider)
        {
            // Gives the pawn's controller the path to patrol, and the path back once the pawn is gone.
            PathProvider->OnSpawnedActor(reinterpret_cast<AActor*>(Pawn));
            // CheckForBotBrainActivation does this for those there before the bus; a Quinjet's robots come after.
            if (AFortAthenaPatrolPath* const Path = PathProvider->GetPatrolPath())
            {
                UAthenaNavSystem::RegisterPatrolPathNavigationInvokers(Path->PatrolPoints);
                // Theirs too, where the brain already runs: the first move can come before the tiles around the path.
                if (AFortAthenaAIBotController* const Controller = Cast<AFortAthenaAIBotController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))))
                {
                    UFortServerBotManagerAthena::KeepNpcPatrolling(Controller);
                }
            }
        }
        Pawn->OnDestroyed.AddUniqueDynamic(this, FindStaticFunction_OnSpawnedActorDestroy()->GetFName());
        Actors.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Pawn)));
        if (Member_SpawnedPawns.IsAvailable())
        {
            // QueryEventBudget's density counts these; the intact OnSpawnedActorDestroy takes them out.
            SpawnedPawns.Add(reinterpret_cast<AActor*>(Pawn));
        }
        const FVector At = Pawn->GetTransform().GetLocation();
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s %s at %s (%.0f, %.0f, %.0f), asked for at (%.0f, %.0f, %.0f), the bed at %s"), *Pawn->GetName(), Respawn ? L"is back" : L"spawned", *Place->GetName(),
            At.X, At.Y, At.Z, SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z, bBed ? *FString::Printf(L"%.0f", Bed.Z) : L"no depth found");
    }
    if (Actors.Num() == 0)
    {
        int32_t& Reported = Generation().Refusals.FindOrAdd(Event);
        if ((Refusal & ~Reported) != 0)
        {
            Reported |= Refusal;
            UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s has to wait in storm circle %d:%s%s%s%s"), *EventData->GetName(), GetSafeZonePhase(),
                (Refusal & NoSpawnerData) != 0 ? L" its spawner data isn't loaded" : L"", (Refusal & NoPlace) != 0 ? L" none of its places is registered" : L"",
                (Refusal & PlacesDisabled) != 0 ? L" its places are full, without points or outside the storm circle" : L"", (Refusal & NoLocation) != 0 ? L" its place has no point in the storm circle" : L"");
        }
        return false;
    }
    FFortAthenaLivingWorldEventInstance& Instance = Respawn ? *Respawn : GetEventInstance(EventInstancesOf(this).AddZeroed(1, FFortAthenaLivingWorldEventInstance::GetSize()));
    Instance.Category = Category;
    Instance.Event = Event;
    if (Member_CachedWorld.IsAvailable())
    {
        Instance.EventData = FWeakObjectPtr(reinterpret_cast<UObject*>(EventData));
    }
    Instance.GetSpawnedActors() = Actors;
    Instance.GetNextRespawnTime() = 0.0f;
    return true;
#else
    return false;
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
    CachedPlaylistContextTagsOffset = Expected + 0x58;
    int32_t TagsTaken = bGrown ? 0 : 1;
    for (const auto& [Site, Body] : Finder::DecodedDirectCalls(reinterpret_cast<uintptr_t>(PlaylistLoaded->GetNativeFunc())))
    {
        const uintptr_t End = Finder::FunctionEnd(Body);
        // The parameter's clean-up functions are called as well; the body is the short one that asks for LagerEnabled.
        for (uintptr_t Code = Body; bGrown && End > Body && End - Body < 0x400 && Code + 7 <= End; ++Code)
        {
            const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Code);
            const int32_t Value = *reinterpret_cast<const int32_t*>(Bytes + 3);
            if (Bytes[0] == 0x48 && Bytes[1] == 0x8D && (Bytes[2] & 0xC0) == 0x80 && Value > Expected + static_cast<int32_t>(sizeof(FScriptArray)) && Value <= MembersEnd)
            {
                CachedPlaylistContextTagsOffset = Value;
                ++TagsTaken;
            }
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
