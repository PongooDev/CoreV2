#include "pch.h"
#include "Athena/FortAthenaVehicleSpawner.h"
#include "Athena/FortGameModeAthena.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicle)

bool AFortAthenaVehicleSpawner::HasNativeSpawnVehicle()
{
    UFunction* Function = StaticClass() ? FindStaticFunction_SpawnVehicle() : nullptr;
    return Function && Function->HasAnyFunctionFlags(FUNC_Native) && !AFortGameModeAthena::HasShouldSpawnVehicle()
        && !AFortGameModeAthena::HasShouldSpawnVehiclePostPlaylistLoad() && AFortGameModeAthena::HasMapInfoInitialized();
}

// 9.40's BeginPlay does what 9.30's Blueprint did there: on the authority, SpawnVehicle once the game mode's map info
// is initialized (AFortGameStateAthena::InitializeMapInfo broadcasts OnMapInfoInitialized at its end, 0x1142050).
// Spawners that begin play before it (the map's) wait for the broadcast; they spawn before the playlist data is loaded,
// as 9.30's did (ShouldSpawnVehicle's "not loaded yet" true), and are rolled with the rest the tick after
// OnCurrentPlaylistLoaded (FortGameModeAthena.cpp, RollGatedPlacedVehicles). Spawners that begin play after it ask
// ShouldSpawnVehicle first, for the class the Blueprint would spawn, as 9.30's Blueprint did.
void AFortAthenaVehicleSpawner::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AFortGameModeAthena* GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (Role != ROLE_Authority || !GameMode)
    {
        return;
    }
    if (!GameMode->bMapInfoInitialized)
    {
        GameMode->OnMapInfoInitialized.AddUniqueDynamic(this, FindStaticFunction_SpawnVehicle()->GetFName());
        return;
    }
    UClass* VehicleClass = GetVehicleClass();
    UClass* OverrideClass = VehicleClass ? GameMode->GetVehicleClassOverride(VehicleClass) : nullptr;
    if (!VehicleClass || !GameMode->ShouldSpawnVehicle(OverrideClass ? OverrideClass : VehicleClass))
    {
        K2_DestroyActor();
        return;
    }
    SpawnVehicle();
#endif
}

void AFortAthenaVehicleSpawner::SpawnVehicle()
{
    // As Epic's (21.40 0x147DBFCD0, FindFunctionChecked by name): the native UFunction would run the empty _Implementation.
    if (UFunction* const Function = FindFunction(FindStaticFunction_SpawnVehicle()->GetFName()))
    {
        ProcessEvent(Function, nullptr);
    }
}

UClass* AFortAthenaVehicleSpawner::GetVehicleClass() const
{
    Reflection::FParams Params(FindStaticFunction_GetVehicleClass(), true);
    if (!Params.Call(const_cast<AFortAthenaVehicleSpawner*>(this)))
    {
        return nullptr;
    }
    return Params.Take<UClass*>(L"ReturnValue");
}

void AFortAthenaVehicleSpawner::BeginPlayHK(AFortAthenaVehicleSpawner* This)
{
    This->BeginPlay();
}

void AFortAthenaVehicleSpawner::HookVTables()
{
    // Each world's UWorld::OnBeforeBeginPlay runs it; the slot is swapped once.
    if (BeginPlayOG || !HasNativeSpawnVehicle())
    {
        return;
    }
    UObject* SpawnerDefault = StaticClass()->GetDefaultObject(false);
    UObject* ActorDefault = AActor::StaticClass() ? AActor::StaticClass()->GetDefaultObject(false) : nullptr;
    void** VTable = SpawnerDefault ? *reinterpret_cast<void***>(SpawnerDefault) : nullptr;
    void** ActorVTable = ActorDefault ? *reinterpret_cast<void***>(ActorDefault) : nullptr;
    // SpawnVehicle_Implementation is the spawner's first own slot (9.40 0xC0, the shared empty function; what it did
    // there isn't known, and the Blueprint's override calls it first), so BeginPlay is below it.
    const int32_t SpawnVehicleIndex = Finder::ImplementationIndex(FindStaticFunction_SpawnVehicle());
    const int32_t BeginPlayIndex = SpawnVehicleIndex > 0 ? Finder::StrippedSuperOverrideIndex(VTable, ActorVTable, SpawnVehicleIndex) : -1;
    if (BeginPlayIndex < 0)
    {
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: AFortAthenaVehicleSpawner::BeginPlay not found (SpawnVehicle_Implementation slot 0x%X), the placed vehicles don't spawn"), SpawnVehicleIndex);
        return;
    }
    Natives::AActor_BeginPlayIndex = BeginPlayIndex;
    Hooks::SwapVTable(L"AFortAthenaVehicleSpawner::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortAthenaVehicleSpawner::BeginPlay slot 0x%X (stripped to its Super call), restored; SpawnVehicle_Implementation slot 0x%X"), BeginPlayIndex, SpawnVehicleIndex);
}
