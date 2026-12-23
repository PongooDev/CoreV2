#include "pch.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoiVolume.h"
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
// EventInstances (21.40's name), unreflected: 13.00 +0x268, four pointers past CachedGameState. NextEventGenerationTime
// is 0x50 past it and CachedPlaylistContextTags 0x58 (Initialize sets both).
static int32_t EventInstancesOffset = -1;
static constexpr int32_t NextEventGenerationTimeFromInstances = 0x50;
static constexpr int32_t CachedPlaylistContextTagsFromInstances = 0x58;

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

TArray<FFortAthenaLivingWorldEventInstance>& UFortAthenaLivingWorldManager::GetEventInstances() const
{
    return *reinterpret_cast<TArray<FFortAthenaLivingWorldEventInstance>*>(reinterpret_cast<uint8_t*>(const_cast<UFortAthenaLivingWorldManager*>(this)) + EventInstancesOffset);
}

float& UFortAthenaLivingWorldManager::GetNextEventGenerationTime() const
{
    return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(&GetEventInstances()) + NextEventGenerationTimeFromInstances);
}

const FGameplayTagContainer& UFortAthenaLivingWorldManager::GetCachedPlaylistContextTags() const
{
    return *reinterpret_cast<const FGameplayTagContainer*>(reinterpret_cast<uint8_t*>(&GetEventInstances()) + CachedPlaylistContextTagsFromInstances);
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
    UFortAthenaLivingWorldConfigData* const Config = World ? LoadAndKeep(LagerConfig) : nullptr;
    FLivingWorldGeneration& Match = Generation();
    if (World)
    {
        World->GetTimerManager().ClearTimer(Match.Timer);
    }
    Match = FLivingWorldGeneration();
    // Initialize sets the time of the first generation once it is enabled and has its config.
    if (!Config || GetNextEventGenerationTime() <= 0.0f)
    {
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: off (LagerEnabled is 0 without the hotfix of Default.Lager.Enable), so no sharks"));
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
    UE_LOG(LogLivingWorld, Log, TEXT("Living world: on, an event at most every %.0f s"), Interval);
#endif
}

void UFortAthenaLivingWorldManager::HandleVolumeBeganPlay()
{
    FLivingWorldGeneration& Match = Generation();
    Match.bNewVolumes = Match.bNewVolumes || Match.Manager.Get() == this;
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
    void* const Interface = PointProvider ? Natives::UObject_GetInterfaceAddress(PointProvider, PointProviderInterfaceClass) : nullptr;
    TArray<FScriptInterface>& Providers = PointProviders;
    if (Interface && !Providers.ContainsByPredicate([PointProvider](const FScriptInterface& Provider) { return Provider.GetObject() == PointProvider; }))
    {
        Providers.Add(FScriptInterface(PointProvider, Interface));
    }
#endif
}

void UFortAthenaLivingWorldManager::LivingWorldManagerUnregisterPointProvider(UObject* PointProvider)
{
#if WITH_SERVER_CODE
    TArray<FScriptInterface>& Providers = PointProviders;
    for (int32_t Index = Providers.Num() - 1; Index >= 0; --Index)
    {
        if (Providers[Index].GetObject() == PointProvider)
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

int32_t UFortAthenaLivingWorldManager::GetTotalActorCount() const
{
    int32_t Count = 0;
    for (const FFortAthenaLivingWorldEventInstance& Instance : GetEventInstances())
    {
        Count += Instance.SpawnedActors.Num();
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
    for (const FFortAthenaLivingWorldEventInstance& Instance : GetEventInstances())
    {
        for (const FWeakObjectPtr& Spawned : Instance.SpawnedActors)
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

void UFortAthenaLivingWorldManager::GenerateEvents()
{
#if WITH_SERVER_CODE
    if (Generation().bNewVolumes)
    {
        Generation().bNewVolumes = false;
        PlaceVolumes(true);
    }
    UFortAthenaLivingWorldConfigData* const Config = LoadAndKeep(LagerConfig);
    UDataTable* const CategoryTable = Config ? LoadAndKeep(Config->CategoryTable) : nullptr;
    // The spawner data's preload (Initialize) is asynchronous.
    if (!CategoryTable || LoadedSpawnerDataClass.Num() == 0 || !UFortServerBotManagerAthena::GetServerBotManager(GetOwner()))
    {
        return;
    }
    FLivingWorldGeneration& Match = Generation();
    ++Match.Passes;
    const int32_t MaxActors = static_cast<int32_t>(Config->MaxActorCount.GetValueAtLevel(0.0f));
    int32_t Budget = FMath::Min(MaxActors - GetTotalActorCount(), FMath::Max(1, static_cast<int32_t>(Config->MaxEventSpawnPerTick.GetValueAtLevel(0.0f))));
    const int32_t Wanted = Budget;
    if (Budget > 0)
    {
        TArray<const FFortAthenaLivingWorldCategory*> Categories;
        for (auto& Pair : CategoryTable->GetRowMap())
        {
            Categories.Add(reinterpret_cast<const FFortAthenaLivingWorldCategory*>(Pair.Value));
        }
        GenerateEventsFromCategories(Categories, Budget);
    }
    Match.Spawned += Wanted > 0 ? Wanted - Budget : 0;
    // The first pass with no room or nothing left to add; the queries behind the points take a few frames each.
    if (!Match.bReported && Match.Passes > 2 && (Wanted <= 0 || Budget == Wanted))
    {
        Match.bReported = true;
        // Their behaviour tree swims along a navmesh: without one they stay where they spawned.
        int32_t OnNavMesh = 0;
        for (const FFortAthenaLivingWorldEventInstance& Instance : GetEventInstances())
        {
            for (const FWeakObjectPtr& Spawned : Instance.SpawnedActors)
            {
                FVector Projected;
                AActor* const Creature = reinterpret_cast<AActor*>(Spawned.Get());
                OnNavMesh += Creature && UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(Creature), Creature->GetTransform().GetLocation(), Projected, nullptr, FVector(500.0f, 500.0f, 500.0f)) ? 1 : 0;
            }
        }
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %d shark areas placed (%d with water to spawn in), %d sharks spawned, %d of those there with navmesh by them"), Match.Places, PointProviders.Num(), Match.Spawned, OnNavMesh);
    }
#endif
}

void UFortAthenaLivingWorldManager::GenerateEventsFromCategories(const TArray<const FFortAthenaLivingWorldCategory*>& Categories, int32_t& InOutBudget)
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
            while (Index < ActiveCategories.Num() && ActiveCategories[Index]->Weight >= Category->Weight)
            {
                ++Index;
            }
            ActiveCategories.Insert(Category, Index);
        }
    }
    AActor* const Owner = GetOwner();
    const float Now = Owner->GetWorld()->GetTimeSeconds();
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
            if (Event->Weight > 0.0f && MatchesPlaylist(Event->RequirePlaylistTags, GetCachedPlaylistContextTags()))
            {
                Candidates.Add(Event);
            }
        }
        while (InOutBudget > 0 && Candidates.Num() > 0)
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
            for (FFortAthenaLivingWorldEventInstance& Instance : GetEventInstances())
            {
                InCategory += Instance.Category == Category ? Instance.SpawnedActors.Num() : 0;
                if (Instance.Event == Event)
                {
                    ++OfEvent;
                    Respawn = Instance.SpawnedActors.Num() == 0 && Instance.NextRespawnTime <= Now ? &Instance : Respawn;
                }
            }
            if (InCategory >= Category->MaxCount)
            {
                break;
            }
            if ((Respawn || OfEvent < Event->MaxCount) && TrySpawnEvent(Category, Event, Respawn))
            {
                --InOutBudget;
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
    TArray<FWeakObjectPtr> Actors;
    TStructArray<FFortAthenaLivingWorldEventDataActorSpawnDescription>& Descriptions = EventData->ActorDescriptions;
    for (int32_t Index = 0; Index < Descriptions.Num(); ++Index)
    {
        const FFortAthenaLivingWorldEventDataActorSpawnDescription& Description = Descriptions[Index];
        const FGameplayTagQuery& PlaceQuery = Description.bUseProviderTagOverrides ? Description.ProviderFiltersTagQueryOverride : EventData->ProviderFiltersTagQuery;
        // 13.00's and 13.20's rows name their spawner data by tag only (ActorClass and SpawnerData are empty).
        TArray<UClass*> SpawnerClasses;
        for (UClass* const SpawnerClass : LoadedSpawnerDataClass)
        {
            const UFortAthenaAISpawnerData* const Default = SpawnerClass ? static_cast<const UFortAthenaAISpawnerData*>(SpawnerClass->GetDefaultObject()) : nullptr;
            if (Default && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(Default->DescriptorTag, Description.SpawnerDataTagQuery))
            {
                SpawnerClasses.Add(SpawnerClass);
            }
        }
        // Which of the matching places is a guess as well: one with the fewest creatures in it, so that the three events
        // Rickety Rig's garbage islands share don't meet at one island.
        TArray<UObject*> Places;
        int32_t Fewest = INT_MAX;
        for (const FScriptInterface& Provider : PointProviders)
        {
            UObject* const Place = Provider.GetObject();
            if (Place && !Place->IsPendingKill() && Place->IsA(AFortAthenaLivingWorldVolume::StaticClass())
                && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(reinterpret_cast<AFortAthenaLivingWorldVolume*>(Place)->FiltersTags, PlaceQuery))
            {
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
        if (SpawnerClasses.Num() == 0 || Places.Num() == 0)
        {
            continue;
        }
        UObject* const Place = Places[FMath::RandRange(0, Places.Num() - 1)];
        Reflection::FParams Location(GetValidLocation, true);
        if (!Location.Call(Place) || !Location.Take<bool>(L"ReturnValue"))
        {
            continue;
        }
        // SpawnAI turns down the rotation its callers leave unset, and the volumes have none: any way round.
        const FVector SpawnLocation = Location.Take<FVector>(L"OutPosition");
        const FRotator SpawnRotation(0.0f, 1.0f + FMath::FRand() * 358.0f, 0.0f);
        UObject* const ComponentList = UFortAthenaAISpawnerData::CreateComponentListFromClass(SpawnerClasses[FMath::RandRange(0, SpawnerClasses.Num() - 1)], reinterpret_cast<UObject*>(BotManager));
        FVector Bed;
        const bool bBed = UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(Owner), SpawnLocation + FVector(0.0f, 0.0f, 50000.0f), SpawnLocation - FVector(0.0f, 0.0f, 50000.0f), 0, false, false, Bed);
        APawn* const Pawn = ComponentList ? BotManager->SpawnAI(SpawnLocation, SpawnRotation, ComponentList) : nullptr;
        if (!Pawn)
        {
            UE_LOG(LogLivingWorld, Warning, TEXT("Living world: %s didn't spawn at %s (%.0f, %.0f, %.0f)"), *EventData->GetName(), *Place->GetName(), SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z);
            continue;
        }
        UAthenaNavSystem::RegisterCreatureNavigationInvoker(reinterpret_cast<AActor*>(Pawn));
        Pawn->OnDestroyed.AddUniqueDynamic(this, FindStaticFunction_OnSpawnedActorDestroy()->GetFName());
        Actors.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(Pawn)));
        const FVector At = Pawn->GetTransform().GetLocation();
        UE_LOG(LogLivingWorld, Log, TEXT("Living world: %s %s at %s (%.0f, %.0f, %.0f), asked for at (%.0f, %.0f, %.0f), the bed at %s"), *Pawn->GetName(), Respawn ? L"is back" : L"spawned", *Place->GetName(),
            At.X, At.Y, At.Z, SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z, bBed ? *FString::Printf(L"%.0f", Bed.Z) : L"no depth found");
    }
    if (Actors.Num() == 0)
    {
        return false;
    }
    TArray<FFortAthenaLivingWorldEventInstance>& Instances = GetEventInstances();
    FFortAthenaLivingWorldEventInstance& Instance = Respawn ? *Respawn : Instances[Instances.Add(FFortAthenaLivingWorldEventInstance())];
    Instance.Category = Category;
    Instance.Event = Event;
    Instance.SpawnedActors = Actors;
    Instance.NextRespawnTime = 0.0f;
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
    if (!Default || BeginPlayIndex < 0 || !ActorDestroyed || !Register || !Unregister || !PointProviderInterfaceClass || !Member_LagerConfig.IsAvailable() || !Member_PointProviders.IsAvailable()
        || !Member_LoadedSpawnerDataClass.IsAvailable() || !Member_CachedGameState.IsAvailable() || !UFortAthenaAISpawnerData::HasDescriptorTag() || !AActor::HasOnDestroyed()
        || !UFortServerBotManagerAthena::HasSpawnAI())
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: UFortAthenaLivingWorldManager's members or natives aren't all in this build (component BeginPlay slot %d), so its creatures don't spawn"), BeginPlayIndex);
        return;
    }
    // EventInstances: OnSpawnedActorDestroy's body (13.00 0xFFFF8008C9385C60) reads its data and count.
    const int32_t Expected = Member_CachedGameState.GetOffsetChecked() + 4 * static_cast<int32_t>(sizeof(void*));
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
    if (EventInstancesOffset < 0 || StaticClass()->GetPropertiesSize() < Expected + CachedPlaylistContextTagsFromInstances + static_cast<int32_t>(sizeof(FGameplayTagContainer)))
    {
        UE_LOG(LogLivingWorld, Error, TEXT("Finder: UFortAthenaLivingWorldManager's EventInstances isn't at +0x%X, so its creatures don't spawn"), Expected);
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
    OnCurrentPlaylistLoadedOG = PlaylistLoaded->GetNativeFunc();
    PlaylistLoaded->SetNativeFunc(&execOnCurrentPlaylistLoaded);
    Register->SetNativeFunc(&execLivingWorldManagerRegisterPointProvider);
    Unregister->SetNativeFunc(&execLivingWorldManagerUnregisterPointProvider);
    Hooks::SwapVTable(L"UFortAthenaLivingWorldManager::BeginPlay", *reinterpret_cast<void***>(Default), BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
    UE_LOG(LogLivingWorld, Log, TEXT("Finder: UFortAthenaLivingWorldManager's server half is stripped, restored: BeginPlay (slot 0x%X) binds OnCurrentPlaylistLoaded, its volumes register, and events are generated (EventInstances +0x%X)"),
        BeginPlayIndex, EventInstancesOffset);
#endif
}
