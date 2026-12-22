#include "pch.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "AI/Navigation/NavCollision.h"
#include "AI/Navigation/NavMeshBoundsVolume.h"
#include "AI/Navigation/NavigationData.h"
#include "AI/Navigation/NavigationSystem.h"
#include "AI/Navigation/RecastNavMesh.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/WorldSettings.h"
#include "GameFramework/Volume.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Packed.h"
#include "PhysicsEngine/BodySetup.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Algo/StableSort.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Queue.h"
#include "Containers/Set.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"
#include "Misc/Crc.h"
#include "Templates/Atomic.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"

// The cache's file goes through the CRT (_wfsopen, fread, _chsize_s) on the worker: the engine's IFileManager isn't
// declared in Core.
#include <cstdio>
#include <io.h>
#include <share.h>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaNavMesh, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaNavMesh)

// 8.30's invoker tiles: the bot's surroundings (Core's radii ðŸŸ¡; 21.40 keeps a 5000 uu removal radius on its boxes).
static constexpr float InvokerGenerationRadius = 4000.0f;
static constexpr float InvokerRemovalRadius = 6000.0f;
// ENavDataGatheringModeConfig::Lazy and ERuntimeGenerationType::Dynamic.
static constexpr uint8_t GatheringLazy = 2;
static constexpr uint8_t RuntimeDynamic = 2;
// Tile jobs at once (Core's ðŸŸ¡): each one's geometry is gathered on the game thread when it starts (see
// InitializeForBots), so this bounds that work per frame; the tiles still build on the worker threads.
static constexpr int32_t MaxTileGenerationJobs = 8;
// The same for the navigation data Core has the engine spawn for Epic's bots (13.00's shape), where about 130 bots, henchmen
// included, need their tiles in the minute of the landings. Measured on 13.00: 8 jobs leave thousands of tiles waiting; 32
// build the whole island in 207 s at 33-35 ms a frame, 64 in 110 s but at 37-43 ms for the first minute. And with invokers
// ARecastNavMesh::UpdateActiveTiles (13.00 0x4EB94A0) compares every active tile with every
// other, so the radius sets the hitch: about 300 ms with 4000 / 6000's 10,700 active tiles.
static constexpr float PlayerBotInvokerGenerationRadius = 2500.0f;
static constexpr float PlayerBotInvokerRemovalRadius = 3500.0f;
static constexpr int32_t PlayerBotMaxTileGenerationJobs = 32;

static bool bInitialized = false;
static bool bReady = false;
static bool bTried = false;
// The bots path on a navmesh the match's levels brought built (6.20's Deimos playlists), not on Core's own.
static bool bLevelNavData = false;
static FWeakObjectPtr NavDataPtr;
// The navmesh whose default query extent was last logged (once per navmesh).
static FWeakObjectPtr QueryExtentLoggedFor;

static double NowMs()
{
    return FPlatformTime::Seconds() * 1000.0;
}

static FString NameOf(const UObject* Object)
{
    return Object ? Object->GetName() : FString(L"none");
}

// A pointer member of Object, by its reflected name (a property Core has no wrapper for).
static UObject** ObjectMember(UObject* Object, const wchar_t* Name)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == sizeof(UObject*) ? reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(Object) + Property->GetOffset_ForInternal()) : nullptr;
}

// The agent a Battle Royale player is: a recast navmesh's agent (not STW's building-grid graph) whose radius is
// nearest the player capsule's ðŸŸ¡ (Fortnite's player capsule is 36 x 90 half-height).
static int32_t PickPlayerAgent(UNavigationSystem* NavSys)
{
    static UClass* RecastClass = ARecastNavMesh::StaticClass();
    TStructArray<FNavDataConfig>& Agents = NavSys->SupportedAgents;
    int32_t Best = -1;
    float BestScore = 1.0e9f;
    for (int32_t Index = 0; Index < Agents.Num(); ++Index)
    {
        FNavDataConfig& Agent = Agents[Index];
        UClass* DataClass = Agent.GetNavDataClass();
        const float Radius = Agent.AgentRadius;
        const FVector QueryExtent = Agent.DefaultQueryExtent;
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: agent %d %s: %s, radius %.0f, height %.0f, default query extent (%.0f, %.0f, %.0f)"), Index, *static_cast<FName>(Agent.Name).ToString(), *NameOf(DataClass),
            Radius, static_cast<float>(Agent.AgentHeight), QueryExtent.X, QueryExtent.Y, QueryExtent.Z);
        if (!DataClass || !RecastClass || !DataClass->IsChildOf(RecastClass))
        {
            continue;
        }
        const float Score = FMath::Abs(Radius - 36.0f);
        if (Score < BestScore)
        {
            BestScore = Score;
            Best = Index;
        }
    }
    return Best;
}

// One NavMeshBoundsVolume over the island. Battle Royale's cook strips the brushes, and a spawned volume has none:
// its brush component's bounds come from a one-box body setup instead (UBrushComponent::CalcBounds uses
// BrushBodySetup without a brush), a box the island's size.
static ANavMeshBoundsVolume* SpawnIslandBounds(UWorld* World, const FBox& Island)
{
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.ObjectFlags = SpawnInfo.ObjectFlags | RF_Transient;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ANavMeshBoundsVolume* Volume = World->SpawnActor<ANavMeshBoundsVolume>(ANavMeshBoundsVolume::StaticClass(), SpawnInfo);
    UPrimitiveComponent* BrushComponent = Volume ? reinterpret_cast<AVolume*>(Volume)->GetBrushComponent() : nullptr;
    UObject** BodySetupMember = BrushComponent ? ObjectMember(reinterpret_cast<UObject*>(BrushComponent), L"BrushBodySetup") : nullptr;
    if (!BodySetupMember)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the bounds volume has no brush component to shape"));
        return Volume;
    }
    UBodySetup* BodySetup = NewObject<UBodySetup>(reinterpret_cast<UObject*>(BrushComponent), UBodySetup::StaticClass());
    if (BodySetup)
    {
        FKBoxElem& Elem = BodySetup->AggGeom.BoxElems.AddDefaulted();
        // The box is the island's size at scale 1: FKAggregateGeom::CalcAABB scales box elements by the smallest
        // axis of the component's scale (the first run's island-scaled unit box came out a 22440 cube).
        const FVector Size = Island.Max - Island.Min;
        Elem.X = Size.X;
        Elem.Y = Size.Y;
        Elem.Z = Size.Z;
        *BodySetupMember = reinterpret_cast<UObject*>(BodySetup);
    }
    if (USceneComponent* Root = Volume->GetRootComponent())
    {
        Root->Mobility = EComponentMobility::Movable;
    }
    Volume->SetActorLocation(Island.GetCenter());
    return Volume;
}

// 3.0's Athena world is made without a navigation system: its world settings turn bEnableNavigationSystem off, so
// UWorld::InitWorld and LoadMap's UNavigationSystem::InitializeForWorld skip CreateNavigationSystem. 8.30's Athena
// world has one (UAthenaNavSystem, from its world settings and DefaultEngine's NavigationSystemClass). Core turns
// the world's setting on and runs the engine's own InitializeForWorld(World, GameMode) as LoadMap does: it makes
// GEngine's NavigationSystemClass for the world and runs its OnWorldInitDone. The class default's config is
// 8.30's UAthenaNavSystemConfig for the new system's lifetime (invokers only, no data spawned for every agent, lazy
// gathering), so the system is born with it, as from DefaultEngine.ini; the default is put back afterwards.
//
// 4.2 (UE 4.20's NavigationSystem module) makes the world's system from its world settings' NavigationSystemConfig
// instead (FNavigationSystem::AddNavigationSystemToWorld, LoadMap's call in InitializeForWorld's place), and
// Athena_Terrain's has none. The world settings get a UAthenaNavSystemConfig (8.30's Athena world settings have
// one) that makes GEngine's NavigationSystemClass, and the engine's own AddNavigationSystemToWorld(World, GameMode)
// runs as LoadMap does: UNavigationSystemConfig::CreateAndConfigureNavigationSystem, UWorld::SetNavigationSystem and
// the system's InitializeForWorld.
static UClass* PrepareNavigationSystemConfig(AWorldSettings* Settings, UClass* EngineClass)
{
    UNavigationSystemConfig* Config = Settings->NavigationSystemConfig;
    if (!Config)
    {
        UClass* AthenaConfigClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystemConfig");
        UClass* ConfigClass = AthenaConfigClass ? AthenaConfigClass : UNavigationSystemModuleConfig::StaticClass();
        Config = ConfigClass ? NewObject<UNavigationSystemConfig>(reinterpret_cast<UObject*>(Settings), ConfigClass) : nullptr;
        if (!Config)
        {
            return nullptr;
        }
        Settings->NavigationSystemConfig = Config;
    }
    const FString ClassPath = Config->NavigationSystemClass.ToString();
    UClass* NavSysClass = ClassPath.Len() > 0 ? FindObject<UClass>(nullptr, *ClassPath) : nullptr;
    if (!NavSysClass && EngineClass)
    {
        Config->NavigationSystemClass.SetPath(reinterpret_cast<UObject*>(EngineClass)->GetPathName());
        NavSysClass = EngineClass;
    }
    // No navigation data spawned for every agent by itself (UNavigationSystemV1::Configure copies it into the
    // system's bAutoCreateNavigationData).
    if (Config->IsA(UNavigationSystemModuleConfig::StaticClass()))
    {
        static_cast<UNavigationSystemModuleConfig*>(Config)->bAutoSpawnMissingNavData = false;
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: the world settings' navigation config is %s, for %s"), *NameOf(reinterpret_cast<UObject*>(Config)), *NameOf(reinterpret_cast<UObject*>(NavSysClass)));
    return NavSysClass;
}

static UNavigationSystem* CreateNavigationSystem(UWorld* World)
{
    AWorldSettings* Settings = World->GetWorldSettings(false, false);
    const bool bFromConfig = AWorldSettings::HasNavigationSystemConfig();
    UClass* NavSysClass = GEngine->NavigationSystemClass;
    if (bFromConfig && Settings)
    {
        NavSysClass = Finder::ResolveAddNavigationSystemToWorldLive(UWorld::NavigationSystemOffset(), AWorldSettings::NavigationSystemConfigOffset())
            ? PrepareNavigationSystemConfig(Settings, NavSysClass) : nullptr;
    }
    UNavigationSystem* Default = NavSysClass ? reinterpret_cast<UNavigationSystem*>(NavSysClass->GetDefaultObject()) : nullptr;
    if (!Settings || !Default || (!bFromConfig && !Finder::ResolveNavigationSystemInitializeForWorldLive(UWorld::NavigationSystemOffset())))
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: can't make the world's navigation system (settings %s, class %s)"), *NameOf(reinterpret_cast<UObject*>(Settings)), *NameOf(reinterpret_cast<UObject*>(NavSysClass)));
        return nullptr;
    }
    const bool bWasEnabled = Settings->bEnableNavigationSystem;
    const bool bWasInvokersOnly = Default->bGenerateNavigationOnlyAroundNavigationInvokers;
    const bool bWasAutoCreate = Default->bAutoCreateNavigationData;
    const uint8_t WasGathering = Default->DataGatheringMode;
    Settings->bEnableNavigationSystem = true;
    Default->bGenerateNavigationOnlyAroundNavigationInvokers = true;
    Default->bAutoCreateNavigationData = false;
    Default->DataGatheringMode = GatheringLazy;
    const double Started = NowMs();
    if (bFromConfig)
    {
        FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
    }
    else
    {
        UNavigationSystem::InitializeForWorld(World, FNavigationSystemRunMode::GameMode);
    }
    Default->bGenerateNavigationOnlyAroundNavigationInvokers = bWasInvokersOnly;
    Default->bAutoCreateNavigationData = bWasAutoCreate;
    Default->DataGatheringMode = WasGathering;
    UNavigationSystem* NavSys = World->GetNavigationSystem();
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: the world's navigation system was %s (world settings had navigation %s); made %s in %.0f ms"), NavSys ? L"made" : L"not made",
        bWasEnabled ? L"on" : L"off", *NameOf(reinterpret_cast<UObject*>(NavSys)), NowMs() - Started);
    return NavSys;
}

// ---- The navmesh tile cache (Core's) ----
//
// A finished tile is one dtMeshTile data blob (dtCreateNavMeshData's, what AddGeneratedTiles hands dtNavMesh::addTile;
// FPImplRecastNavMesh::Serialize, 3.1 0x1E29650, saves the same per tile). Core copies each one the engine builds for a
// tile nobody has cached, writes it to the cache file on a worker thread, and adds the cached ones to the next matches'
// navmesh. Detour keeps no pointers in the blob (addTile points the tile into it and rebuilds its links), so a copy taken
// from the live tile adds again as it was built. Core keeps the data (flags 0, not DT_TILE_FREE_DATA): the engine's
// removeTile then leaves it, and the same tile can be added again.
//
// The generator only builds tiles in its ActiveTiles (the invokers' tiles, bRestrictBuildingToActiveTiles), and
// ARecastNavMesh::UpdateActiveTiles (3.1 0x1E30930) re-adds (ReAddTiles 0x1E51DD0, a full rebuild) every tile that
// wasn't active at its last update. Core keeps the cached tiles around each bot in ActiveTiles ahead of the bot, so
// the update finds them active and leaves them be; a structure's dirty area there still rebuilds them through the
// engine's MarkDirtyTiles (they are active), and that rebuild is kept for this match only.
//
// File (little-endian), beside Core.dll in NavCache\:
//   header: "CNAV", format version, changelist, map name (length, UTF-16), the navmesh's agent radius and height, tile
//           size, cell size and height, Detour's origin and tile width and height, CRC32 of all of it
//   records: "TILE", tile x, y, layer count, then per layer: layer, size, CRC32, the dtMeshTile data
// 2 when the server's static meshes have their navigation collision (UNavCollision::CreateOnServer, 8.30+): their
// tiles hold the buildings, so a cache of tiles built on the landscape alone isn't read.
static uint32_t TileCacheFormatVersion()
{
    return UNavCollision::IsCreatedOnServer() ? 2 : 1;
}
static constexpr uint32_t TileCacheMagic = 'V' << 24 | 'A' << 16 | 'N' << 8 | 'C';
static constexpr uint32_t TileRecordMagic = 'E' << 24 | 'L' << 16 | 'I' << 8 | 'T';
static constexpr uint32_t MaxTileDataSize = 16 * 1024 * 1024;
static constexpr uint32_t MaxTileLayers = 64;
// Core's ðŸŸ¡: how often the active tiles are looked at, how many cached tiles are added per frame at match start and
// per look while the bots move, how often new tiles are written, and how long a tile that left the active ones is
// watched for the engine removing it.
static constexpr double TileCacheScanIntervalMs = 250.0;
static constexpr int32_t TileCachePreloadPerFrame = 256;
static constexpr int32_t TileCacheAddsPerScan = 128;
static constexpr double TileCacheWriteIntervalMs = 5000.0;
static constexpr int32_t TileCacheWriteBatch = 64;
static constexpr double TileCacheLeftActiveWatchMs = 3000.0;
static constexpr double TileCacheSummaryIntervalMs = 30000.0;

namespace
{
    // UE 4.20's Detour, the same in 2.5, 3.0, 3.1 and 3.2: dtNavMesh (dtNavMesh::init 3.1 0x1C7BB40, getTileRefAt 0x1C7B670)
    // and dtMeshTile (176 bytes; getTile 0x1C7B310) and dtMeshHeader. UE 4.21's (5.0 to 6.21) is the same: dtNavMesh::init
    // (5.41 0x2B2B080, 6.02 0x2B93140, 6.10 0x2BF41D0, 6.20 0x2C52E70, 6.21 0x2C68D80) fills m_orig +28, m_tileWidth +40,
    // m_tileHeight +44, m_tileLutMask +56, m_posLookup +128, m_tiles +144 (176 each); dtNavMesh::addTile (5.41 0x2B1C240,
    // 6.02 0x2B84300, 6.10 0x2BE5370, 6.20 0x2C44010, 6.21 0x2C59F20) takes the same arguments, wants DT_NAVMESH_MAGIC and
    // DT_NAVMESH_VERSION 7, hashes x and y with the same constants, compares the header's x +8, y +12 and layer +16 (an
    // int), and points the tile's header +8 and data +88 at the blob, dataSize +96, flags +100, next +104; removeTile
    // (6.20 0x2C57400) frees the data only with DT_TILE_FREE_DATA.
    namespace Detour
    {
        constexpr ptrdiff_t NavMeshOrig = 28;
        constexpr ptrdiff_t NavMeshTileWidth = 40;
        constexpr ptrdiff_t NavMeshTileHeight = 44;
        constexpr ptrdiff_t NavMeshTileLutMask = 56;
        constexpr ptrdiff_t NavMeshPosLookup = 128;
        constexpr ptrdiff_t TileHeader = 8;
        constexpr ptrdiff_t TileData = 88;
        constexpr ptrdiff_t TileDataSize = 96;
        constexpr ptrdiff_t HeaderX = 8;
        constexpr ptrdiff_t HeaderY = 12;
        constexpr ptrdiff_t HeaderLayer = 16;
        constexpr uint32_t NavMeshMagic = 'D' << 24 | 'N' << 16 | 'A' << 8 | 'V';
        constexpr uint32_t Failure = 1u << 31;
        constexpr uint32_t WrongMagic = 1u << 0;
        constexpr uint32_t WrongVersion = 1u << 1;
    }

    // FIntPoint, the generator's ActiveTiles' element.
    struct FTileCoord
    {
        int32_t X = 0;
        int32_t Y = 0;
    };
}

static uint64_t TileKey(int32_t X, int32_t Y)
{
    return static_cast<uint64_t>(static_cast<uint32_t>(X)) << 32 | static_cast<uint32_t>(Y);
}

static int32_t TileKeyX(uint64_t Key)
{
    return static_cast<int32_t>(static_cast<uint32_t>(Key >> 32));
}

static int32_t TileKeyY(uint64_t Key)
{
    return static_cast<int32_t>(static_cast<uint32_t>(Key));
}

namespace
{
    // A tile layer's Detour data: shared between the game thread and FTileCacheWorker's thread.
    using FTileData = TSharedPtr<TArray<uint8_t>, ESPMode::ThreadSafe>;

    struct FTileLayer
    {
        int32_t Layer = 0;
        FTileData Data;
    };

    // Every layer of one tile (x, y).
    using FTileLayers = TArray<FTileLayer>;

    // A tile's key and its layers, as the file holds them.
    using FTileRecord = TPair<uint64_t, FTileLayers>;

    struct FTileCacheKey
    {
        uint32_t Changelist = 0;
        FString Map;
        float AgentRadius = 0.0f;
        float AgentHeight = 0.0f;
        float TileSizeUU = 0.0f;
        float CellSize = 0.0f;
        float CellHeight = 0.0f;

        bool operator==(const FTileCacheKey& Other) const
        {
            return Changelist == Other.Changelist && Map.Equals(Other.Map, ESearchCase::CaseSensitive) && AgentRadius == Other.AgentRadius && AgentHeight == Other.AgentHeight
                && TileSizeUU == Other.TileSizeUU && CellSize == Other.CellSize && CellHeight == Other.CellHeight;
        }
    };

    // dtNavMesh's origin and tile size (Recast coordinates): a tile's x and y are counted from them.
    struct FTileCacheParams
    {
        float Orig[3] = {};
        float TileWidth = 0.0f;
        float TileHeight = 0.0f;

        bool operator==(const FTileCacheParams& Other) const = default;
    };
}

// The index of Path's last backslash or slash, -1 without one.
static int32_t FindLastSlash(const FString& Path)
{
    for (int32_t Index = Path.Len() - 1; Index >= 0; --Index)
    {
        if (Path[Index] == L'\\' || Path[Index] == L'/')
        {
            return Index;
        }
    }
    return -1;
}

// Core.dll's folder: Core's own, kept between matches and launches.
static FString CoreDirectory()
{
    HMODULE Module = nullptr;
    wchar_t Path[MAX_PATH] = {};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&CoreDirectory), &Module)
        || !GetModuleFileNameW(Module, Path, MAX_PATH))
    {
        return FString();
    }
    const FString FullPath = Path;
    return FullPath.Left(FindLastSlash(FullPath) + 1);
}

static FString TileCachePath(const FTileCacheKey& Key)
{
    const FString Directory = CoreDirectory();
    if (Directory.IsEmpty())
    {
        return FString();
    }
    FString Map = Key.Map;
    for (int32_t Index = 0; Index < Map.Len(); ++Index)
    {
        if (!FChar::IsAlnum(Map[Index]) && Map[Index] != L'_' && Map[Index] != L'-')
        {
            Map[Index] = L'_';
        }
    }
    return FString::Printf(L"%sNavCache\\%u-%s-R%.0f-H%.0f.navcache", *Directory, Key.Changelist, *Map, Key.AgentRadius, Key.AgentHeight);
}

namespace
{
    // Core's one thread for the cache's file: reading it and appending to it, in order, off the game thread.
    class FTileCacheWorker : public FRunnable
    {
    public:
        static void Enqueue(TFunction<void()> Job)
        {
            // Never destroyed: its thread waits for jobs until the process exits.
            static FTileCacheWorker* Worker = new FTileCacheWorker();
            Worker->Jobs.Enqueue(MoveTemp(Job));
            Worker->WorkEvent->Trigger();
        }

        uint32_t Run() override
        {
            for (;;)
            {
                TFunction<void()> Job;
                while (Jobs.Dequeue(Job))
                {
                    Job();
                    // The job's captures (a write's tiles) go now, not with the next job.
                    Job = nullptr;
                }
                // Auto-reset: a Trigger after the queue was found empty leaves it set, so no job waits unseen.
                WorkEvent->Wait();
            }
        }

    private:
        FTileCacheWorker()
            : WorkEvent(FPlatformProcess::CreateSynchEvent())
        {
            Thread = FRunnableThread::Create(this, L"CoreNavTileCache");
        }

        TQueue<TFunction<void()>, EQueueMode::Mpsc> Jobs;
        FEvent* WorkEvent = nullptr;
        FRunnableThread* Thread = nullptr;
    };
}

static void AppendBytes(TArray<uint8_t>& Bytes, const void* Value, int32_t Size)
{
    if (Size > 0)
    {
        const int32_t Offset = Bytes.AddUninitialized(Size);
        FMemory::Memcpy(Bytes.GetData() + Offset, Value, Size);
    }
}

// The file's header, without its CRC.
static TArray<uint8_t> TileCacheHeader(const FTileCacheKey& Key, const FTileCacheParams& Params)
{
    TArray<uint8_t> Bytes;
    const uint32_t MapLength = static_cast<uint32_t>(Key.Map.Len());
    AppendBytes(Bytes, &TileCacheMagic, 4);
    const uint32_t FormatVersion = TileCacheFormatVersion();
    AppendBytes(Bytes, &FormatVersion, 4);
    AppendBytes(Bytes, &Key.Changelist, 4);
    AppendBytes(Bytes, &MapLength, 4);
    AppendBytes(Bytes, *Key.Map, MapLength * sizeof(wchar_t));
    for (const float Value : { Key.AgentRadius, Key.AgentHeight, Key.TileSizeUU, Key.CellSize, Key.CellHeight, Params.Orig[0], Params.Orig[1], Params.Orig[2], Params.TileWidth, Params.TileHeight })
    {
        AppendBytes(Bytes, &Value, 4);
    }
    return Bytes;
}

// Size bytes of tile data, a copy of Bytes when given.
static FTileData MakeTileData(const uint8_t* Bytes, int32_t Size)
{
    const TSharedRef<TArray<uint8_t>, ESPMode::ThreadSafe> Data = MakeShared<TArray<uint8_t>, ESPMode::ThreadSafe>();
    Data->AddUninitialized(Size);
    if (Bytes)
    {
        FMemory::Memcpy(Data->GetData(), Bytes, Size);
    }
    return Data;
}

namespace
{
    // What the worker read from the file, for the game thread.
    struct FTileCacheRead
    {
        TAtomic<bool> bDone = false;
        bool bFound = false;
        bool bMatches = false;
        FString Problem;
        FTileCacheParams Params;
        TArray<FTileRecord> Tiles;
        size_t Layers = 0;
        size_t Bytes = 0;
        size_t DroppedBytes = 0;
        double Ms = 0.0;
    };
}

// The worker's read: the header must be this key's exactly, each record whole with its CRCs. A record that isn't
// (the server stopped while writing it, or the file is damaged) ends the read, and the file is cut back to the records
// before it, so the next writes follow good ones.
static void ReadTileCache(const FString& Path, const FTileCacheKey& Key, FTileCacheRead& Read)
{
    const double Started = NowMs();
    FILE* File = _wfsopen(*Path, L"rb", _SH_DENYWR);
    if (!File)
    {
        Read.Ms = NowMs() - Started;
        return;
    }
    Read.bFound = true;
    const auto Get = [File](void* Value, size_t Size) { return fread(Value, 1, Size, File) == Size; };
    uint32_t Magic = 0;
    uint32_t Version = 0;
    FTileCacheKey FileKey;
    uint32_t MapLength = 0;
    bool bHeader = Get(&Magic, 4) && Magic == TileCacheMagic && Get(&Version, 4) && Get(&FileKey.Changelist, 4) && Get(&MapLength, 4) && MapLength < 256;
    if (bHeader)
    {
        TArray<wchar_t> MapChars;
        MapChars.AddUninitialized(static_cast<int32_t>(MapLength));
        bHeader = Get(MapChars.GetData(), MapLength * sizeof(wchar_t));
        FileKey.Map.Append(MapChars.GetData(), static_cast<int32_t>(MapLength));
    }
    for (float* Value : { &FileKey.AgentRadius, &FileKey.AgentHeight, &FileKey.TileSizeUU, &FileKey.CellSize, &FileKey.CellHeight, &Read.Params.Orig[0], &Read.Params.Orig[1], &Read.Params.Orig[2], &Read.Params.TileWidth, &Read.Params.TileHeight })
    {
        bHeader = bHeader && Get(Value, 4);
    }
    uint32_t HeaderCrc = 0;
    bHeader = bHeader && Get(&HeaderCrc, 4);
    if (bHeader && Version == TileCacheFormatVersion())
    {
        const TArray<uint8_t> Expected = TileCacheHeader(FileKey, Read.Params);
        bHeader = FCrc::MemCrc32(Expected.GetData(), Expected.Num()) == HeaderCrc;
    }
    if (!bHeader || Version != TileCacheFormatVersion())
    {
        Read.Problem = !bHeader ? FString(L"its header is damaged") : FString::Printf(L"it is format %u (Core writes %u)", Version, TileCacheFormatVersion());
    }
    else if (!(FileKey == Key))
    {
        Read.Problem = FString::Printf(L"it is for CL %u %s (radius %.0f, height %.0f, tile %.0f, cell %.1f x %.1f)", FileKey.Changelist, *FileKey.Map, FileKey.AgentRadius, FileKey.AgentHeight, FileKey.TileSizeUU,
            FileKey.CellSize, FileKey.CellHeight);
    }
    if (!Read.Problem.IsEmpty())
    {
        fclose(File);
        Read.Ms = NowMs() - Started;
        return;
    }
    Read.bMatches = true;

    long long ValidEnd = _ftelli64(File);
    for (;;)
    {
        uint32_t RecordMagic = 0;
        int32_t X = 0;
        int32_t Y = 0;
        uint32_t LayerCount = 0;
        if (!Get(&RecordMagic, 4))
        {
            break;
        }
        if (RecordMagic != TileRecordMagic || !Get(&X, 4) || !Get(&Y, 4) || !Get(&LayerCount, 4) || LayerCount == 0 || LayerCount > MaxTileLayers)
        {
            break;
        }
        FTileLayers Layers;
        bool bWhole = true;
        for (uint32_t Index = 0; Index < LayerCount && bWhole; ++Index)
        {
            FTileLayer Layer;
            uint32_t Size = 0;
            uint32_t Crc = 0;
            bWhole = Get(&Layer.Layer, 4) && Get(&Size, 4) && Get(&Crc, 4) && Size >= 4 && Size <= MaxTileDataSize;
            if (bWhole)
            {
                Layer.Data = MakeTileData(nullptr, static_cast<int32_t>(Size));
                bWhole = Get(Layer.Data->GetData(), Size) && FCrc::MemCrc32(Layer.Data->GetData(), static_cast<int32_t>(Size)) == Crc && *reinterpret_cast<const uint32_t*>(Layer.Data->GetData()) == Detour::NavMeshMagic;
                Read.Bytes += Size;
            }
            Layers.Add(MoveTemp(Layer));
        }
        if (!bWhole)
        {
            break;
        }
        Read.Layers += Layers.Num();
        Read.Tiles.Add(FTileRecord{ TileKey(X, Y), MoveTemp(Layers) });
        ValidEnd = _ftelli64(File);
    }
    _fseeki64(File, 0, SEEK_END);
    const long long FileEnd = _ftelli64(File);
    fclose(File);
    if (FileEnd > ValidEnd)
    {
        Read.DroppedBytes = static_cast<size_t>(FileEnd - ValidEnd);
        if (FILE* Cut = _wfsopen(*Path, L"r+b", _SH_DENYRW))
        {
            _chsize_s(_fileno(Cut), ValidEnd);
            fclose(Cut);
        }
    }
    Read.Ms = NowMs() - Started;
}

// The worker's write: the new tiles appended (after a header when the file is new, or started over when it was
// another key's).
static void WriteTileCache(const FString& Path, const FTileCacheKey& Key, const FTileCacheParams& Params, bool bFresh, const TArray<FTileRecord>& Tiles)
{
    const double Started = NowMs();
    const int32_t Slash = FindLastSlash(Path);
    CreateDirectoryW(*(Slash < 0 ? Path : Path.Left(Slash)), nullptr);
    FILE* File = _wfsopen(*Path, bFresh ? L"wb" : L"ab", _SH_DENYWR);
    if (!File)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: can't write the navmesh cache %s (%d tiles not saved)"), *Path, Tiles.Num());
        return;
    }
    _fseeki64(File, 0, SEEK_END);
    if (_ftelli64(File) == 0)
    {
        const TArray<uint8_t> Header = TileCacheHeader(Key, Params);
        const uint32_t HeaderCrc = FCrc::MemCrc32(Header.GetData(), Header.Num());
        fwrite(Header.GetData(), 1, Header.Num(), File);
        fwrite(&HeaderCrc, 1, 4, File);
    }
    size_t Bytes = 0;
    TArray<uint8_t> Record;
    for (const FTileRecord& Tile : Tiles)
    {
        Record.Reset();
        const int32_t X = TileKeyX(Tile.Key);
        const int32_t Y = TileKeyY(Tile.Key);
        const uint32_t LayerCount = static_cast<uint32_t>(Tile.Value.Num());
        AppendBytes(Record, &TileRecordMagic, 4);
        AppendBytes(Record, &X, 4);
        AppendBytes(Record, &Y, 4);
        AppendBytes(Record, &LayerCount, 4);
        for (const FTileLayer& Layer : Tile.Value)
        {
            const uint32_t Size = static_cast<uint32_t>(Layer.Data->Num());
            const uint32_t Crc = FCrc::MemCrc32(Layer.Data->GetData(), static_cast<int32_t>(Size));
            AppendBytes(Record, &Layer.Layer, 4);
            AppendBytes(Record, &Size, 4);
            AppendBytes(Record, &Crc, 4);
            AppendBytes(Record, Layer.Data->GetData(), static_cast<int32_t>(Size));
        }
        // One fwrite per tile: a server stopped mid-write leaves at most this record cut short.
        fwrite(Record.GetData(), 1, Record.Num(), File);
        Bytes += Record.Num();
    }
    fclose(File);
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s %d new navmesh tiles (%llu KB) to the cache in %.0f ms"), bFresh ? L"started the cache file with" : L"saved", Tiles.Num(), Bytes / 1024, NowMs() - Started);
}

namespace
{
    // The cache: the process's cached tiles for its key (read once, added to every match's navmesh), and this match's.
    struct FTileCache
    {
        FTileCacheKey Key;
        bool bHasKey = false;
        FString Path;
        TSharedPtr<FTileCacheRead, ESPMode::ThreadSafe> PendingRead;
        // The file was read (or there was none): Base is what it had, plus what this process saved since.
        bool bRead = false;
        bool bFileParamsKnown = false;
        FTileCacheParams FileParams;
        // The next write starts the file over: there is none yet, or it was another key's or damaged.
        bool bWriteFresh = true;
        // The base map's tiles, by (x, y).
        TMap<uint64_t, FTileLayers> Base;

        // This match's.
        bool bDisabled = false;
        ANavigationData* NavData = nullptr;
        uint8_t* DetourNavMesh = nullptr;
        uint8_t* Generator = nullptr;
        ptrdiff_t GeneratorOffset = -1;
        bool bParamsKnown = false;
        FTileCacheParams Params;
        // Tiles the engine built again this match (a structure's dirty area, or a tile Core didn't keep active): this
        // match's version, put back if the engine drops the tile. Empty: the engine left no navmesh there.
        TMap<uint64_t, FTileLayers> Latest;
        // Tiles a structure changed this match (AddDirtyArea): Changed until the engine builds them again, Touched for
        // the rest of the match (never saved as the base map's).
        TSet<uint64_t> Changed;
        TSet<uint64_t> Touched;
        TArray<FBox> PendingDirtyAreas;
        // The tile data at each looked-at tile when Core last looked, to tell the engine's new tiles.
        TMap<uint64_t, TArray<const void*>> Seen;
        // Core's tile data in the navmesh, kept alive while it is there.
        TMap<const void*, FTileData> InMesh;
        // The last match's, freed one match later (its navmesh may outlive its world for a while).
        TArray<FTileData> Retired;
        TSet<uint64_t> LastActive;
        TMap<uint64_t, double> LeftActive;
        TArray<FWeakObjectPtr> Invokers;
        TArray<uint64_t> PreloadQueue;
        int32_t PreloadNext = 0;
        bool bPreloadStarted = false;
        bool bPreloadDone = false;
        double PreloadStarted = 0.0;
        double PreloadAddMs = 0.0;
        int32_t PreloadFrames = 0;
        int32_t PreloadAdded = 0;
        int32_t PreloadFailed = 0;
        TArray<FTileRecord> Unwritten;
        double LastWrite = 0.0;
        double NextScan = 0.0;
        double NextSummary = 0.0;
        int32_t TilesSaved = 0;
        int32_t TilesRebuilt = 0;
        int32_t TilesRestored = 0;
        // Cached tiles Core kept active ahead of a bot (each one the engine would have built again).
        TSet<uint64_t> KeptActive;
        int32_t AddFailures = 0;
        // Tiles that became active with no navmesh there, since when: the wait for the engine's tile, which a cached
        // tile kept active doesn't have.
        TMap<uint64_t, double> WaitingSince;
        double EngineWaitMs = 0.0;
        int32_t EngineWaits = 0;
    };
}

static FTileCache TileCache;

// The tile data at (X, Y), every layer: dtNavMesh's position lookup (getTileRefAt's hash and chain).
template <typename FunctionType>
static void ForEachTileAt(const uint8_t* NavMesh, int32_t X, int32_t Y, FunctionType&& Visit)
{
    const uint32_t Mask = static_cast<uint32_t>(*reinterpret_cast<const int32_t*>(NavMesh + Detour::NavMeshTileLutMask));
    const uint8_t* const* Lookup = *reinterpret_cast<const uint8_t* const* const*>(NavMesh + Detour::NavMeshPosLookup);
    if (!Lookup)
    {
        return;
    }
    const uint32_t Hash = (0x8DA6B343u * static_cast<uint32_t>(X) + 0xD8163841u * static_cast<uint32_t>(Y)) & Mask;
    for (const uint8_t* Tile = Lookup[Hash]; Tile; Tile = *reinterpret_cast<const uint8_t* const*>(Tile + Natives::dtMeshTile_next))
    {
        const uint8_t* Header = *reinterpret_cast<const uint8_t* const*>(Tile + Detour::TileHeader);
        if (Header && *reinterpret_cast<const int32_t*>(Header + Detour::HeaderX) == X && *reinterpret_cast<const int32_t*>(Header + Detour::HeaderY) == Y)
        {
            Visit(*reinterpret_cast<const int32_t*>(Header + Detour::HeaderLayer), *reinterpret_cast<const uint8_t* const*>(Tile + Detour::TileData), *reinterpret_cast<const int32_t*>(Tile + Detour::TileDataSize));
        }
    }
}

// Every tile with data in the dtNavMesh: each chain of its position lookup walked once.
static int32_t CountBuiltTiles(const uint8_t* NavMesh)
{
    const uint8_t* const* Lookup = NavMesh ? *reinterpret_cast<const uint8_t* const* const*>(NavMesh + Detour::NavMeshPosLookup) : nullptr;
    const int32_t Mask = NavMesh ? *reinterpret_cast<const int32_t*>(NavMesh + Detour::NavMeshTileLutMask) : -1;
    int32_t Count = 0;
    for (int32_t Hash = 0; Lookup && Mask >= 0 && Hash <= Mask; ++Hash)
    {
        for (const uint8_t* Tile = Lookup[Hash]; Tile; Tile = *reinterpret_cast<const uint8_t* const*>(Tile + Natives::dtMeshTile_next))
        {
            Count += *reinterpret_cast<const uint8_t* const*>(Tile + Detour::TileHeader) ? 1 : 0;
        }
    }
    return Count;
}

// A registered recast navmesh of Agent's that came built over the island with its level (its tiles are there before
// any generation ran), and how many tiles it has; null when the world has none. OutAgentNavData is the agent's
// registered recast navmesh that isn't built over the island (10.10 to 10.40's Athena_Nav_Mall AthenaNavMesh-Deimos,
// the Retail Row Fiends': 2.3 MB in 10.40's server-assets pak, against 81.6 MB for 6.20's island-wide Deimos_Gameplay),
// with OutTiles its tiles, or -1 where they can't be counted.
static ANavigationData* FindBuiltNavData(UNavigationSystem* NavSys, FNavDataConfig& Agent, const FBox& IslandBounds, int32_t& OutTiles, ANavigationData*& OutAgentNavData)
{
    static UClass* RecastClass = ARecastNavMesh::StaticClass();
    OutTiles = 0;
    OutAgentNavData = nullptr;
    // The navmesh's Detour mesh (GetRecastMesh) is read through offsets this finds once. 10.40 (CL-9380822) doesn't
    // resolve it (its FRecastNavMeshGenerator::AddGeneratedTiles, 0x37250C0, reads no ActiveTiles): the agent's
    // registered navmesh is still found, its tiles uncounted.
    const bool bDetourRead = Finder::ResolveRecastNavMeshLive();
    for (ANavigationData* NavData : static_cast<TArray<ANavigationData*>&>(NavSys->NavDataSet))
    {
        if (!NavData || !RecastClass || !reinterpret_cast<UObject*>(NavData)->IsA(RecastClass))
        {
            continue;
        }
        FNavDataConfig& Config = NavData->NavDataConfig;
        const bool bSameAgent = static_cast<FName>(Config.Name) == static_cast<FName>(Agent.Name)
            || (FMath::Abs(Config.AgentRadius - Agent.AgentRadius) < 1.0f && FMath::Abs(Config.AgentHeight - Agent.AgentHeight) < 1.0f);
        const uint8_t* DetourNavMesh = bDetourRead ? static_cast<const uint8_t*>(reinterpret_cast<ARecastNavMesh*>(NavData)->GetRecastMesh()) : nullptr;
        const int32_t Tiles = !bSameAgent ? 0 : bDetourRead ? CountBuiltTiles(DetourNavMesh) : -1;
        // Built over the island: a tenth of the island's tile columns at least (Core's bound; an island-wide
        // navmesh has one or more layers in most of them, a point of interest's a few hundred).
        const float TileSize = ARecastNavMesh::HasTileSettings() ? static_cast<float>(reinterpret_cast<ARecastNavMesh*>(NavData)->TileSizeUU) : 0.0f;
        const FVector IslandSize = IslandBounds.Max - IslandBounds.Min;
        const int32_t MinTiles = TileSize > 1.0f ? FMath::Max(1, static_cast<int32_t>(FMath::CeilToFloat(IslandSize.X / TileSize) * FMath::CeilToFloat(IslandSize.Y / TileSize) / 10.0f)) : 1;
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: the world has %s for agent %s (radius %.0f, height %.0f)%s"), *NameOf(reinterpret_cast<UObject*>(NavData)),
            *static_cast<FName>(Config.Name).ToString(), static_cast<float>(Config.AgentRadius), static_cast<float>(Config.AgentHeight),
            !bSameAgent ? L", not the bots'" : !bDetourRead ? L", its tiles not counted" : DetourNavMesh ? *FString::Printf(L", %lld tiles built (%d cover the island)", static_cast<int64_t>(Tiles), MinTiles) : L", no Detour navmesh yet");
        if (Tiles >= MinTiles)
        {
            OutTiles = Tiles;
            OutAgentNavData = nullptr;
            return NavData;
        }
        if (bSameAgent && !OutAgentNavData)
        {
            OutTiles = Tiles;
            OutAgentNavData = NavData;
        }
    }
    return nullptr;
}

// A navmesh's tile jobs, set before its generator is made.
static void UseTileGenerationSettings(ANavigationData* NavData, int32_t MaxJobs)
{
    // Each tile's geometry gathered on the game thread as its job is made (FRecastTileGenerator::Setup's GatherGeometry,
    // the engine's default), the build itself still on a worker thread, a few jobs at once. FortNavMesh gathers it on the tile
    // jobs' worker threads (bDoFullyAsyncNavDataGathering), and with lazy gathering a landscape component's slice for a
    // tile is written into the component's one shared FNavigationRelevantData (3.1's DoAsyncGeometryGathering 0x1E3F3B0:
    // GatherGeometrySlice, StoreCollisionCache appending to its CollisionData, then emptying it). Two jobs over the same
    // component (any two neighbouring tiles) race on it: the second append breaks the first's header, and
    // FNavigationRelevantData::IsCollisionDataValid (0x1E1D190) logs "NavOctree element has corrupted collision data!
    // Owner:LandscapeHeightfieldCollisionComponent_N Bounds:IsValid=false" (402 times in one 3.1 match) and the tile is
    // built without the ground. A tile emptied by the other job before its append loses the ground without the error.
    if (ARecastNavMesh::HasTileGenerationSettings())
    {
        ARecastNavMesh* RecastNavMesh = reinterpret_cast<ARecastNavMesh*>(NavData);
        const bool bWasAsync = RecastNavMesh->bDoFullyAsyncNavDataGathering;
        const int32_t WasJobs = RecastNavMesh->MaxSimultaneousTileGenerationJobsCount;
        RecastNavMesh->bDoFullyAsyncNavDataGathering = false;
        RecastNavMesh->MaxSimultaneousTileGenerationJobsCount = FMath::Clamp(WasJobs, 1, MaxJobs);
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s gathers tile geometry on the game thread (was %s), %d tile jobs at once (was %d)"), *NameOf(NavData),
            bWasAsync ? L"on the jobs' threads" : L"on the game thread", static_cast<int32_t>(RecastNavMesh->MaxSimultaneousTileGenerationJobsCount), WasJobs);
    }
    else
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: %s has no tile generation settings; its landscape tiles may be built without the ground"), *NameOf(NavData));
    }
}

static bool HasTileAt(const uint8_t* NavMesh, uint64_t Key)
{
    bool bAny = false;
    ForEachTileAt(NavMesh, TileKeyX(Key), TileKeyY(Key), [&bAny](int32_t, const uint8_t*, int32_t) { bAny = true; });
    return bAny;
}

static TArray<FTileCoord>& ActiveTilesOf(uint8_t* Generator)
{
    return *reinterpret_cast<TArray<FTileCoord>*>(Generator + Natives::FRecastNavMeshGenerator_ActiveTiles);
}

// dtNavMesh::addTile with Core's data (flags 0: Core keeps it), counted as AddGeneratedTiles counts its tiles.
static uint32_t AddCachedTile(const FTileData& Data)
{
    uint64_t Ref = 0;
    const uint32_t Status = Natives::dtNavMesh_addTile(TileCache.DetourNavMesh, Data->GetData(), Data->Num(), 0, 0, &Ref);
    if (!(Status & Detour::Failure))
    {
        TileCache.InMesh.Add(Data->GetData(), Data);
        ++*reinterpret_cast<int32_t*>(TileCache.Generator + Natives::FRecastNavMeshGenerator_NumActiveTiles);
    }
    return Status;
}

// A wrong-magic or wrong-version tile means the cached data isn't this build's Detour's: the cache is dropped.
static void OnCachedTileRefused(uint32_t Status)
{
    ++TileCache.AddFailures;
    if (Status & (Detour::WrongMagic | Detour::WrongVersion))
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: dtNavMesh::addTile refused a cached tile (status 0x%X): the navmesh cache is dropped and starts over"), Status);
        TileCache.Base.Empty();
        TileCache.Unwritten.Reset();
        TileCache.PreloadQueue.Reset();
        TileCache.bWriteFresh = true;
    }
}

// Puts every layer of Layers into the navmesh; false when one was refused.
static bool AddCachedTiles(const FTileLayers& Layers)
{
    bool bAdded = true;
    for (const FTileLayer& Layer : Layers)
    {
        const uint32_t Status = AddCachedTile(Layer.Data);
        if (Status & Detour::Failure)
        {
            OnCachedTileRefused(Status);
            bAdded = false;
        }
    }
    return bAdded;
}

static const FTileLayers* CachedTile(uint64_t Key)
{
    if (const FTileLayers* Latest = TileCache.Latest.Find(Key))
    {
        return Latest;
    }
    return TileCache.Base.Find(Key);
}

// Tile coordinates under an unreal box (Recast's x is -X, its z is -Y).
static void MarkDirtyTiles(const FBox& Area)
{
    const FTileCacheParams& Params = TileCache.Params;
    const int32_t MinX = FMath::FloorToInt((-Area.Max.X - Params.Orig[0]) / Params.TileWidth);
    const int32_t MaxX = FMath::FloorToInt((-Area.Min.X - Params.Orig[0]) / Params.TileWidth);
    const int32_t MinY = FMath::FloorToInt((-Area.Max.Y - Params.Orig[2]) / Params.TileHeight);
    const int32_t MaxY = FMath::FloorToInt((-Area.Min.Y - Params.Orig[2]) / Params.TileHeight);
    for (int32_t X = MinX; X <= MaxX && MaxX - MinX < 64; ++X)
    {
        for (int32_t Y = MinY; Y <= MaxY && MaxY - MinY < 64; ++Y)
        {
            TileCache.Changed.Add(TileKey(X, Y));
            TileCache.Touched.Add(TileKey(X, Y));
        }
    }
}

// The same tile data, in any order (each pointer is there once).
static bool IsSameTileData(const TArray<const void*>& A, const TArray<const void*>& B)
{
    if (A.Num() != B.Num())
    {
        return false;
    }
    for (const void* Data : A)
    {
        if (!B.Contains(Data))
        {
            return false;
        }
    }
    return true;
}

// Looks at the tiles at Key. Tile data that isn't Core's is the engine's new tile there: saved when nobody cached the
// tile and no structure changed it this match, else kept as this match's version. bActive: Key is in ActiveTiles,
// where the engine removes a tile only when its rebuild left no navmesh.
static void InspectTile(uint64_t Key, bool bActive)
{
    struct FPresentTile
    {
        int32_t Layer;
        const uint8_t* Data;
        int32_t Size;
    };
    // Reused: thousands of tiles are looked at each time, nearly all unchanged.
    static TArray<FPresentTile> Tiles;
    static TArray<const void*> Present;
    Tiles.Reset();
    Present.Reset();
    ForEachTileAt(TileCache.DetourNavMesh, TileKeyX(Key), TileKeyY(Key), [](int32_t Layer, const uint8_t* Data, int32_t Size)
    {
        Tiles.Add({ Layer, Data, Size });
        Present.Add(Data);
    });
    const TArray<const void*>* SeenData = TileCache.Seen.Find(Key);
    if (SeenData ? IsSameTileData(*SeenData, Present) : Present.Num() == 0)
    {
        return;
    }
    TArray<const void*>& Previous = TileCache.Seen.FindOrAdd(Key);
    FTileLayers Layers;
    bool bEngineBuilt = false;
    for (const FPresentTile& Tile : Tiles)
    {
        if (TileCache.InMesh.Contains(Tile.Data))
        {
            continue;
        }
        bEngineBuilt = true;
        if (Tile.Data && Tile.Size >= 4 && static_cast<uint32_t>(Tile.Size) <= MaxTileDataSize && *reinterpret_cast<const uint32_t*>(Tile.Data) == Detour::NavMeshMagic)
        {
            Layers.Add(FTileLayer{ Tile.Layer, MakeTileData(Tile.Data, Tile.Size) });
        }
    }
    // Core's data the engine removed (a rebuild replaced it, or RemoveTiles) is out of the navmesh.
    for (const void* Data : Previous)
    {
        if (!Present.Contains(Data))
        {
            TileCache.InMesh.Remove(Data);
        }
    }
    const bool bHadTiles = Previous.Num() != 0;
    Previous = Present;
    if (!bEngineBuilt)
    {
        if (Previous.Num() == 0 && bHadTiles && bActive)
        {
            // Rebuilt to nothing (an active tile is only removed by its rebuild).
            TileCache.Latest.Add(Key, FTileLayers());
            TileCache.Changed.Remove(Key);
        }
        return;
    }
    TileCache.Changed.Remove(Key);
    if (const double* Waiting = TileCache.WaitingSince.Find(Key))
    {
        TileCache.EngineWaitMs += NowMs() - *Waiting;
        ++TileCache.EngineWaits;
        TileCache.WaitingSince.Remove(Key);
    }
    if (Layers.Num() == 0)
    {
        return;
    }
    // Layers Core put there that the engine's rebuild left are this match's version too (the data starts with its
    // dtMeshHeader).
    for (const void* Data : Previous)
    {
        if (const FTileData* Ours = TileCache.InMesh.Find(Data))
        {
            Layers.Add(FTileLayer{ *reinterpret_cast<const int32_t*>((*Ours)->GetData() + Detour::HeaderLayer), *Ours });
        }
    }
    if (!TileCache.Base.Contains(Key) && !TileCache.Touched.Contains(Key) && !TileCache.bDisabled)
    {
        // A tile of the base map nobody cached: saved. The file gets its own copy (the navmesh changes the links in
        // the data it holds).
        FTileLayers Copy;
        for (const FTileLayer& Layer : Layers)
        {
            Copy.Add(FTileLayer{ Layer.Layer, MakeTileData(Layer.Data->GetData(), Layer.Data->Num()) });
        }
        TileCache.Base.Add(Key, MoveTemp(Layers));
        TileCache.Unwritten.Add(FTileRecord{ Key, MoveTemp(Copy) });
        TileCache.Latest.Remove(Key);
        ++TileCache.TilesSaved;
    }
    else
    {
        TileCache.Latest.Add(Key, MoveTemp(Layers));
        ++TileCache.TilesRebuilt;
    }
}

// The cached tiles within reach of each bot (the generation radius and a tile, inside the removal radius) are put in
// the navmesh if they aren't there and added to ActiveTiles, ahead of UpdateActiveTiles: it finds them active and
// doesn't rebuild them. Tiles a structure changed are left out, so the engine builds them for the bot.
static void KeepCachedTilesActiveAround(const FVector& Location, TSet<uint64_t>& Active, int32_t& Budget)
{
    const FTileCacheParams& Params = TileCache.Params;
    const float Reach = FMath::Min(InvokerGenerationRadius + Params.TileWidth, InvokerRemovalRadius - Params.TileWidth);
    const int32_t Span = FMath::CeilToInt(Reach / Params.TileWidth) + 1;
    TArray<FTileCoord>& ActiveTiles = ActiveTilesOf(TileCache.Generator);
    const float RecastX = -Location.X - Params.Orig[0];
    const float RecastZ = -Location.Y - Params.Orig[2];
    const int32_t CenterX = FMath::FloorToInt(RecastX / Params.TileWidth);
    const int32_t CenterY = FMath::FloorToInt(RecastZ / Params.TileHeight);
    for (int32_t X = CenterX - Span; X <= CenterX + Span; ++X)
    {
        for (int32_t Y = CenterY - Span; Y <= CenterY + Span; ++Y)
        {
            const float DX = (static_cast<float>(X) + 0.5f) * Params.TileWidth - RecastX;
            const float DY = (static_cast<float>(Y) + 0.5f) * Params.TileHeight - RecastZ;
            const uint64_t Key = TileKey(X, Y);
            if (DX * DX + DY * DY > Reach * Reach || Active.Contains(Key) || TileCache.Changed.Contains(Key))
            {
                continue;
            }
            const FTileLayers* Cached = CachedTile(Key);
            if (!Cached)
            {
                continue;
            }
            if (Cached->Num() != 0 && !HasTileAt(TileCache.DetourNavMesh, Key))
            {
                if (Budget-- <= 0 || !AddCachedTiles(*Cached))
                {
                    continue;
                }
                ++TileCache.TilesRestored;
            }
            ActiveTiles.Add(FTileCoord{ X, Y });
            Active.Add(Key);
            TileCache.KeptActive.Add(Key);
        }
    }
}

// The tile cache can work on this match's navmesh (its generator and dtNavMesh found, the cache's file read).
static bool IsTileCacheRunning()
{
    return !TileCache.bDisabled && TileCache.bRead && TileCache.bParamsKnown && TileCache.DetourNavMesh && TileCache.Generator;
}

static void KeepCachedTilesActive(TSet<uint64_t>& Active)
{
    int32_t Budget = TileCacheAddsPerScan;
    TileCache.Invokers.RemoveAll([](const FWeakObjectPtr& Invoker) { return !Invoker.Get(); });
    for (const FWeakObjectPtr& Invoker : TileCache.Invokers)
    {
        const AActor* Actor = reinterpret_cast<const AActor*>(Invoker.Get());
        KeepCachedTilesActiveAround(Actor ? Actor->GetTransform().GetLocation() : FVector(), Active, Budget);
    }
}

// A new invoker's cached tiles, made active at once: the navigation system's next UpdateInvokers would otherwise find
// them new and rebuild them all (a bot landing).
static void KeepCachedTilesActiveForNewInvoker(const AActor* Invoker)
{
    if (!Invoker || !IsTileCacheRunning())
    {
        return;
    }
    TSet<uint64_t> Active;
    for (const FTileCoord& Coord : ActiveTilesOf(TileCache.Generator))
    {
        Active.Add(TileKey(Coord.X, Coord.Y));
    }
    int32_t Budget = TileCacheAddsPerScan;
    KeepCachedTilesActiveAround(Invoker->GetTransform().GetLocation(), Active, Budget);
}

// Every TileCacheScanIntervalMs: the engine's new tiles in ActiveTiles, the tiles that left it (put back if the
// engine removed them), and the bots' cached tiles kept active.
static void ScanTiles(double Now)
{
    TSet<uint64_t> Active;
    for (const FTileCoord& Coord : ActiveTilesOf(TileCache.Generator))
    {
        const uint64_t Key = TileKey(Coord.X, Coord.Y);
        bool bAlreadyActive = false;
        Active.Add(Key, &bAlreadyActive);
        if (!bAlreadyActive)
        {
            if (!TileCache.LastActive.Contains(Key) && !HasTileAt(TileCache.DetourNavMesh, Key) && !TileCache.WaitingSince.Contains(Key))
            {
                TileCache.WaitingSince.Add(Key, Now);
            }
            InspectTile(Key, true);
        }
    }
    for (const uint64_t Key : TileCache.LastActive)
    {
        if (!Active.Contains(Key))
        {
            TileCache.LeftActive.Add(Key, Now + TileCacheLeftActiveWatchMs);
            TileCache.WaitingSince.Remove(Key);
        }
    }
    for (auto It = TileCache.LeftActive.CreateIterator(); It; ++It)
    {
        const uint64_t Key = It.Key();
        if (Active.Contains(Key))
        {
            It.RemoveCurrent();
            continue;
        }
        InspectTile(Key, false);
        // RemoveTiles took it out (its bot went beyond the removal radius): put back, so the island keeps it.
        const FTileLayers* Cached = CachedTile(Key);
        if (Cached && Cached->Num() != 0 && !HasTileAt(TileCache.DetourNavMesh, Key) && AddCachedTiles(*Cached))
        {
            ++TileCache.TilesRestored;
        }
        if (Now > It.Value())
        {
            It.RemoveCurrent();
        }
    }
    KeepCachedTilesActive(Active);
    TileCache.LastActive = MoveTemp(Active);
}

static void FlushTileCache(bool bNow)
{
    if (TileCache.Unwritten.Num() == 0 || !TileCache.bRead || !TileCache.bParamsKnown || TileCache.Path.IsEmpty()
        || (!bNow && TileCache.Unwritten.Num() < TileCacheWriteBatch && NowMs() - TileCache.LastWrite < TileCacheWriteIntervalMs))
    {
        return;
    }
    const TSharedRef<TArray<FTileRecord>, ESPMode::ThreadSafe> Tiles = MakeShared<TArray<FTileRecord>, ESPMode::ThreadSafe>(MoveTemp(TileCache.Unwritten));
    TileCache.Unwritten.Reset();
    TileCache.LastWrite = NowMs();
    FTileCacheWorker::Enqueue([Path = TileCache.Path, Key = TileCache.Key, Params = TileCache.Params, bFresh = TileCache.bWriteFresh, Tiles]
    {
        WriteTileCache(Path, Key, Params, bFresh, *Tiles);
    });
    TileCache.bWriteFresh = false;
}

// The match is over: its navmesh goes with its world. The tiles stay for the next match.
static void ResetTileCacheForNewMatch()
{
    FlushTileCache(true);
    TileCache.Retired.Reset();
    for (auto& [Data, Tile] : TileCache.InMesh)
    {
        TileCache.Retired.Add(MoveTemp(Tile));
    }
    TileCache.InMesh.Empty();
    TileCache.bDisabled = false;
    TileCache.NavData = nullptr;
    TileCache.DetourNavMesh = nullptr;
    TileCache.Generator = nullptr;
    TileCache.GeneratorOffset = -1;
    TileCache.bParamsKnown = false;
    TileCache.Latest.Empty();
    TileCache.Changed.Empty();
    TileCache.Touched.Empty();
    TileCache.PendingDirtyAreas.Reset();
    TileCache.Seen.Empty();
    TileCache.LastActive.Empty();
    TileCache.LeftActive.Empty();
    TileCache.Invokers.Reset();
    TileCache.PreloadQueue.Reset();
    TileCache.PreloadNext = 0;
    TileCache.bPreloadStarted = false;
    TileCache.bPreloadDone = false;
    TileCache.PreloadAddMs = 0.0;
    TileCache.PreloadFrames = 0;
    TileCache.PreloadAdded = 0;
    TileCache.PreloadFailed = 0;
    TileCache.NextScan = 0.0;
    TileCache.NextSummary = 0.0;
    TileCache.TilesSaved = 0;
    TileCache.TilesRebuilt = 0;
    TileCache.TilesRestored = 0;
    TileCache.KeptActive.Empty();
    TileCache.AddFailures = 0;
    TileCache.WaitingSince.Empty();
    TileCache.EngineWaitMs = 0.0;
    TileCache.EngineWaits = 0;
}

// The match's navmesh has its key: the file is read on the worker (once per process and key).
static void StartTileCache(UWorld* World, ANavigationData* NavData)
{
    ARecastNavMesh* RecastNavMesh = reinterpret_cast<ARecastNavMesh*>(NavData);
    TileCache.NavData = NavData;
    if (!Finder::ResolveRecastNavMeshLive() || !ARecastNavMesh::HasTileSettings())
    {
        TileCache.bDisabled = true;
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: no navmesh cache on this build (addTile %s, tile settings %s); every tile is built"), (Natives::dtNavMesh_addTile != nullptr) ? TEXT("true") : TEXT("false"), ARecastNavMesh::HasTileSettings() ? TEXT("true") : TEXT("false"));
        return;
    }
    FTileCacheKey Key;
    // The build's changelist from its version string (FApp's): the first copy with "-CL-", since from 5.0 the first
    // is the bare branch name ("++Fortnite+Release-5.0").
    Key.Changelist = Packed::Changelist();
    Key.Map = NameOf(reinterpret_cast<UObject*>(World));
    Key.AgentRadius = RecastNavMesh->AgentRadius;
    Key.AgentHeight = RecastNavMesh->AgentHeight;
    Key.TileSizeUU = RecastNavMesh->TileSizeUU;
    Key.CellSize = RecastNavMesh->CellSize;
    Key.CellHeight = RecastNavMesh->CellHeight;
    if (Key.Changelist == 0)
    {
        TileCache.bDisabled = true;
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the build's changelist isn't known, so no navmesh cache; every tile is built"));
        return;
    }
    if (TileCache.bHasKey && TileCache.Key == Key)
    {
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: navmesh cache %s has %d tiles in memory"), *TileCache.Path, TileCache.Base.Num());
        return;
    }
    TileCache.Key = Key;
    TileCache.bHasKey = true;
    TileCache.Path = TileCachePath(Key);
    TileCache.bRead = false;
    TileCache.bFileParamsKnown = false;
    TileCache.bWriteFresh = true;
    TileCache.Base.Empty();
    TileCache.Unwritten.Reset();
    if (TileCache.Path.IsEmpty())
    {
        TileCache.bDisabled = true;
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: Core.dll's folder isn't known, so no navmesh cache"));
        return;
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: navmesh cache %s (CL %u, %s, agent radius %.0f height %.0f, tile %.0f, cell %.1f x %.1f), reading it"), *TileCache.Path, Key.Changelist, *Key.Map,
        Key.AgentRadius, Key.AgentHeight, Key.TileSizeUU, Key.CellSize, Key.CellHeight);
    const TSharedRef<FTileCacheRead, ESPMode::ThreadSafe> Read = MakeShared<FTileCacheRead, ESPMode::ThreadSafe>();
    TileCache.PendingRead = Read;
    FTileCacheWorker::Enqueue([Path = TileCache.Path, Key, Read]
    {
        ReadTileCache(Path, Key, *Read);
        Read->bDone.Store(true);
    });
}

// The worker's read, taken in on the game thread.
static void TakeTileCacheRead()
{
    if (!TileCache.PendingRead || !TileCache.PendingRead->bDone.Load())
    {
        return;
    }
    const TSharedPtr<FTileCacheRead, ESPMode::ThreadSafe> Read = MoveTemp(TileCache.PendingRead);
    TileCache.bRead = true;
    if (!Read->bFound)
    {
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: no navmesh cache yet: this match's tiles are built and saved"));
        return;
    }
    if (!Read->bMatches)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the navmesh cache is ignored and started over: %s"), *Read->Problem);
        return;
    }
    TileCache.bWriteFresh = false;
    TileCache.bFileParamsKnown = true;
    TileCache.FileParams = Read->Params;
    for (FTileRecord& Tile : Read->Tiles)
    {
        if (!TileCache.Base.Contains(Tile.Key))
        {
            TileCache.Base.Add(Tile.Key, MoveTemp(Tile.Value));
        }
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: navmesh cache read: %d tiles (%llu layers, %.1f MB) in %.0f ms on a worker thread%s"), TileCache.Base.Num(), Read->Layers,
        static_cast<double>(Read->Bytes) / (1024.0 * 1024.0), Read->Ms, Read->DroppedBytes ? *FString::Printf(L"; %lld bytes after the last whole tile were cut off", static_cast<int64_t>(Read->DroppedBytes)) : L"");
}

// The generator, found from the navmesh: ANavigationData's native pointer whose FRecastNavMeshGenerator's DestNavMesh is
// this navmesh (NavDataGenerator, a TSharedPtr; 3.1 +0x3B0, which ARecastNavMesh::UpdateActiveTiles reads).
static ptrdiff_t FindGeneratorOffset(ANavigationData* NavData)
{
    const uint8_t* Base = reinterpret_cast<const uint8_t*>(NavData);
    for (ptrdiff_t Offset = 0x318; Offset < 0x5C8; Offset += sizeof(void*))
    {
        const uint8_t* Candidate = *reinterpret_cast<const uint8_t* const*>(Base + Offset);
        if (Candidate && Finder::IsReadable(Candidate + Natives::FRecastNavMeshGenerator_DestNavMesh, sizeof(void*))
            && *reinterpret_cast<ANavigationData* const*>(Candidate + Natives::FRecastNavMeshGenerator_DestNavMesh) == NavData
            && Finder::IsReadable(Candidate + Natives::FRecastNavMeshGenerator_ActiveTiles, sizeof(TArray<FTileCoord>)))
        {
            return Offset;
        }
    }
    return -1;
}

// Each frame once the navmesh is registered.
static void TickTileCache(ARecastNavMesh* RecastNavMesh)
{
    if (TileCache.bDisabled || !RecastNavMesh)
    {
        return;
    }
    TakeTileCacheRead();
    uint8_t* DetourNavMesh = static_cast<uint8_t*>(RecastNavMesh->GetRecastMesh());
    // The generator is read through its pointer in the navmesh each frame (it can be made again, as the dtNavMesh).
    uint8_t* Generator = TileCache.GeneratorOffset > 0 ? *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(TileCache.NavData) + TileCache.GeneratorOffset) : nullptr;
    if (!Generator || *reinterpret_cast<ANavigationData* const*>(Generator + Natives::FRecastNavMeshGenerator_DestNavMesh) != TileCache.NavData)
    {
        TileCache.GeneratorOffset = FindGeneratorOffset(TileCache.NavData);
        Generator = TileCache.GeneratorOffset > 0 ? *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(TileCache.NavData) + TileCache.GeneratorOffset) : nullptr;
    }
    TileCache.Generator = Generator;
    if (!DetourNavMesh || !TileCache.Generator)
    {
        return;
    }
    if (DetourNavMesh != TileCache.DetourNavMesh)
    {
        // A new dtNavMesh (the generator made it again): none of Core's tiles are in it.
        if (TileCache.DetourNavMesh)
        {
            UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the navmesh's dtNavMesh was made again; the cached tiles are added again"));
        }
        for (auto& [Data, Tile] : TileCache.InMesh)
        {
            TileCache.Retired.Add(MoveTemp(Tile));
        }
        TileCache.InMesh.Empty();
        TileCache.Seen.Empty();
        TileCache.LastActive.Empty();
        TileCache.LeftActive.Empty();
        TileCache.WaitingSince.Empty();
        TileCache.bPreloadStarted = false;
        TileCache.bPreloadDone = false;
        TileCache.DetourNavMesh = DetourNavMesh;
        FTileCacheParams Params;
        FMemory::Memcpy(Params.Orig, DetourNavMesh + Detour::NavMeshOrig, sizeof(Params.Orig));
        Params.TileWidth = *reinterpret_cast<const float*>(DetourNavMesh + Detour::NavMeshTileWidth);
        Params.TileHeight = *reinterpret_cast<const float*>(DetourNavMesh + Detour::NavMeshTileHeight);
        // The generator's tile is a whole number of cells: FRecastNavMeshGenerator::Init sets the config's tileSize to
        // TruncToInt(TileSizeUU / CellSize), and the dtNavMesh's tile width is tileSize * cs (3.5.1's FortNavMesh:
        // 60 cells of 17, 1020, for a TileSizeUU of 1024; earlier builds' cells divide 1024).
        const float TileSizeUU = static_cast<float>(RecastNavMesh->TileSizeUU);
        const float CellSize = static_cast<float>(RecastNavMesh->CellSize);
        const float GeneratorTileSize = CellSize > 0.0f ? FMath::TruncToFloat(TileSizeUU / CellSize) * CellSize : TileSizeUU;
        if (FMath::Abs(Params.TileWidth - GeneratorTileSize) > 1.0f || FMath::Abs(Params.TileHeight - Params.TileWidth) > 1.0f)
        {
            // Not the dtNavMesh layout Core reads.
            TileCache.bDisabled = true;
            UE_LOG(LogAthenaNavMesh, Error, TEXT("Battle Royale navigation: the dtNavMesh's tile size %.0f x %.0f isn't the navmesh's %.0f (%.0f in %.1f cells): no navmesh cache"),
                Params.TileWidth, Params.TileHeight, GeneratorTileSize, TileSizeUU, CellSize);
            return;
        }
        TileCache.Params = Params;
        TileCache.bParamsKnown = true;
        for (const FBox& Area : TileCache.PendingDirtyAreas)
        {
            MarkDirtyTiles(Area);
        }
        TileCache.PendingDirtyAreas.Reset();
    }
    if (!TileCache.bRead)
    {
        return;
    }
    if (TileCache.bFileParamsKnown && !(TileCache.FileParams == TileCache.Params))
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the navmesh cache's origin (%.0f, %.0f, %.0f) and tiles %.0f aren't this navmesh's (%.0f, %.0f, %.0f) and %.0f: ignored and started over"),
            TileCache.FileParams.Orig[0], TileCache.FileParams.Orig[1], TileCache.FileParams.Orig[2], TileCache.FileParams.TileWidth, TileCache.Params.Orig[0], TileCache.Params.Orig[1], TileCache.Params.Orig[2], TileCache.Params.TileWidth);
        TileCache.bFileParamsKnown = false;
        TileCache.Base.Empty();
        TileCache.Unwritten.Reset();
        TileCache.bWriteFresh = true;
    }
    const double Now = NowMs();

    // Match start: every cached tile into the navmesh, a few hundred a frame.
    if (!TileCache.bPreloadStarted)
    {
        TileCache.bPreloadStarted = true;
        TileCache.PreloadStarted = Now;
        TileCache.PreloadQueue.Reset();
        TileCache.PreloadQueue.Reserve(TileCache.Base.Num());
        for (const TPair<uint64_t, FTileLayers>& Tile : TileCache.Base)
        {
            TileCache.PreloadQueue.Add(Tile.Key);
        }
        TileCache.PreloadNext = 0;
    }
    if (!TileCache.bPreloadDone)
    {
        const double Started = NowMs();
        ++TileCache.PreloadFrames;
        for (int32_t Added = 0; Added < TileCachePreloadPerFrame && TileCache.PreloadNext < TileCache.PreloadQueue.Num(); ++TileCache.PreloadNext)
        {
            const uint64_t Key = TileCache.PreloadQueue[TileCache.PreloadNext];
            const FTileLayers* Cached = CachedTile(Key);
            if (!Cached || Cached->Num() == 0 || HasTileAt(DetourNavMesh, Key))
            {
                continue;
            }
            ++Added;
            if (AddCachedTiles(*Cached))
            {
                ++TileCache.PreloadAdded;
            }
            else
            {
                ++TileCache.PreloadFailed;
            }
        }
        TileCache.PreloadAddMs += NowMs() - Started;
        if (TileCache.PreloadNext >= TileCache.PreloadQueue.Num())
        {
            TileCache.bPreloadDone = true;
            TileCache.PreloadQueue.Empty();
            UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %d cached tiles loaded in %.0f ms (%.0f ms adding, over %d frames)%s"), TileCache.PreloadAdded, Now - TileCache.PreloadStarted, TileCache.PreloadAddMs,
                TileCache.PreloadFrames, TileCache.PreloadFailed ? *FString::Printf(L", %lld refused", static_cast<int64_t>(TileCache.PreloadFailed)) : L"");
        }
    }

    if (Now >= TileCache.NextScan)
    {
        TileCache.NextScan = Now + TileCacheScanIntervalMs;
        ScanTiles(Now);
    }
    FlushTileCache(false);
    if (Now >= TileCache.NextSummary)
    {
        if (TileCache.NextSummary > 0.0 && (TileCache.TilesSaved || TileCache.TilesRebuilt || TileCache.TilesRestored))
        {
            // The time saved: each cached tile kept active was in the navmesh as its bot came near, where an
            // engine-built tile arrives this long after it becomes active (measured this match, to Core's next look).
            const double EngineWait = TileCache.EngineWaits ? TileCache.EngineWaitMs / TileCache.EngineWaits : 0.0;
            UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: navmesh cache this match: %d new tiles saved (%d cached), %d built again, %d cached tiles put back, %d kept active ahead of the bots%s; ")
                TEXT("the engine's tiles came %.0f ms after they became active (%d measured), the %d kept active were there at once"), TileCache.TilesSaved, TileCache.Base.Num(), TileCache.TilesRebuilt,
                TileCache.TilesRestored, TileCache.KeptActive.Num(), TileCache.AddFailures ? *FString::Printf(L", %lld refused", static_cast<int64_t>(TileCache.AddFailures)) : L"", EngineWait, TileCache.EngineWaits,
                TileCache.KeptActive.Num());
        }
        TileCache.NextSummary = Now + TileCacheSummaryIntervalMs;
    }
}

bool UAthenaNavSystem::IsInitialized()
{
    return bInitialized;
}

void UAthenaNavSystem::ResetForNewMatch()
{
    bInitialized = false;
    bReady = false;
    bTried = false;
    bLevelNavData = false;
    NavDataPtr = FWeakObjectPtr();
    ResetTileCacheForNewMatch();
}

bool UAthenaNavSystem::InitializeForBots(UWorld* World, const FBox& BotGoalBounds)
{
#if WITH_SERVER_CODE
    if (bTried)
    {
        return bInitialized;
    }
    bTried = true;
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!NavSys && World && BotGoalBounds.IsValid)
    {
        NavSys = CreateNavigationSystem(World);
    }
    if (!NavSys || !BotGoalBounds.IsValid || !UNavigationSystem::StaticFunction_RegisterNavigationInvoker())
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the world has no navigation system (%s), the bots steer without a navmesh"), *NameOf(reinterpret_cast<UObject*>(NavSys)));
        return false;
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s has %d nav data (main %s), %d agents, invokers only %s, auto create %s, gathering %d, build lock 0x%X"), *NameOf(reinterpret_cast<UObject*>(NavSys)),
        static_cast<TArray<ANavigationData*>&>(NavSys->NavDataSet).Num(), *NameOf(reinterpret_cast<UObject*>(static_cast<ANavigationData*>(NavSys->MainNavData))), NavSys->SupportedAgents.Num(),
        NavSys->bGenerateNavigationOnlyAroundNavigationInvokers ? TEXT("true") : TEXT("false"), NavSys->bAutoCreateNavigationData ? TEXT("true") : TEXT("false"), static_cast<int32_t>(NavSys->DataGatheringMode), static_cast<int32_t>(NavSys->NavBuildingLockFlags));

    const int32_t AgentIndex = PickPlayerAgent(NavSys);
    if (AgentIndex < 0)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: no recast navmesh agent, the bots steer without a navmesh"));
        return false;
    }
    FNavDataConfig& Agent = NavSys->SupportedAgents[AgentIndex];
    UClass* DataClass = Agent.GetNavDataClass();

    // The island the navmesh may be built over: what the bots go to, with an invoker's reach around it (its generation
    // radius and one of the agent's navmesh tiles, as the tile cache's Reach), so a bot at its edge still gets its tiles.
    // Below and above, Core's room for the ground under the loot and the bots' builds: no navigation value of the
    // build's covers those. Before the tile size was read the margin was 5000 (1000 uu tiles), kept where it isn't
    // reflected.
    float TileSize = 1000.0f;
    const ARecastNavMesh* DefaultNavMesh = DataClass && ARecastNavMesh::HasTileSettings() ? reinterpret_cast<const ARecastNavMesh*>(DataClass->GetDefaultObject()) : nullptr;
    if (DefaultNavMesh && DefaultNavMesh->TileSizeUU > 1.0f)
    {
        TileSize = DefaultNavMesh->TileSizeUU;
    }
    const float Margin = InvokerGenerationRadius + TileSize;
    FBox IslandBounds = BotGoalBounds;
    IslandBounds.Min = IslandBounds.Min - FVector(Margin, Margin, 3000.0f);
    IslandBounds.Max = IslandBounds.Max + FVector(Margin, Margin, 6000.0f);
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: the island's margin is %.0f (%s's tiles of %.0f around the invokers' %.0f)"), Margin, *NameOf(DataClass), TileSize, InvokerGenerationRadius);

    // 6.20's Fortnitemares (the Deimos playlists): their additional level, Deimos_Gameplay, brings the island's navmesh
    // built for this agent (AthenaNavMesh-Fiend, 51,211 tiles in the CL's Core-ServerAssets pak; the PC cook's copy of the
    // level has the actor without them), and the game sets the world's navigation up for it: no invokers, auto-created
    // data (the playlist's match starts "invokers only false, auto create true"; Battle Royale's own starts invokers only,
    // with no nav data). The Cube Monsters walk on it, and their fragments' queries project onto it (Deimos_EQS_RiftSlots,
    // a fragment's spawn slots; Deimos_EQS_RiftDrop, where a dynamic fragment lands). The invoker-only generation below
    // would drop its built tiles away from the bots (a match measured 35 of the 35 fragments on it as the first bot
    // spawned, none 30 s later), so the bots path on that navmesh, as it is: no navmesh of Core's, no tile cache.
    int32_t LevelTiles = 0;
    ANavigationData* AgentNavData = nullptr;
    if (ANavigationData* LevelNavData = FindBuiltNavData(NavSys, Agent, IslandBounds, LevelTiles, AgentNavData))
    {
        NavDataPtr = FWeakObjectPtr(reinterpret_cast<UObject*>(LevelNavData));
        bLevelNavData = true;
        bInitialized = true;
        bReady = true;
        TileCache.bDisabled = true;
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: the match's levels brought %s built for agent %d (%d tiles, runtime generation %d), the bots path on it"), *NameOf(reinterpret_cast<UObject*>(LevelNavData)),
            AgentIndex, LevelTiles, ANavigationData::HasRuntimeGeneration() ? static_cast<int32_t>(LevelNavData->RuntimeGeneration) : -1);
        return true;
    }

    // 10.10 to 10.40: Athena_Nav_Mall's AthenaNavMesh-Deimos is registered for the agent already (one of the player's
    // size, radius 34 height 110). It is the game's own, made for the Retail Row rift zone's Fiends inside the level's
    // bounds volume and octree inclusion bounds (UAthenaNavSystem::OnMatchStateSet, 10.40 0x1037B90, readies its
    // generator as the match goes InProgress), and a navmesh of Core's for the same agent is refused
    // (UNavigationSystemV1::RegisterNavData: RegistrationFailed_AgentAlreadySupported). Core's set-up below takes
    // that navmesh from under the Fiends: for the bounds volume over the island, FRecastNavMeshGenerator::
    // OnNavigationBoundsChanged (10.40 0x3741040, the generator's slot 5) drops a dynamic navmesh's dtNavMesh when the
    // bounds need another tile count (SetRecastMesh(nullptr), unless bFixedTilePoolSize) and marks every bound dirty,
    // the whole island then; a RebuildAll does the same. On a 10.40 server whose log has that set-up 0.2 s before the
    // encounter's first Fiend, the Fiends fought but never walked (PongooDev/CoreV2#1181). So the navigation stays as
    // the game set it up, as with a level's island navmesh above: the bots path on that navmesh where it is built and
    // steer without one elsewhere. Epic's 10.x server bots aren't Core's.
    if (AgentNavData)
    {
        NavDataPtr = FWeakObjectPtr(reinterpret_cast<UObject*>(AgentNavData));
        bLevelNavData = true;
        bInitialized = true;
        bReady = true;
        TileCache.bDisabled = true;
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s is agent %d's registered navmesh, the game's own (%s, runtime generation %d): left as it is, the bots path on it where it is built"),
            *NameOf(reinterpret_cast<UObject*>(AgentNavData)), AgentIndex, LevelTiles >= 0 ? *FString::Printf(L"%d tiles", LevelTiles) : L"tiles not counted",
            ANavigationData::HasRuntimeGeneration() ? static_cast<int32_t>(AgentNavData->RuntimeGeneration) : -1);
        return true;
    }

    // 8.30's UAthenaNavSystemConfig: bUseNavigationInvokers and bLazyOctree. Set before any navmesh makes its generator
    // (FRecastNavMeshGenerator reads the invoker flag when it is made), and no other agent's data is spawned by itself.
    NavSys->bGenerateNavigationOnlyAroundNavigationInvokers = true;
    NavSys->bAutoCreateNavigationData = false;
    NavSys->DataGatheringMode = GatheringLazy;

    const double Started = NowMs();
    ANavMeshBoundsVolume* Volume = SpawnIslandBounds(World, IslandBounds);
    FVector Origin;
    FVector Extent;
    if (Volume)
    {
        Volume->GetActorBounds(false, Origin, Extent);
        const FVector Scale = Volume->GetActorScale3D();
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: island (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f); bounds volume at (%.0f, %.0f, %.0f), extent (%.0f, %.0f, %.0f), scale (%.0f, %.0f, %.0f)"),
            IslandBounds.Min.X, IslandBounds.Min.Y, IslandBounds.Min.Z, IslandBounds.Max.X, IslandBounds.Max.Y, IslandBounds.Max.Z, Origin.X, Origin.Y, Origin.Z, Extent.X, Extent.Y, Extent.Z, Scale.X, Scale.Y, Scale.Z);
        NavSys->OnNavigationBoundsUpdated(Volume);
    }
    if (!Volume || Extent.X < 1000.0f || Extent.Y < 1000.0f)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the island's bounds volume has no size, the bots steer without a navmesh"));
        return false;
    }

    // The navmesh, as AFortNavigationGraph::FindOrSpawn spawns the Zone's graph: the agent's class and config, made
    // dynamic (the runtime tiles need a generator), then registered.
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.ObjectFlags = SpawnInfo.ObjectFlags | RF_Transient;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ANavigationData* NavData = World->SpawnActor<ANavigationData>(DataClass, SpawnInfo);
    if (!NavData)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: couldn't spawn %s"), *NameOf(DataClass));
        return false;
    }
    FNavDataConfig::StaticStruct()->CopyScriptStruct(&NavData->NavDataConfig, &Agent);
    if (ANavigationData::HasRuntimeGeneration())
    {
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s runtime generation %d -> dynamic"), *NameOf(NavData), static_cast<int32_t>(NavData->RuntimeGeneration));
        NavData->RuntimeGeneration = RuntimeDynamic;
    }
    UseTileGenerationSettings(NavData, MaxTileGenerationJobs);
    NavSys->RequestRegistration(NavData, true);
    NavDataPtr = FWeakObjectPtr(reinterpret_cast<UObject*>(NavData));
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s for agent %d over the island, registering (%.0f ms)"), *NameOf(NavData), AgentIndex, NowMs() - Started);
    bInitialized = true;
    return true;
#else
    return false;
#endif
}

void UAthenaNavSystem::Tick(UWorld* World)
{
#if WITH_SERVER_CODE
    // The registration runs on the game thread's next task pass (RequestRegistration queues ProcessRegistrationCandidates).
    // Once the navmesh is registered (and so needs the octree: RequiresNavOctree), the octree (the geometry the tiles are
    // built from, gathered lazily) is populated, and the initial lock released: its RebuildAll only marks the active
    // tiles, which are the invokers'.
    if (!bInitialized)
    {
        return;
    }
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    ANavigationData* NavData = GetNavData(World);
    if (!NavSys || !NavData)
    {
        return;
    }
    if (bReady)
    {
        TickTileCache(reinterpret_cast<ARecastNavMesh*>(NavData));
        return;
    }
    bReady = true;
    NavSys->SetNavigationOctreeLock(false);
    const double OctreeStarted = NowMs();
    NavSys->ConditionalPopulateNavOctree();
    const double OctreeMs = NowMs() - OctreeStarted;
    const double LockStarted = NowMs();
    // The release rebuilds the navigation data when it is what unlocks the building (UNavigationSystem::
    // RemoveNavigationBuildLock). The game's own UAthenaNavSystem can get there first: on 6.02 (CL-4461277) its world
    // bring-up (0xAD7090: the pending bounds, OnWorldInitDone, ReleaseInitialBuildingLock, the octree) runs between
    // the navmesh's spawn and here, and its ReleaseInitialBuildingLock (0xADEC50, the navigation system's slot 0x58;
    // the same override is in 4.2 to 6.01) only clears the lock unless a flag no code left in the build sets is on. So
    // the lock was open already, and nothing rebuilt the navmesh. From 6.00 that matters: the generator's RebuildAll
    // (6.02 0x2C00C70) is the only code that gives it its origin (from the navmesh's NavMeshOriginOffset; its
    // constructor, 0x2BC2540, leaves RcNavMeshOrigin as the heap had it), and the dtNavMesh the first dirty tiles then
    // made took whatever was there: (0, 0, 1.5e28) one match, harmless denormals the next. The rebuild the release
    // left out runs here, the navigation system's own.
    const bool bWasLocked = NavSys->IsNavigationBuildingLocked();
    NavSys->ReleaseInitialBuildingLock();
    const bool bRebuildLeftOut = !bWasLocked && ARecastNavMesh::HasNavMeshOriginOffset();
    if (bRebuildLeftOut)
    {
        NavSys->RebuildAll();
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s registered (main %s); octree %.0f ms, lock release %.0f ms%s, build lock 0x%X"), *NameOf(NavData),
        *NameOf(reinterpret_cast<UObject*>(static_cast<ANavigationData*>(NavSys->MainNavData))), OctreeMs, NowMs() - LockStarted,
        bRebuildLeftOut ? L" (already released by the game without a rebuild: rebuilt now)" : L"", static_cast<int32_t>(NavSys->NavBuildingLockFlags));
    // Registered, so its generator and dtNavMesh exist and its settings are the ones its tiles are built with.
    StartTileCache(World, NavData);
    if (bRebuildLeftOut)
    {
        // The dtNavMesh's origin in Recast's axes (-X, Z, -Y of NavMeshOriginOffset), where Core reads dtNavMesh.
        const FVector OriginOffset = reinterpret_cast<ARecastNavMesh*>(NavData)->NavMeshOriginOffset;
        const uint8_t* DetourNavMesh = static_cast<const uint8_t*>(reinterpret_cast<ARecastNavMesh*>(NavData)->GetRecastMesh());
        float Origin[3] = {};
        if (DetourNavMesh)
        {
            FMemory::Memcpy(Origin, DetourNavMesh + Detour::NavMeshOrig, sizeof(Origin));
        }
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s's origin offset is (%g, %g, %g)%s"), *NameOf(NavData), OriginOffset.X, OriginOffset.Y, OriginOffset.Z,
            DetourNavMesh ? *FString::Printf(L", its dtNavMesh's origin (%g, %g, %g)", Origin[0], Origin[1], Origin[2]) : L"; no dtNavMesh to read");
    }
#endif
}

ANavigationData* UAthenaNavSystem::GetNavData(UWorld* World)
{
    ANavigationData* NavData = static_cast<ANavigationData*>(NavDataPtr.Get());
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!NavData || !NavSys)
    {
        return nullptr;
    }
    TArray<ANavigationData*>& Registered = NavSys->NavDataSet;
    for (ANavigationData* Data : Registered)
    {
        if (Data == NavData)
        {
            return NavData;
        }
    }
    return nullptr;
}

void UAthenaNavSystem::RegisterNavigationInvoker(AActor* Invoker)
{
    // A navmesh the match's levels brought is built over the island already: no generation around anyone.
    UWorld* World = Invoker && bInitialized && !bLevelNavData ? Invoker->GetWorld() : nullptr;
    if (UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr)
    {
        NavSys->RegisterNavigationInvoker(Invoker, InvokerGenerationRadius, InvokerRemovalRadius);
        TileCache.Invokers.Emplace(reinterpret_cast<UObject*>(Invoker));
        KeepCachedTilesActiveForNewInvoker(Invoker);
    }
}

void UAthenaNavSystem::AddDirtyArea(const AActor* Actor)
{
    // Before the navmesh exists too (the warmup's structures), up to a bound (modes without bots never take them).
    if (!Actor || TileCache.bDisabled || (!TileCache.bParamsKnown && TileCache.PendingDirtyAreas.Num() >= 4096))
    {
        return;
    }
    FVector Origin;
    FVector Extent;
    Actor->GetActorBounds(false, Origin, Extent);
    // The agent's radius around it too: the navmesh keeps that far from geometry.
    const FVector Margin(TileCache.Key.AgentRadius, TileCache.Key.AgentRadius, 0.0f);
    const FBox Area(Origin - Extent - Margin, Origin + Extent + Margin);
    if (TileCache.bParamsKnown)
    {
        MarkDirtyTiles(Area);
    }
    else
    {
        TileCache.PendingDirtyAreas.Add(Area);
    }
}

bool UAthenaNavSystem::ProjectPointToNavigation(UWorld* World, const FVector& Point, FVector& OutLocation, const FVector& Extent)
{
    ANavigationData* NavData = GetNavData(World);
    if (!NavData)
    {
        return false;
    }
    if (UNavigationSystem::K2_ProjectPointToNavigation(reinterpret_cast<UObject*>(World), Point, OutLocation, NavData, Extent))
    {
        return true;
    }
    if (UNavigationSystem::FindStaticFunction_K2_ProjectPointToNavigation())
    {
        return false;
    }
    // Before 1.10 (UE 4.16 to 4.18) there is no K2_ProjectPointToNavigation yet: UE 4.19 added it beside the older
    // ProjectPointToNavigation, the only one 1.1 to 1.9.1 reflect (1.7.2 0x2A57150). That one returns the projected point,
    // or the point it was given when there is no navigation within the extent, so a found point can't be told from a miss
    // when the point already lies on the navmesh. It is asked for the point one unit higher: a projection always puts that
    // back down on the navmesh, and an answer equal to it is a miss.
    if (UNavigationSystem::FindStaticFunction_ProjectPointToNavigation())
    {
        const FVector Lifted(Point.X, Point.Y, Point.Z + 1.0f);
        const FVector Projected = UNavigationSystem::ProjectPointToNavigation(reinterpret_cast<UObject*>(World), Lifted, NavData, Extent);
        if (Projected.X == Lifted.X && Projected.Y == Lifted.Y && Projected.Z == Lifted.Z)
        {
            return false;
        }
        OutLocation = Projected;
        return true;
    }
    // A build that reflects neither (none is known): the point is taken as it is, so a bot's path search still answers
    // and one off the navmesh steers back from what it says.
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("BOTS: this build reflects neither K2_ProjectPointToNavigation nor ProjectPointToNavigation, so a point is taken as it is"));
    }
    OutLocation = Point;
    return true;
}

bool UAthenaNavSystem::ProjectPointToNavigation(UWorld* World, const FVector& Point, FVector& OutLocation)
{
    ANavigationData* NavData = GetNavData(World);
    if (!NavData)
    {
        return false;
    }
    // The navmesh's NavDataConfig.DefaultQueryExtent, what INVALID_NAVEXTENT stands for (ANavigationData::
    // GetModifiedQueryExtent) and what FPImplRecastNavMesh::FindPath projects a path's ends with. A build that doesn't
    // reflect it, or a config without one, keeps Core's former 100 x 100 x 250.
    FVector Extent = NavData->GetDefaultQueryExtent();
    const bool bReflected = Extent.X > 0.0f && Extent.Y > 0.0f && Extent.Z > 0.0f;
    if (!bReflected)
    {
        Extent = FVector(100.0f, 100.0f, 250.0f);
    }
    if (QueryExtentLoggedFor.Get() != reinterpret_cast<UObject*>(NavData))
    {
        QueryExtentLoggedFor = FWeakObjectPtr(reinterpret_cast<UObject*>(NavData));
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s's default query extent is (%.0f, %.0f, %.0f)%s"), *NameOf(reinterpret_cast<UObject*>(NavData)), Extent.X, Extent.Y, Extent.Z,
            bReflected ? L"" : L" (Core's: the build reflects none)");
    }
    return ProjectPointToNavigation(World, Point, OutLocation, Extent);
}

bool UAthenaNavSystem::IsOnNavMesh(UWorld* World, const FVector& Location)
{
    FVector Projected;
    return ProjectPointToNavigation(World, Location, Projected);
}

// 11.00 CL-9603448's Creative playlist streams CP_Island_GroupMaster, whose AthenaNavSystemConfigOverride (policy Override:
// bUseNavigationInvokers, bSupportRuntimeNavmeshDisabling off, bAutoSpawnMissingNavData off, bSpawnNavDataInNavBoundsLevel,
// a NavMeshBoundsVolume) gives the world a new UAthenaNavSystem. The old one's navigation data doesn't come with it, and
// unlike 10.40, whose Athena_Nav_Mall placed an AthenaNavMesh-Deimos for the islands' invokers (CreativeVolumeNavInvoker)
// to build on, 11.00's maps place only Apollo_Nav_Gameplay's AthenaNavMesh-Phoebe. The owner's 11.00 Creative server
// (Server_log_23412) had no navigation data at all, so the creatures never found a path and only hit players next to them.
// Epic's 11.00 server data for this wasn't found (no Creative nav level in the client or server-assets paks); best guess:
// the agents' navigation data is spawned the engine's way, UNavigationSystemV1::SpawnMissingNavigationData (the
// dynamically generated classes only, in the bounds volume's level) and registered, which the island invokers then build
// tiles around. Only for an invoker-only UAthenaNavSystem of 11.00's shape (bSupportRuntimeNavmeshDisabling exists) that
// has no navigation data, so Battle Royale's Phoebe navmesh and 10.40's Creative stay as they are.
void UAthenaNavSystem::SpawnMissingInvokerNavigationData(UWorld* World)
{
#if WITH_SERVER_CODE
    static UClass* const AthenaNavSystemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystem");
    static const bool bElevenShape = AthenaNavSystemClass && AthenaNavSystemClass->FindPropertyByName(FName(L"bSupportRuntimeNavmeshDisabling", FNAME_Find));
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!bElevenShape || !NavSys || !reinterpret_cast<UObject*>(NavSys)->IsA(AthenaNavSystemClass) || !UNavigationSystem::CanSpawnMissingNavigationData())
    {
        return;
    }
    const TArray<ANavigationData*>& NavDataSet = NavSys->NavDataSet;
    if (NavDataSet.Num() > 0 || !NavSys->bGenerateNavigationOnlyAroundNavigationInvokers)
    {
        return;
    }
    NavSys->SpawnMissingNavigationData();
    NavSys->ProcessRegistrationCandidates();
    FString Names;
    for (ANavigationData* NavData : NavDataSet)
    {
        Names += FString::Printf(L"%s%s%s", Names.IsEmpty() ? L"" : L", ", *NameOf(reinterpret_cast<UObject*>(NavData)),
            NavData && ANavigationData::HasRuntimeGeneration() ? *FString::Printf(L" (runtime generation %d)", static_cast<int32_t>(NavData->RuntimeGeneration)) : L"");
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Creative navigation: %s had no navigation data; SpawnMissingNavigationData gave %d for %d agents (%s), main %s, build lock 0x%X"), *NameOf(reinterpret_cast<UObject*>(NavSys)),
        NavDataSet.Num(), NavSys->SupportedAgents.Num(), *Names, *NameOf(reinterpret_cast<UObject*>(NavSys->GetDefaultNavDataInstance())), static_cast<int32_t>(NavSys->NavBuildingLockFlags));
#endif
}

// 13.00 (CL-13649278) ships no navigation data for the island. 11.00's Apollo_Nav_Gameplay placed AthenaNavMesh-Phoebe (still
// registered in CL-12905909's matches, runtime generation 2); 13.00's places only the NavMeshBoundsVolume and an
// AthenaNavSystemConfigOverride (Append) whose UAthenaNavSystemConfig has DefaultAgentName Phoebe, bAutoSpawnMissingNavData off,
// bSpawnNavDataInNavBoundsLevel and bUseNavDataSetVariants, NavDataSetVariants naming Apollo_Nav_Gameplay_WaterLevel_0..7 by
// OceanFloodLevel. All eight are in the client paks with nothing but foliage: each flood level's navmesh was most likely in
// Epic's server cook, and no code that streams a variant was found in the client (Configure, 0x1B163D0, copies NavDataSetVariants
// to +0x1818). Best guess for the absent data: the engine's own UNavigationSystemV1::SpawnMissingNavigationData for the system's
// supported agents (Phoebe, the AthenaNavMesh class and the agent's settings from DefaultEngine.ini, RuntimeGeneration Dynamic,
// spawned in the bounds volume's level). It becomes the system's MainNavData, which is what the bots' evaluators get whatever
// their pawn's agent (FortAthenaAIBotEvaluator.cpp:290's GetNavDataForProps, 0x4E784F0, falls back to it; null logged a failed
// condition each time).
//
// Epic's server had the island built (330000 x 320000 uu, about 100,000 tiles of 1024); Core has its tiles built in the match
// (StartIslandTiles). Where those can't be asked for, each of Epic's bots (player bots and henchmen) is a navigation invoker
// (RegisterPlayerBotNavigationInvoker), and a move further than its tiles fails: UFortAthenaBTTask_BotMoveTo is the engine's
// MoveTo, which needs a goal on the navmesh. The tile jobs gather on the game thread as UseTileGenerationSettings explains.
//
// The client's AAthenaNavMesh has empty bodies where 21.40's PDB has its RebuildAll and UpdateActiveTiles overrides (3 bytes there
// too: server code), and in the slot UpdateActiveTiles hands removed tiles to (13.00 slots 0xD3, 0xF4, 0xF5, all 0x902840). With
// them empty the generator never gets its dtNavMesh nor any tile. Epic's bodies aren't known; its parent's (ARecastNavMesh, the
// ones AFortNavMesh keeps) go back in, only once the navigation data above has to be generated.
static bool RestoreAthenaNavMeshGeneration()
{
    static bool bTried = false;
    static bool bRestored = false;
    if (bTried)
    {
        return bRestored;
    }
    bTried = true;
    UClass* const AthenaNavMeshClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavMesh");
    UClass* const RecastClass = ARecastNavMesh::StaticClass();
    if (!AthenaNavMeshClass || !RecastClass || !AthenaNavMeshClass->IsChildOf(RecastClass))
    {
        return false;
    }
    void** const AthenaVTable = *reinterpret_cast<void***>(AthenaNavMeshClass->GetDefaultObject());
    void** const RecastVTable = *reinterpret_cast<void***>(RecastClass->GetDefaultObject());
    const TPair<const wchar_t*, int32_t> Stripped[] = {
        { L"AAthenaNavMesh::RebuildAll", Natives::ANavigationData_RebuildAllIndex },
        { L"AAthenaNavMesh::UpdateActiveTiles", Natives::ARecastNavMesh_UpdateActiveTilesIndex },
        { L"AAthenaNavMesh::RemoveTiles", Natives::ARecastNavMesh_RemoveTilesIndex },
    };
    for (const TPair<const wchar_t*, int32_t>& Function : Stripped)
    {
        if (Function.Value < 0 || Finder::IsStubFunction(reinterpret_cast<uintptr_t>(RecastVTable[Function.Value])))
        {
            return false;
        }
    }
    bRestored = true;
    for (const TPair<const wchar_t*, int32_t>& Function : Stripped)
    {
        // A build that has Epic's body keeps it.
        if (Finder::IsStubFunction(reinterpret_cast<uintptr_t>(AthenaVTable[Function.Value])))
        {
            bRestored = Hooks::SwapVTable(Function.Key, AthenaVTable, Function.Value, RecastVTable[Function.Value]) && bRestored;
        }
    }
    return bRestored;
}

static FWeakObjectPtr PlayerBotNavDataPtr;
// The spawned data RebuildAll has run for once the build lock was open (the generator's origin and active tiles).
static FWeakObjectPtr PlayerBotNavDataRebuilt;
// The world whose bot manager asked for navigation data (13.00's shape), for the match's start to report it.
static FWeakObjectPtr PlayerBotNavDataWorld;
// Spawned, not registered yet.
static bool bPlayerBotNavDataQueued = false;

// The spawned data once it is registered. ProcessRegistrationCandidates (13.00 0x4E82FC0) leaves data whose level isn't visible
// yet in the queue, and the navigation system's Tick registers it later: it is the system's main data then.
static ANavigationData* PlayerBotNavData(UNavigationSystem* NavSys)
{
    if (bPlayerBotNavDataQueued && NavSys && NavSys->GetDefaultNavDataInstance())
    {
        bPlayerBotNavDataQueued = false;
        PlayerBotNavDataPtr = FWeakObjectPtr(reinterpret_cast<UObject*>(NavSys->GetDefaultNavDataInstance()));
    }
    ANavigationData* const NavData = static_cast<ANavigationData*>(PlayerBotNavDataPtr.Get());
    return NavData && NavSys && static_cast<TArray<ANavigationData*>&>(NavSys->NavDataSet).Contains(NavData) ? NavData : nullptr;
}

// The island's tiles for the spawned navigation data. Epic's server had them built (the server cook's AthenaNavMesh-Phoebe),
// and its bots need them: BT_Phoebe_Storm, "Move To Next POI", BT_Phoebe_Loot and BT_Phoebe_PatrolAround each give one
// UFortAthenaBTTask_BotMoveTo a goal hundreds of metres away, and the engine's MoveTo fails for one off the navmesh.
//
// Core asks for the tiles a few at a time, the ones around each bot first, then the rest from the island's centre outwards.
// All at once doesn't work: MarkDirtyTiles (13.00 0x4EAAB20) goes through every waiting tile each time a tile is marked, and
// sorts them by their distance to the players (see SortWaitingIslandTiles), not to the bots. Nor do navigation invokers: their
// tiles go again behind a bot that walks on, and UpdateActiveTiles compares each with every other.
namespace
{
    // FRecastNavMeshGenerator's (RecastNavMeshGenerator.h), not reflected: a tile that waits for its job. 13.00's
    // MarkDirtyTiles (0x4EAAB20) steps PendingDirtyTiles by 32 and reads the tile's x and y at +0 and +4.
    struct FPendingTileElement
    {
        int32_t X = 0;
        int32_t Y = 0;
        float SeedDistance = 0.0f;
        bool bRebuildGeometry = false;
        TArray<FBox> DirtyAreas;
    };
    static_assert(sizeof(FPendingTileElement) == 32);

    enum class EIslandTile : uint8_t
    {
        Missing,
        // Asked for before its turn (a bot was near).
        AskedEarly,
        // Its turn in Order is over.
        Asked,
    };

    struct FIslandTiles
    {
        FWeakObjectPtr NavData;
        FTileCacheParams Params;
        // The tiles the navigation bounds cover.
        int32_t MinX = 0;
        int32_t MinY = 0;
        int32_t NumX = 0;
        int32_t NumY = 0;
        float MinZ = 0.0f;
        float MaxZ = 0.0f;
        TArray<EIslandTile> Tiles;
        // Every tile's index, from the centre outwards, then the ones to build again, and the next to ask for.
        TArray<int32_t> Order;
        int32_t Next = 0;
        // The ones asked for in their turn that still wait for their job.
        TArray<int32_t> WaitingInTurn;
        int32_t NumAgain = 0;
        double Started = 0.0;
        FTimerHandle Timer;
    };
}

static FIslandTiles IslandTiles;
// Epic's bots (player bots, henchmen) and the far points of the henchmen's patrol paths, whose tiles come first; navigation
// invokers where the island's tiles can't be asked for.
static TArray<FWeakObjectPtr> PlayerBotPawns;
// The living world's creatures (13.00's Loot Sharks), whose tiles come after the bots' and before the rest of the island's.
static TArray<FWeakObjectPtr> CreaturePawns;
// A shark wanders in hops of 2500 and circles its goal at 5000 (Default.SpicySake.EQS.Wander.NearSpawnLocation.Water and
// .CircleGoal.Water .Generator.CircleRadius).
static constexpr float CreatureNavigationRadius = 5000.0f;

// How often Core asks for more tiles, and how many may wait: what the jobs get through in that time, so that the tiles of a
// bot that has moved wait no longer than that.
static constexpr float IslandTilesInterval = 0.1f;
static constexpr int32_t MaxWaitingIslandTiles = 4 * PlayerBotMaxTileGenerationJobs;
// The engine's own dirty areas (levels streaming in, buildings) wait in the same queue, and one actor with large bounds queues the
// whole island before the bots' next tiles: with more than this waiting, Core takes them back into its order.
static constexpr int32_t MaxPendingTiles = 8 * MaxWaitingIslandTiles;

// The engine sorts the waiting tiles by their distance to the nearest player, or to the middle of the navigation bounds without
// one, each time a tile is marked (FRecastNavMeshGenerator::SortPendingBuildTiles, 13.00 0x4EB83E0), and
// ProcessTileTasksAsync takes the last one first (the same on 12.00, 12.61, 13.00 and 13.20). Core asks for more of the island in
// every pass, so a bot's tiles far from there waited behind it for minutes: six of The Fortilla's henchmen never walked. So the
// tiles Core asked for in their turn come after all others (the bots', the creatures', and those the engine marked: a wall built),
// which keep the engine's order.
static void SortWaitingIslandTiles(FIslandTiles& Island, TArray<FPendingTileElement>& PendingDirtyTiles)
{
    const auto IndexOf = [&Island](const FPendingTileElement& Tile)
    {
        const int32_t X = Tile.X - Island.MinX;
        const int32_t Y = Tile.Y - Island.MinY;
        return X >= 0 && Y >= 0 && X < Island.NumX && Y < Island.NumY ? Y * Island.NumX + X : -1;
    };
    // One that no longer waits has its job: marked again, it is the engine's.
    Island.WaitingInTurn.RemoveAll([&PendingDirtyTiles, &IndexOf](int32_t Index)
    {
        return !PendingDirtyTiles.ContainsByPredicate([&IndexOf, Index](const FPendingTileElement& Tile) { return IndexOf(Tile) == Index; });
    });
    // WaitingInTurn is in Core's order, from the island's centre outwards.
    Algo::StableSort(PendingDirtyTiles, [&Island, &IndexOf](const FPendingTileElement& A, const FPendingTileElement& B)
    {
        return Island.WaitingInTurn.Find(IndexOf(A)) > Island.WaitingInTurn.Find(IndexOf(B));
    });
}

// One pass. It sets its timer again only while the navigation data lives and tiles are missing: the timer manager is the game
// instance's and outlives the world.
static void AskForIslandTiles()
{
    FIslandTiles& Island = IslandTiles;
    ANavigationData* const NavData = static_cast<ANavigationData*>(Island.NavData.Get());
    UWorld* const World = NavData ? reinterpret_cast<AActor*>(NavData)->GetWorld() : nullptr;
    uint8_t* const Generator = NavData ? *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(NavData) + Natives::ANavigationData_NavDataGenerator) : nullptr;
    if (!World || !Generator)
    {
        return;
    }
    // PendingDirtyTiles, RunningDirtyTiles, ActiveTiles: three TArrays in a row.
    TArray<FPendingTileElement>& PendingDirtyTiles = *reinterpret_cast<TArray<FPendingTileElement>*>(Generator + Natives::FRecastNavMeshGenerator_ActiveTiles - 0x20);
    if (PendingDirtyTiles.Num() > MaxPendingTiles)
    {
        for (const FPendingTileElement& Tile : PendingDirtyTiles)
        {
            const int32_t X = Tile.X - Island.MinX;
            const int32_t Y = Tile.Y - Island.MinY;
            if (X < 0 || Y < 0 || X >= Island.NumX || Y >= Island.NumY)
            {
                continue;
            }
            const int32_t Index = Y * Island.NumX + X;
            if (Island.Tiles[Index] == EIslandTile::Asked)
            {
                Island.Order.Add(Index);
                ++Island.NumAgain;
            }
            Island.Tiles[Index] = EIslandTile::Missing;
        }
        PendingDirtyTiles.Empty();
        Island.WaitingInTurn.Empty();
    }
    const int32_t Pending = PendingDirtyTiles.Num();
    const int32_t Running = *reinterpret_cast<const int32_t*>(Generator + Natives::FRecastNavMeshGenerator_ActiveTiles - 0x10 + 8);
    TArray<FNavigationDirtyArea> Areas;
    const auto Ask = [&Island, &Areas](int32_t Index)
    {
        if (Island.Tiles[Index] != EIslandTile::Missing)
        {
            return;
        }
        Island.Tiles[Index] = EIslandTile::AskedEarly;
        // A tile's middle: MarkDirtyTiles takes every tile the area touches.
        const float X = -(Island.Params.Orig[0] + (static_cast<float>(Island.MinX + Index % Island.NumX) + 0.5f) * Island.Params.TileWidth);
        const float Y = -(Island.Params.Orig[2] + (static_cast<float>(Island.MinY + Index / Island.NumX) + 0.5f) * Island.Params.TileHeight);
        Areas.Emplace(FBox(FVector(X - 1.0f, Y - 1.0f, Island.MinZ), FVector(X + 1.0f, Y + 1.0f, Island.MaxZ)), ENavigationDirtyFlag::All);
    };
    const auto AskAround = [&Island, &Ask](const FVector& Location, float Radius)
    {
        const float RecastX = (-Location.X - Island.Params.Orig[0]) / Island.Params.TileWidth - static_cast<float>(Island.MinX);
        const float RecastY = (-Location.Y - Island.Params.Orig[2]) / Island.Params.TileHeight - static_cast<float>(Island.MinY);
        const float Reach = Radius / Island.Params.TileWidth;
        for (int32_t Y = FMath::Max(FMath::FloorToInt(RecastY - Reach), 0); Y <= FMath::Min(FMath::FloorToInt(RecastY + Reach), Island.NumY - 1); ++Y)
        {
            for (int32_t X = FMath::Max(FMath::FloorToInt(RecastX - Reach), 0); X <= FMath::Min(FMath::FloorToInt(RecastX + Reach), Island.NumX - 1); ++X)
            {
                const float DX = static_cast<float>(X) + 0.5f - RecastX;
                const float DY = static_cast<float>(Y) + 0.5f - RecastY;
                if (DX * DX + DY * DY <= Reach * Reach)
                {
                    Ask(Y * Island.NumX + X);
                }
            }
        }
    };
    // The bots, then the far points of the henchmen's patrol paths, which don't move: once each, when no bot needs a tile.
    for (int32_t Index = PlayerBotPawns.Num() - 1; Index >= 0 && Island.Next < Island.Order.Num(); --Index)
    {
        AActor* const Actor = static_cast<AActor*>(PlayerBotPawns[Index].Get());
        if (!Actor)
        {
            PlayerBotPawns.RemoveAt(Index);
        }
        else if (Actor->IsA(APawn::StaticClass()))
        {
            AskAround(Actor->GetTransform().GetLocation(), PlayerBotInvokerGenerationRadius);
        }
    }
    for (int32_t Index = PlayerBotPawns.Num() - 1; Index >= 0 && Areas.Num() == 0; --Index)
    {
        AActor* const Actor = static_cast<AActor*>(PlayerBotPawns[Index].Get());
        if (Actor && !Actor->IsA(APawn::StaticClass()))
        {
            AskAround(Actor->GetTransform().GetLocation(), PlayerBotInvokerGenerationRadius);
            PlayerBotPawns.RemoveAt(Index);
        }
    }
    for (int32_t Index = CreaturePawns.Num() - 1; Index >= 0 && Island.Next < Island.Order.Num() && Pending + Areas.Num() < MaxWaitingIslandTiles; --Index)
    {
        if (AActor* const Creature = static_cast<AActor*>(CreaturePawns[Index].Get()))
        {
            AskAround(Creature->GetTransform().GetLocation(), CreatureNavigationRadius);
        }
        else
        {
            CreaturePawns.RemoveAt(Index);
        }
    }
    for (; Island.Next < Island.Order.Num() && Pending + Areas.Num() < MaxWaitingIslandTiles; ++Island.Next)
    {
        if (Island.Tiles[Island.Order[Island.Next]] == EIslandTile::Missing)
        {
            Island.WaitingInTurn.Add(Island.Order[Island.Next]);
        }
        Ask(Island.Order[Island.Next]);
        Island.Tiles[Island.Order[Island.Next]] = EIslandTile::Asked;
    }
    if (Areas.Num() > 0)
    {
        NavData->RebuildDirtyAreas(Areas);
    }
    else if (Island.Next >= Island.Order.Num() && Pending + Running == 0)
    {
        PlayerBotPawns.Empty();
        CreaturePawns.Empty();
        UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: the whole island is built, %.0f s after the build lock opened (%d tiles built again): %s"), (NowMs() - Island.Started) / 1000.0, Island.NumAgain, *UAthenaNavSystem::DescribePlayerBotTiles(World));
        return;
    }
    SortWaitingIslandTiles(Island, PendingDirtyTiles);
    World->GetTimerManager().SetTimer(Island.Timer, FTimerDelegate::CreateLambda([]() { AskForIslandTiles(); }), IslandTilesInterval, false);
}

// Whether the island's tiles can be asked for on this build.
static bool CanAskForIslandTiles()
{
    return Natives::ANavigationData_CancelBuildIndex >= 0 && Finder::ResolveRecastNavMeshTilesLive() && Natives::ANavigationData_NavDataGenerator >= 0
        && Natives::FRecastNavMeshGenerator_ActiveTiles >= 0x20;
}

// Starts them once the generator has its navmesh, over the level's own NavMeshBoundsVolumes.
static bool StartIslandTiles(ANavigationData* NavData)
{
    UWorld* const World = reinterpret_cast<AActor*>(NavData)->GetWorld();
    const uint8_t* const NavMesh = World && CanAskForIslandTiles() ? static_cast<const uint8_t*>(reinterpret_cast<ARecastNavMesh*>(NavData)->GetRecastMesh()) : nullptr;
    if (!NavMesh)
    {
        return false;
    }
    FBox Bounds;
    for (TObjectIterator<ANavMeshBoundsVolume> It; It; ++It)
    {
        AActor* const Volume = reinterpret_cast<AActor*>(*It);
        if (Volume->GetWorld() == World && !Volume->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
        {
            FVector Origin;
            FVector Extent;
            Volume->GetActorBounds(false, Origin, Extent);
            Bounds += FBox(Origin - Extent, Origin + Extent);
        }
    }
    FIslandTiles Island;
    Island.NavData = FWeakObjectPtr(reinterpret_cast<UObject*>(NavData));
    FMemory::Memcpy(Island.Params.Orig, NavMesh + Detour::NavMeshOrig, sizeof(Island.Params.Orig));
    Island.Params.TileWidth = *reinterpret_cast<const float*>(NavMesh + Detour::NavMeshTileWidth);
    Island.Params.TileHeight = *reinterpret_cast<const float*>(NavMesh + Detour::NavMeshTileHeight);
    if (!Bounds.IsValid || Island.Params.TileWidth <= 1.0f || Island.Params.TileHeight <= 1.0f)
    {
        return false;
    }
    Island.MinX = FMath::FloorToInt((-Bounds.Max.X - Island.Params.Orig[0]) / Island.Params.TileWidth);
    Island.MinY = FMath::FloorToInt((-Bounds.Max.Y - Island.Params.Orig[2]) / Island.Params.TileHeight);
    Island.NumX = FMath::FloorToInt((-Bounds.Min.X - Island.Params.Orig[0]) / Island.Params.TileWidth) - Island.MinX + 1;
    Island.NumY = FMath::FloorToInt((-Bounds.Min.Y - Island.Params.Orig[2]) / Island.Params.TileHeight) - Island.MinY + 1;
    Island.MinZ = Bounds.Min.Z;
    Island.MaxZ = Bounds.Max.Z;
    // 13.00's bounds are 330000 x 320000 with tiles of 1024. An empty volume, or far more tiles than an island's, is no island.
    if (Island.NumX < 8 || Island.NumY < 8 || static_cast<int64_t>(Island.NumX) * Island.NumY > 400000)
    {
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: the navigation bounds give %d x %d tiles: no island to build"), Island.NumX, Island.NumY);
        return false;
    }
    const int32_t Num = Island.NumX * Island.NumY;
    Island.Tiles.AddZeroed(Num);
    Island.Order.Reserve(Num);
    // Square rings around the middle tile.
    const int32_t CentreX = Island.NumX / 2;
    const int32_t CentreY = Island.NumY / 2;
    for (int32_t Ring = 0; Island.Order.Num() < Num; ++Ring)
    {
        for (int32_t Y = FMath::Max(CentreY - Ring, 0); Y <= FMath::Min(CentreY + Ring, Island.NumY - 1); ++Y)
        {
            const bool bWholeRow = Y == CentreY - Ring || Y == CentreY + Ring;
            for (int32_t X = CentreX - Ring; X <= CentreX + Ring; X += bWholeRow ? 1 : 2 * Ring)
            {
                if (X >= 0 && X < Island.NumX)
                {
                    Island.Order.Add(Y * Island.NumX + X);
                }
            }
        }
    }
    Island.Started = NowMs();
    World->GetTimerManager().ClearTimer(IslandTiles.Timer);
    IslandTiles = MoveTemp(Island);
    World->GetTimerManager().SetTimer(IslandTiles.Timer, FTimerDelegate::CreateLambda([]() { AskForIslandTiles(); }), IslandTilesInterval, false);
    return true;
}

static void RebuildPlayerBotNavigationData(UNavigationSystem* NavSys, const wchar_t* When)
{
    ANavigationData* const NavData = PlayerBotNavData(NavSys);
    if (!NavData || PlayerBotNavDataRebuilt.Get() == reinterpret_cast<UObject*>(NavData) || NavSys->IsNavigationBuildingLocked())
    {
        return;
    }
    // The game's release of the initial lock (UFortNavSystem::ReleaseInitialBuildingLock) rebuilds only with
    // bRebuildOnInitialUnlock, and the generator's RebuildAll is what gives it its origin (see Tick).
    PlayerBotNavDataRebuilt = FWeakObjectPtr(reinterpret_cast<UObject*>(NavData));
    const double Started = NowMs();
    // The octree the tiles gather from: nothing to do where the game's unlock populated it.
    if (!NavSys->IsNavigationOctreeLocked())
    {
        NavSys->ConditionalPopulateNavOctree();
    }
    NavSys->RebuildAll();
    // RebuildAll marks the whole navigation bounds dirty: 104,304 tiles queued on 13.00, with the bots' own tiles waiting among
    // them. So everything queued here goes, and StartIslandTiles asks again in Core's order. In the invoker fallback the
    // invokers' first update comes with the open lock's next Tick, and UpdateActiveTiles queues each tile that becomes active.
    const bool bDropped = NavData->CancelBuild();
    const bool bIsland = StartIslandTiles(NavData);
    NavSys->bGenerateNavigationOnlyAroundNavigationInvokers = !bIsland;
    for (int32_t Index = 0; !bIsland && Index < PlayerBotPawns.Num(); ++Index)
    {
        if (AActor* const Pawn = static_cast<AActor*>(PlayerBotPawns[Index].Get()))
        {
            NavSys->RegisterNavigationInvoker(Pawn, PlayerBotInvokerGenerationRadius, PlayerBotInvokerRemovalRadius);
        }
    }
    for (int32_t Index = 0; !bIsland && Index < CreaturePawns.Num(); ++Index)
    {
        if (AActor* const Creature = static_cast<AActor*>(CreaturePawns[Index].Get()))
        {
            NavSys->RegisterNavigationInvoker(Creature, PlayerBotInvokerGenerationRadius, PlayerBotInvokerRemovalRadius);
        }
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s rebuilt %s with the build lock open (%.0f ms)%s: %s"), *NameOf(NavData), When, NowMs() - Started,
        bDropped ? TEXT(", the island's tiles it queued dropped") : TEXT(", CancelBuild not found: the island's tiles are queued before the bots'"),
        bIsland ? *FString::Printf(L"its tiles are built around the bots first, then over the island (%d x %d)", IslandTiles.NumX, IslandTiles.NumY) : L"its tiles are generated around the bots");
}

FString UAthenaNavSystem::DescribePlayerBotTiles(UWorld* World)
{
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    ANavigationData* const NavData = PlayerBotNavData(NavSys);
    if (!NavData)
    {
        return L"no navigation data of Core's making";
    }
    if (!Finder::ResolveRecastNavMeshTilesLive())
    {
        return L"tiles Core can't count on this build";
    }
    const uint8_t* const DetourNavMesh = static_cast<const uint8_t*>(reinterpret_cast<ARecastNavMesh*>(NavData)->GetRecastMesh());
    FString Text = DetourNavMesh ? FString::Printf(L"%d tiles built", CountBuiltTiles(DetourNavMesh)) : FString(L"no Detour navmesh yet");
    const uint8_t* const Generator = Natives::ANavigationData_NavDataGenerator >= 0 ? *reinterpret_cast<const uint8_t* const*>(reinterpret_cast<const uint8_t*>(NavData) + Natives::ANavigationData_NavDataGenerator) : nullptr;
    if (Generator)
    {
        // PendingDirtyTiles, RunningDirtyTiles, ActiveTiles: three TArrays in a row; their Num is 8 bytes in.
        const uint8_t* const ActiveNum = Generator + Natives::FRecastNavMeshGenerator_ActiveTiles + 8;
        Text += FString::Printf(L", %d pending, %d active", *reinterpret_cast<const int32_t*>(ActiveNum - 0x20), *reinterpret_cast<const int32_t*>(ActiveNum));
    }
    return Text;
}

bool UAthenaNavSystem::SpawnMissingPlayerBotNavigationData(UWorld* World)
{
#if WITH_SERVER_CODE
    static UClass* const AthenaNavSystemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystem");
    static const bool bVariantShape = AthenaNavSystemClass && AthenaNavSystemClass->FindPropertyByName(FName(L"NavDataSetVariants", FNAME_Find));
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!bVariantShape || !NavSys || !reinterpret_cast<UObject*>(NavSys)->IsA(AthenaNavSystemClass))
    {
        return false;
    }
    PlayerBotNavDataWorld = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
    PlayerBotNavDataPtr = FWeakObjectPtr();
    bPlayerBotNavDataQueued = false;
    PlayerBotPawns.Empty();
    // Its scan runs here, while the match still loads.
    Finder::ResolveRecastNavMeshTilesLive();
    TArray<ANavigationData*>& NavDataSet = NavSys->NavDataSet;
    // A level's navigation data (the server cook's flood-level variant, or a later build's) stays the bots'.
    if (NavDataSet.Num() > 0 || NavSys->GetDefaultNavDataInstance())
    {
        return false;
    }
    if (!UNavigationSystem::CanSpawnMissingNavigationData())
    {
        UE_LOG(LogAthenaNavMesh, Error, TEXT("Battle Royale navigation: %s has no navigation data and SpawnMissingNavigationData wasn't found: the bots and henchmen won't move"), *NameOf(reinterpret_cast<UObject*>(NavSys)));
        return false;
    }
    if (Natives::UNavigationSystemV1_RebuildAllIndex < 0 || !RestoreAthenaNavMeshGeneration())
    {
        UE_LOG(LogAthenaNavMesh, Error, TEXT("Battle Royale navigation: %s has no navigation data and AAthenaNavMesh's stripped generation wasn't restored (slots 0x%X, 0x%X, 0x%X, 0x%X): the bots and henchmen won't move"),
            *NameOf(reinterpret_cast<UObject*>(NavSys)), Natives::UNavigationSystemV1_RebuildAllIndex, Natives::ANavigationData_RebuildAllIndex, Natives::ARecastNavMesh_UpdateActiveTilesIndex, Natives::ARecastNavMesh_RemoveTilesIndex);
        return false;
    }
    // SpawnMissingNavigationData spawns only the agents in SupportedAgentsMask (the config's: Phoebe). Should the mask have
    // lost the default agent's bit (11.00's UpdateNavigationLocks cleared it without a bot manager), it is set again as
    // RestoreNavigation does.
    static const UProperty* const MaskProperty = UNavigationSystem::StaticClass()->FindPropertyByName(FName(L"SupportedAgentsMask", FNAME_Find));
    static const UProperty* const DefaultAgentProperty = UNavigationSystem::StaticClass()->FindPropertyByName(FName(L"DefaultAgentName", FNAME_Find));
    uint32_t* const Mask = MaskProperty ? MaskProperty->ContainerPtrToValuePtr<uint32_t>(NavSys) : nullptr;
    const FName DefaultAgent = DefaultAgentProperty && DefaultAgentProperty->ElementSize == sizeof(FName) ? *DefaultAgentProperty->ContainerPtrToValuePtr<FName>(NavSys) : FName();
    TStructArray<FNavDataConfig>& Agents = NavSys->SupportedAgents;
    const uint32_t OldMask = Mask ? *Mask : 0xFFFFFFFFu;
    for (int32_t Index = 0; Mask && Index < Agents.Num() && Index < 16; ++Index)
    {
        if (!DefaultAgent.IsNone() && static_cast<FName>(Agents[Index].Name) == DefaultAgent && !(*Mask & (1u << Index)) && Natives::UNavigationSystem_SetSupportedAgentsMask)
        {
            const uint32_t NewMask = (*Mask | (1u << Index)) & 0x7FFFFFFFu;
            Natives::UNavigationSystem_SetSupportedAgentsMask(NavSys, &NewMask);
        }
    }

    // Before any navmesh makes its generator, which reads it then: invoker-only where the island's tiles can't be asked for. The
    // config has it off, and with it on, dirty areas are dropped while the world has no AAthenaNavInvokerBox (the system's
    // RebuildDirtyAreas, 13.00 0x1B2EF40, slot 0x77) and marked past the navigation bounds (0x1B28060). And the classes'
    // tile job settings, through their class defaults so the spawned data is born with them (put back afterwards).
    NavSys->bGenerateNavigationOnlyAroundNavigationInvokers = !CanAskForIslandTiles();
    TArray<ARecastNavMesh*> Defaults;
    TArray<TPair<bool, int32_t>> WasSettings;
    static UClass* const RecastClass = ARecastNavMesh::StaticClass();
    for (int32_t Index = 0; Index < Agents.Num() && Index < 16; ++Index)
    {
        UClass* const DataClass = Agents[Index].GetNavDataClass();
        ARecastNavMesh* const Default = (!Mask || (*Mask & (1u << Index))) && DataClass && RecastClass && DataClass->IsChildOf(RecastClass) && ARecastNavMesh::HasTileGenerationSettings()
            ? reinterpret_cast<ARecastNavMesh*>(DataClass->GetDefaultObject()) : nullptr;
        if (Default && !Defaults.Contains(Default))
        {
            Defaults.Add(Default);
            WasSettings.Emplace(static_cast<bool>(Default->bDoFullyAsyncNavDataGathering), static_cast<int32_t>(Default->MaxSimultaneousTileGenerationJobsCount));
            UseTileGenerationSettings(reinterpret_cast<ANavigationData*>(Default), PlayerBotMaxTileGenerationJobs);
        }
    }
    const double Started = NowMs();
    NavSys->SpawnMissingNavigationData();
    NavSys->ProcessRegistrationCandidates();
    const double SpawnMs = NowMs() - Started;
    for (int32_t Index = 0; Index < Defaults.Num(); ++Index)
    {
        Defaults[Index]->bDoFullyAsyncNavDataGathering = WasSettings[Index].Key;
        Defaults[Index]->MaxSimultaneousTileGenerationJobsCount = WasSettings[Index].Value;
    }

    ANavigationData* const NavData = NavSys->GetDefaultNavDataInstance() ? NavSys->GetDefaultNavDataInstance() : (NavDataSet.Num() > 0 ? NavDataSet[0] : nullptr);
    static const UProperty* const QueueProperty = UNavigationSystem::StaticClass()->FindPropertyByName(FName(L"NavDataRegistrationQueue", FNAME_Find));
    const int32_t Queued = QueueProperty ? QueueProperty->ContainerPtrToValuePtr<TArray<UObject*>>(NavSys)->Num() : 0;
    if (!NavData && Queued > 0)
    {
        bPlayerBotNavDataQueued = true;
        UE_LOG(LogAthenaNavMesh, Warning, TEXT("Battle Royale navigation: SpawnMissingNavigationData made %d navigation data for %s, not registered yet (their level isn't visible): the navigation system's Tick registers them, until then the bots have none"),
            Queued, *NameOf(reinterpret_cast<UObject*>(NavSys)));
        return true;
    }
    if (!NavData)
    {
        UE_LOG(LogAthenaNavMesh, Error, TEXT("Battle Royale navigation: %s has no navigation data and SpawnMissingNavigationData made none (SupportedAgentsMask 0x%X -> 0x%X, default agent %s, %d agents): the bots and henchmen won't move"),
            *NameOf(reinterpret_cast<UObject*>(NavSys)), OldMask, Mask ? *Mask : 0xFFFFFFFFu, *DefaultAgent.ToString(), Agents.Num());
        return false;
    }
    PlayerBotNavDataPtr = FWeakObjectPtr(reinterpret_cast<UObject*>(NavData));
    // The geometry the tiles are gathered from; under the octree lock the game's own unlock at the match's start populates it.
    double OctreeMs = -1.0;
    if (!NavSys->IsNavigationOctreeLocked())
    {
        const double OctreeStarted = NowMs();
        NavSys->ConditionalPopulateNavOctree();
        OctreeMs = NowMs() - OctreeStarted;
    }
    FNavDataConfig& Config = NavData->NavDataConfig;
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s had no navigation data (none in the build's levels); the engine's SpawnMissingNavigationData made %s for agent %s (radius %.0f, height %.0f) in %s, runtime generation %d, ")
        TEXT("its tiles made in the match, %d in all, SupportedAgentsMask 0x%X -> 0x%X, %.0f ms; build lock 0x%X, octree %s"),
        *NameOf(reinterpret_cast<UObject*>(NavSys)), *NameOf(reinterpret_cast<UObject*>(NavData)), *static_cast<FName>(Config.Name).ToString(), static_cast<float>(Config.AgentRadius), static_cast<float>(Config.AgentHeight),
        *NameOf(reinterpret_cast<UObject*>(reinterpret_cast<UObject*>(NavData)->GetOuter())), ANavigationData::HasRuntimeGeneration() ? static_cast<int32_t>(NavData->RuntimeGeneration) : -1, NavDataSet.Num(),
        OldMask, Mask ? *Mask : 0xFFFFFFFFu, SpawnMs, static_cast<int32_t>(NavSys->NavBuildingLockFlags),
        *(OctreeMs < 0.0 ? FString(L"locked (the match's start populates it)") : FString::Printf(L"populated in %.0f ms", OctreeMs)));
    RebuildPlayerBotNavigationData(NavSys, L"as it was spawned");
    return true;
#else
    return false;
#endif
}

int32_t UAthenaNavSystem::RegisterPatrolPathNavigationInvokers(const TArray<AActor*>& PatrolPoints)
{
    TArray<AActor*> Far;
    for (int32_t Index = 0; Index < PatrolPoints.Num(); ++Index)
    {
        AActor* const Point = PatrolPoints[Index];
        AActor* const Next = PatrolPoints[(Index + 1) % PatrolPoints.Num()];
        if (Point && Next && HasGeneratedPlayerBotNavigationData(Point->GetWorld())
            && (Point->GetTransform().GetLocation() - Next->GetTransform().GetLocation()).Size() > PlayerBotInvokerGenerationRadius)
        {
            Far.AddUnique(Point);
            Far.AddUnique(Next);
        }
    }
    for (AActor* const Point : Far)
    {
        RegisterPlayerBotNavigationInvoker(Point);
    }
    return Far.Num();
}

bool UAthenaNavSystem::HasGeneratedPlayerBotNavigationData(UWorld* World)
{
    return World && PlayerBotNavData(World->GetNavigationSystem()) != nullptr;
}

static void RegisterNavigationInvokerIn(TArray<FWeakObjectPtr>& Pawns, AActor* Pawn)
{
#if WITH_SERVER_CODE
    UWorld* const World = Pawn ? Pawn->GetWorld() : nullptr;
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!PlayerBotNavData(NavSys) && !(bPlayerBotNavDataQueued && PlayerBotNavDataWorld.Get() == reinterpret_cast<UObject*>(World)))
    {
        return;
    }
    // Before the build lock opens, RebuildPlayerBotNavigationData decides what the pawns are for.
    const bool bRebuilt = PlayerBotNavDataPtr.Get() && PlayerBotNavDataRebuilt.Get() == PlayerBotNavDataPtr.Get();
    if (!bRebuilt || IslandTiles.NavData.Get() == PlayerBotNavDataPtr.Get())
    {
        if (!bRebuilt || IslandTiles.Next < IslandTiles.Order.Num())
        {
            Pawns.Emplace(reinterpret_cast<UObject*>(Pawn));
        }
        return;
    }
    NavSys->RegisterNavigationInvoker(Pawn, PlayerBotInvokerGenerationRadius, PlayerBotInvokerRemovalRadius);
#endif
}

void UAthenaNavSystem::RegisterPlayerBotNavigationInvoker(AActor* Pawn)
{
    RegisterNavigationInvokerIn(PlayerBotPawns, Pawn);
}

void UAthenaNavSystem::RegisterCreatureNavigationInvoker(AActor* Creature)
{
    RegisterNavigationInvokerIn(CreaturePawns, Creature);
}

void UAthenaNavSystem::RemoveNavigationLocks(UWorld* World, bool bMatchStarted, const wchar_t* When)
{
#if WITH_SERVER_CODE
    // 12.00 (CL-11556442): UAthenaNavSystem releases its locks when the match state turns InProgress (its world-init
    // override 0x15F630 binds FGameModeEvents' match-state event to 0x15E450, RemoveNavigationLocks' body; the dedicated
    // session's own call, 0xACC830, is behind the Preload.BuildNavigationData cvar, off). BP_MANG_Spawner waits for that
    // (Delay(3) while IsInitialNavigationLockActive) before it spawns the henchmen and bosses; on most of Core's matches
    // none spawned (PongooDev/CoreV2#1005). Settled: the match-state handler is intact and does the release itself
    // (on NAME_InProgress it clears its gate bit +0x2F8, calls slots 0x64 and 0x68, readies the AthenaNavMesh and the
    // AthenaAISystem); live 12.00 matches show build lock 0x4 as the server-only levels stream and 0x0 by the warmup,
    // with 75 henchmen spawned by the bus and no spawner retried. So the release below is only a fallback for a lock
    // still on once the match has started (never seen to act): the build's own RemoveNavigationLocks, or, when its
    // octree-lock gate is already open, the build's ReleaseInitialBuildingLock alone.
    static UClass* const AthenaNavSystemClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.AthenaNavSystem");
    static UFunction* const IsLockActiveFunction = AthenaNavSystemClass ? AthenaNavSystemClass->FindFunctionByName(FName(L"IsInitialNavigationLockActive", FNAME_Find)) : nullptr;
    UNavigationSystem* NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!IsLockActiveFunction || !NavSys || !reinterpret_cast<UObject*>(NavSys)->IsA(AthenaNavSystemClass) || Natives::UNavigationSystem_NavBuildingLockFlags < 0)
    {
        return;
    }
    // What the spawners see: the build's own IsInitialNavigationLockActive, and how many spawners are in the world.
    const auto IsLockActive = [World]() -> int32_t
    {
        Reflection::FParams Params(IsLockActiveFunction);
        if (!Params.Set(L"WorldContextObject", reinterpret_cast<UObject*>(World)) || !Params.Call(AthenaNavSystemClass->GetDefaultObject()))
        {
            return -1;
        }
        const bool* Result = Params.Get<bool>(L"ReturnValue");
        return Result ? (*Result ? 1 : 0) : -1;
    };
    // Each spawner's DoOnce around its spawn (TrySpawnAI's gate: closed once it has spawned) and its spawned bots.
    static const FName SpawnerClassName(L"BP_MANG_Spawner_C", FNAME_Find);
    int32_t Spawners = 0;
    int32_t SpawnersClosed = 0;
    int32_t SpawnedBots = 0;
    int32_t Retried = 0;
    for (TObjectIterator<AActor> It; It && !SpawnerClassName.IsNone(); ++It)
    {
        AActor* Actor = *It;
        if (Actor->GetWorld() != World || Actor->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || Actor->GetClass()->GetFName() != SpawnerClassName)
        {
            continue;
        }
        ++Spawners;
        UClass* const SpawnerClass = Actor->GetClass();
        const UBoolProperty* Closed = Cast<UBoolProperty>(SpawnerClass->FindPropertyByName(FName(L"Temp_bool_IsClosed_Variable", FNAME_Find)));
        const UProperty* Bots = SpawnerClass->FindPropertyByName(FName(L"Spawned Bots Array", FNAME_Find));
        const UProperty* Manager = SpawnerClass->FindPropertyByName(FName(L"ServerBotManager", FNAME_Find));
        const bool bClosed = Closed && Closed->GetPropertyValue_InContainer(Actor);
        const int32_t NumBots = Bots ? Bots->ContainerPtrToValuePtr<TArray<UObject*>>(Actor)->Num() : 0;
        SpawnersClosed += bClosed ? 1 : 0;
        SpawnedBots += NumBots;
        // SpawnAndConfigureAI reads the game mode's GetServerBotManager into ServerBotManager and spawns through it; a
        // spawner whose DoOnce closed with no manager (it ran before Core's game mode made one) spawned nothing and never
        // tries again. Once the match has started (the manager exists by then) it gets the try it lost: ResetDoOnce, then
        // TrySpawnAI, the Blueprint's own (its chance and per-POI controls still decide).
        UObject* const* SpawnerManager = Manager ? Manager->ContainerPtrToValuePtr<UObject*>(Actor) : nullptr;
        UFunction* const ResetDoOnce = SpawnerClass->FindFunctionByName(FName(L"ResetDoOnce", FNAME_Find));
        UFunction* const TrySpawnAI = SpawnerClass->FindFunctionByName(FName(L"TrySpawnAI", FNAME_Find));
        if (bMatchStarted && bClosed && NumBots == 0 && SpawnerManager && !*SpawnerManager && ResetDoOnce && TrySpawnAI)
        {
            Reflection::FParams(ResetDoOnce).Call(Actor);
            Reflection::FParams(TrySpawnAI).Call(Actor);
            ++Retried;
        }
    }
    const uint8_t OldBuildLock = NavSys->NavBuildingLockFlags;
    const uint8_t OldOctreeLock = Natives::UNavigationSystem_bNavOctreeLock >= 0 ? NavSys->NavOctreeLockFlags : 0;
    const int32_t WasActive = IsLockActive();
    const bool bRelease = bMatchStarted && (OldBuildLock & ENavigationBuildLock::InitialLock) && Finder::ResolveAthenaNavSystemRemoveNavigationLocks();
    const wchar_t* Released = L"";
    if (bRelease)
    {
        Natives::UAthenaNavSystem_RemoveNavigationLocks(NavSys);
        Released = L"; RemoveNavigationLocks released it";
        if ((NavSys->NavBuildingLockFlags & ENavigationBuildLock::InitialLock) && Natives::UAthenaNavSystem_ReleaseInitialBuildingLockIndex >= 0)
        {
            CallVirtual<void>(NavSys, Natives::UAthenaNavSystem_ReleaseInitialBuildingLockIndex);
            Released = L"; RemoveNavigationLocks didn't (octree lock off), ReleaseInitialBuildingLock did";
        }
    }
    UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s %s: build lock 0x%X, octree lock 0x%X, IsInitialNavigationLockActive %d, %d BP_MANG_Spawner(s) (%d spawned, %d henchmen, %d tried again: they spawned before the bot manager existed)%s%s"),
        *NameOf(reinterpret_cast<UObject*>(NavSys)), When, OldBuildLock, OldOctreeLock, WasActive, Spawners, SpawnersClosed, SpawnedBots, Retried,
        bRelease ? Released : (OldBuildLock & ENavigationBuildLock::InitialLock) ? (bMatchStarted ? L"; RemoveNavigationLocks not found" : L"; left to the match's start") : L"",
        bRelease ? *FString::Printf(L" (build lock now 0x%X, IsInitialNavigationLockActive %d)", static_cast<int32_t>(NavSys->NavBuildingLockFlags), IsLockActive()) : L"");
    // 13.00+: the navigation data the engine spawned for the bots, rebuilt once the game has released the lock.
    RebuildPlayerBotNavigationData(NavSys, When);
    if (bMatchStarted && PlayerBotNavDataWorld.Get() == reinterpret_cast<UObject*>(World))
    {
        if (static_cast<TArray<ANavigationData*>&>(NavSys->NavDataSet).Num() == 0)
        {
            UE_LOG(LogAthenaNavMesh, Error, TEXT("Battle Royale navigation: %s the match has a bot manager and no navigation data: the bots and henchmen won't move (%s)"), When, *DescribeNavigationData(World));
        }
        else if (ANavigationData* const NavData = PlayerBotNavData(NavSys))
        {
            UE_LOG(LogAthenaNavMesh, Log, TEXT("Battle Royale navigation: %s %s has %s"), When, *NameOf(reinterpret_cast<UObject*>(NavData)), *DescribePlayerBotTiles(World));
        }
    }
#endif
}

FString UAthenaNavSystem::DescribeQueryExtents(UWorld* World)
{
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!NavSys)
    {
        return L"the world has no navigation system yet";
    }
    FString Text;
    TStructArray<FNavDataConfig>& Agents = NavSys->SupportedAgents;
    for (int32_t Index = 0; Index < Agents.Num(); ++Index)
    {
        FNavDataConfig& Agent = Agents[Index];
        const FVector Extent = Agent.DefaultQueryExtent;
        UClass* DataClass = Agent.GetNavDataClass();
        const ARecastNavMesh* DefaultNavMesh = DataClass && ARecastNavMesh::HasTileSettings() && DataClass->IsChildOf(ARecastNavMesh::StaticClass())
            ? reinterpret_cast<const ARecastNavMesh*>(DataClass->GetDefaultObject()) : nullptr;
        Text += FString::Printf(L"%sagent %d %s (%.0f, %.0f, %.0f)", Text.IsEmpty() ? L"" : L", ", Index, *static_cast<FName>(Agent.Name).ToString(), Extent.X, Extent.Y, Extent.Z);
        if (DefaultNavMesh)
        {
            Text += FString::Printf(L" tile %.0f margin %.0f", static_cast<float>(DefaultNavMesh->TileSizeUU), InvokerGenerationRadius + static_cast<float>(DefaultNavMesh->TileSizeUU));
        }
    }
    return Text.IsEmpty() ? FString(L"no supported agents") : Text;
}

FString UAthenaNavSystem::DescribeNavigationData(UWorld* World)
{
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (!NavSys)
    {
        return L"the world has no navigation system";
    }
    FString Names;
    for (ANavigationData* NavData : NavSys->NavDataSet)
    {
        Names += FString::Printf(L"%s%s%s", Names.IsEmpty() ? L"" : L", ", *NameOf(reinterpret_cast<UObject*>(NavData)),
            NavData && ANavigationData::HasRuntimeGeneration() ? *FString::Printf(L" (runtime generation %d)", static_cast<int32_t>(NavData->RuntimeGeneration)) : L"");
    }
    return FString::Printf(L"%s has main navigation data %s, %d in all (%s); invokers only %s, auto create %s", *NameOf(reinterpret_cast<UObject*>(NavSys)),
        *NameOf(reinterpret_cast<UObject*>(NavSys->GetDefaultNavDataInstance())), NavSys->NavDataSet.Num(), *Names,
        static_cast<bool>(NavSys->bGenerateNavigationOnlyAroundNavigationInvokers) ? L"true" : L"false", static_cast<bool>(NavSys->bAutoCreateNavigationData) ? L"true" : L"false");
}
