#include "pch.h"
#include "Missions/FortMission_VehicleSpawn.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Containers/Map.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFortMission, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMission)

DEFINE_LOG_CATEGORY_STATIC(LogFortMissionVehicleSpawn, Log, All);

namespace
{
    // 21.40's FVehiclePlacementInfo: the spot a vehicle stands on and the effect that marks it taken.
    struct FVehiclePlacementInfo
    {
        TWeakObjectPtr<AActor> PlacementActor;
        uint64_t AppliedGameplayEffectHandle = 0;
    };

    // What 21.40 keeps on the mission (CurrentVehicleCountMap, MaxVehicleCountMap), by set, and its spawn query.
    struct FVehicleSpawnState
    {
        TArray<int32_t> CurrentVehicleCount;
        TArray<int32_t> MaxVehicleCount;
        FWeakObjectPtr CurrentQuery;
        int32_t CurrentQuerySet = -1;
    };
}

static TMap<const AFortMission_VehicleSpawn*, FVehicleSpawnState> SpawnStates;
namespace
{

    // 21.40's VehiclePlacementInfoMap (by the vehicle), with the mission and set that placed it.
    struct FPlacedVehicle
    {
        const AFortMission_VehicleSpawn* Mission = nullptr;
        int32_t SpawnSet = -1;
        FVehiclePlacementInfo Placement;
    };
}

static TMap<const AActor*, FPlacedVehicle> PlacedVehicles;

static UFunction* AbilitySystemFunction(const wchar_t* Name)
{
    UClass* const Class = UAbilitySystemComponent::StaticClass();
    return Class ? Class->FindFunctionByName(FName(Name, FNAME_Find)) : nullptr;
}

// The spot's occupied effect (UAbilitySystemComponent::BP_ApplyGameplayEffectToSelf); 0 where the spot has no ability
// system (the query's 1536 spacing from the vehicles already placed still keeps the next vehicle off it).
static uint64_t ApplyOccupiedEffect(AActor* PlacementActor, UClass* EffectClass, int32_t Level)
{
    UAbilitySystemComponent* AbilitySystem = PlacementActor && EffectClass ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(PlacementActor) : nullptr;
    if (!AbilitySystem)
    {
        return 0;
    }
    Reflection::FParams Context(AbilitySystemFunction(L"MakeEffectContext"), true);
    if (!Context.Call(AbilitySystem))
    {
        return 0;
    }
    Reflection::FParams Apply(AbilitySystemFunction(L"BP_ApplyGameplayEffectToSelf"), true);
    if (!Apply.Set(L"GameplayEffectClass", EffectClass) || !Apply.Set(L"Level", static_cast<float>(Level)) || !Apply.CopyStruct(L"EffectContext", Context.GetAddress(L"ReturnValue"))
        || !Apply.Call(AbilitySystem))
    {
        return 0;
    }
    uint64_t Handle = 0;
    if (const void* ReturnValue = Apply.GetAddress(L"ReturnValue"))
    {
        FMemory::Memcpy(&Handle, ReturnValue, sizeof(Handle));
    }
    return Handle;
}

static void RemoveOccupiedEffect(const FVehiclePlacementInfo& Placement)
{
    AActor* PlacementActor = Placement.PlacementActor.Get();
    UAbilitySystemComponent* AbilitySystem = PlacementActor && Placement.AppliedGameplayEffectHandle ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(PlacementActor) : nullptr;
    Reflection::FParams Remove(AbilitySystemFunction(L"RemoveActiveGameplayEffect"), true);
    if (AbilitySystem && Remove.Set(L"Handle", Placement.AppliedGameplayEffectHandle) && Remove.Set(L"StacksToRemove", -1))
    {
        Remove.Call(AbilitySystem);
    }
}

// Best guess of the body (21.40 names no function of the class but VehicleDestroyed; the data is the evidence): on the
// authority, each set's count is rolled between MinSpawnCount and MaxSpawnCount, then the vehicles are placed one at a
// time, each on the single best spot of a new SpawnLocationQuery: the query's ContextHoverboardsAlreadyPlaced
// (GetAllActorsOfClass FortAthenaVehicle) scores against the vehicles already placed, so it has to run again after each.
void AFortMission_VehicleSpawn::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    FVehicleSpawnState& State = SpawnStates.Add(this, FVehicleSpawnState());
    TStructArray<FMissionVehicleSpawnSet>& Sets = SpawnSets;
    for (int32_t Index = 0; Index < Sets.Num(); ++Index)
    {
        FMissionVehicleSpawnSet& Set = Sets[Index];
        const int32_t Min = Set.MinSpawnCount;
        const int32_t Max = Set.MaxSpawnCount;
        State.CurrentVehicleCount.Add(0);
        State.MaxVehicleCount.Add(Max > Min ? Min + FMath::Rand() % (Max - Min + 1) : Min);
    }
    UE_LOG(LogFortMissionVehicleSpawn, Log, TEXT("%s places %d set(s) of vehicles (first: %d of %s)"), *GetName(), Sets.Num(), State.MaxVehicleCount.Num() > 0 ? State.MaxVehicleCount[0] : 0,
        Sets.Num() > 0 && static_cast<UClass*>(Sets[0].VehicleClass) ? *static_cast<UClass*>(Sets[0].VehicleClass)->GetName() : TEXT("none"));
    SpawnNextVehicle();
#endif
}

void AFortMission_VehicleSpawn::SpawnNextVehicle()
{
#if WITH_SERVER_CODE
    FVehicleSpawnState* State = SpawnStates.Find(this);
    if (!State || State->CurrentQuery.Get())
    {
        return;
    }
    int32_t SetIndex = -1;
    for (int32_t Index = 0; Index < State->CurrentVehicleCount.Num(); ++Index)
    {
        if (State->CurrentVehicleCount[Index] < State->MaxVehicleCount[Index])
        {
            SetIndex = Index;
            break;
        }
    }
    if (SetIndex < 0)
    {
        return;
    }
    UEnvQuery* Query = SpawnLocationQuery;
    UEnvQueryInstanceBlueprintWrapper* QueryInstance = Query ? UEnvQueryManager::RunEQSQuery(this, Query, this, EEnvQueryRunMode::SingleResult, nullptr) : nullptr;
    if (!QueryInstance || !OnSpawnQueryFinishedFunction || !UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent()
        || UEnvQueryManager::IsQueryRunning(QueryInstance) == TOptional<bool>(false))
    {
        UE_LOG(LogFortMissionVehicleSpawn, Warning, TEXT("%s: its spawn query %s couldn't run, %d of %d vehicle(s) placed"), *GetName(), Query ? *reinterpret_cast<UObject*>(Query)->GetName() : TEXT("(none)"),
            State->CurrentVehicleCount[SetIndex], State->MaxVehicleCount[SetIndex]);
        return;
    }
    State->CurrentQuery = FWeakObjectPtr(reinterpret_cast<UObject*>(QueryInstance));
    State->CurrentQuerySet = SetIndex;
    QueryInstance->OnQueryFinishedEvent.AddUniqueDynamic(this, OnSpawnQueryFinishedFunction->GetFName());
#endif
}

void AFortMission_VehicleSpawn::OnSpawnQueryFinished(UEnvQueryInstanceBlueprintWrapper* QueryInstance)
{
#if WITH_SERVER_CODE
    FVehicleSpawnState* State = SpawnStates.Find(this);
    if (!State || !QueryInstance || State->CurrentQuery.Get() != reinterpret_cast<UObject*>(QueryInstance))
    {
        return;
    }
    State->CurrentQuery = FWeakObjectPtr();
    const int32_t SetIndex = State->CurrentQuerySet;
    const TArray<AActor*> Spots = QueryInstance->GetResultsAsActors();
    if (Spots.Num() == 0 || !Spots[0])
    {
        // No spot left that passes the query's tests: the set stays at what it has.
        UE_LOG(LogFortMissionVehicleSpawn, Log, TEXT("%s: no spot left, %d of %d vehicle(s) placed"), *GetName(), State->CurrentVehicleCount[SetIndex], State->MaxVehicleCount[SetIndex]);
        State->MaxVehicleCount[SetIndex] = State->CurrentVehicleCount[SetIndex];
        SpawnNextVehicle();
        return;
    }
    SpawnVehicleAt(SetIndex, Spots[0]);
    SpawnNextVehicle();
#endif
}

void AFortMission_VehicleSpawn::SpawnVehicleAt(int32_t SpawnSetIndex, AActor* PlacementActor)
{
#if WITH_SERVER_CODE
    FVehicleSpawnState* State = SpawnStates.Find(this);
    TStructArray<FMissionVehicleSpawnSet>& Sets = SpawnSets;
    UWorld* World = GetWorld();
    if (!State || !World || SpawnSetIndex < 0 || SpawnSetIndex >= Sets.Num())
    {
        return;
    }
    FMissionVehicleSpawnSet& Set = Sets[SpawnSetIndex];
    UClass* VehicleClass = Set.VehicleClass;
    if (!VehicleClass)
    {
        State->MaxVehicleCount[SpawnSetIndex] = State->CurrentVehicleCount[SpawnSetIndex];
        return;
    }
    const FVector Offset = Set.SpawnOffset;
    FTransform SpawnTransform = PlacementActor->GetTransform();
    SpawnTransform.SetLocation(SpawnTransform.GetLocation() + Offset);
    FActorSpawnParameters SpawnParameters;
    SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
    AActor* Vehicle = World->SpawnActor(VehicleClass, &SpawnTransform, SpawnParameters);
    if (!Vehicle)
    {
        // Counted anyway, so a spot the vehicle can't spawn on doesn't loop the query.
        ++State->CurrentVehicleCount[SpawnSetIndex];
        UE_LOG(LogFortMissionVehicleSpawn, Warning, TEXT("%s couldn't spawn %s on %s"), *GetName(), *VehicleClass->GetName(), *PlacementActor->GetName());
        return;
    }
    FPlacedVehicle Placed;
    Placed.Mission = this;
    Placed.SpawnSet = SpawnSetIndex;
    Placed.Placement.PlacementActor = PlacementActor;
    Placed.Placement.AppliedGameplayEffectHandle = ApplyOccupiedEffect(PlacementActor, Set.OccupiedLocationGameplayEffect, Set.OccupiedLocationGameplayEffectLevel);
    PlacedVehicles.Add(Vehicle, Placed);
    ++State->CurrentVehicleCount[SpawnSetIndex];
    if (UFunction* Destroyed = FindStaticFunction_VehicleDestroyed())
    {
        Vehicle->OnDestroyed.AddUniqueDynamic(this, Destroyed->GetFName());
    }
    const FVector Location = SpawnTransform.GetLocation();
    UE_LOG(LogFortMissionVehicleSpawn, Log, TEXT("%s placed %s on %s at (%.0f, %.0f, %.0f)%s, %d of %d"), *GetName(), *Vehicle->GetName(), *PlacementActor->GetName(), Location.X, Location.Y, Location.Z,
        Placed.Placement.AppliedGameplayEffectHandle ? TEXT(", spot marked used") : TEXT(""), State->CurrentVehicleCount[SpawnSetIndex], State->MaxVehicleCount[SpawnSetIndex]);
#endif
}

// Frees the vehicle's spot (its AppliedGameplayEffectHandle) and lowers its set's count. Best guess: the mission then
// places another, keeping the zone at its rolled count (why it keeps a current count beside the maximum).
void AFortMission_VehicleSpawn::VehicleDestroyed(AActor* InVehicle)
{
#if WITH_SERVER_CODE
    const FPlacedVehicle* Placed = PlacedVehicles.Find(InVehicle);
    FVehicleSpawnState* State = Placed && Placed->Mission == this ? SpawnStates.Find(this) : nullptr;
    if (!State || Placed->SpawnSet < 0 || Placed->SpawnSet >= State->CurrentVehicleCount.Num())
    {
        return;
    }
    const int32_t Index = Placed->SpawnSet;
    RemoveOccupiedEffect(Placed->Placement);
    PlacedVehicles.Remove(InVehicle);
    State->CurrentVehicleCount[Index] = State->CurrentVehicleCount[Index] > 0 ? State->CurrentVehicleCount[Index] - 1 : 0;
    UE_LOG(LogFortMissionVehicleSpawn, Log, TEXT("%s: %s is gone, %d of %d left; placing another"), *GetName(), InVehicle ? *InVehicle->GetName() : TEXT("(none)"), State->CurrentVehicleCount[Index],
        State->MaxVehicleCount[Index]);
    SpawnNextVehicle();
#endif
}

DEFINE_FUNCTION(AFortMission_VehicleSpawn::execVehicleDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_InVehicle);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMission_VehicleSpawn*>(Context)->VehicleDestroyed(Z_Param_InVehicle);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortMission_VehicleSpawn::execOnSpawnQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, Z_Param_QueryInstance);
    P_GET_PROPERTY(UByteProperty, Z_Param_QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMission_VehicleSpawn*>(Context)->OnSpawnQueryFinished(Z_Param_QueryInstance);
    P_NATIVE_END;
}

void AFortMission_VehicleSpawn::BeginPlayHK(AFortMission_VehicleSpawn* This)
{
    This->BeginPlay();
}

void AFortMission_VehicleSpawn::HookVTables()
{
#if WITH_SERVER_CODE
    // Save the World only: the class (7.40+) is placed by the zones' mission generation.
    if (BeginPlayOG || !StaticClass() || !Member_SpawnSets.IsAvailable() || !Member_SpawnLocationQuery.IsAvailable() || !AActor::HasOnDestroyed())
    {
        return;
    }
    // Left as the build has it (no board placed) unless the server is started with -StwDriftboards. Epic shipped the
    // placed Driftboards with 7.40's content update (2019-02-19, "can be found in most zones") and switched them off in
    // Save the World on 2019-02-24 (turrets not targeting, Storm Chests out of reach); nothing says they came back. The
    // switch was Epic's server's: the client's SharedMissionLists still lists VehiclePlacement enabled (seen on 11.x
    // and 12.60), so the data can't tell. The mission itself still loads and runs its blank objective, as it does stripped.
    if (!FParse::Param(FCommandLine::Get(), L"StwDriftboards"))
    {
        UE_LOG(LogFortMission, Log, TEXT("AFortMission_VehicleSpawn::BeginPlay is not restored: Epic had Save the World's placed Driftboards switched off from 2019-02-24 (-StwDriftboards places them)"));
        return;
    }
    UFunction* Destroyed = FindStaticFunction_VehicleDestroyed();
    const UFunction* Signature = Finder::ResolveClassFunctionMap() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    UObject* MissionDefault = StaticClass()->GetDefaultObject(false);
    UObject* ActorDefault = AActor::StaticClass() ? AActor::StaticClass()->GetDefaultObject(false) : nullptr;
    void** VTable = MissionDefault ? *reinterpret_cast<void***>(MissionDefault) : nullptr;
    void** ActorVTable = ActorDefault ? *reinterpret_cast<void***>(ActorDefault) : nullptr;
    // AFortMission's MissionTimerSet_Implementation (11.20 exec 0xB3A560 `jmp [rax+640h]`, slot 0xC8) is past AActor's
    // slots, so BeginPlay is below it.
    UFunction* MissionTimerSet = AFortMission::StaticClass() ? AFortMission::StaticClass()->FindFunctionByName(FName(L"MissionTimerSet", FNAME_Find)) : nullptr;
    const int32_t MissionSlot = MissionTimerSet ? Finder::ImplementationIndex(MissionTimerSet) : -1;
    int32_t BeginPlayIndex = MissionSlot > 0 ? Finder::StrippedSuperOverrideIndex(VTable, ActorVTable, MissionSlot) : -1;
    if (BeginPlayIndex < 0 && MissionSlot > 0 && Finder::ExecRunsStub(Destroyed))
    {
        // 8.30 and 9.00 (packed): BeginPlay is moved code, but the class's server code is stripped as on 9.21+ (9.00's
        // VehicleDestroyed exec 0x19AB3D0 is the shared one-parameter stepping stub), so its one override is the jump.
        UObject* ParentDefault = AFortMission::StaticClass()->GetDefaultObject(false);
        BeginPlayIndex = Finder::StrippedMovedOverrideIndex(VTable, ParentDefault ? *reinterpret_cast<void***>(ParentDefault) : nullptr, MissionSlot);
    }
    if (!Destroyed || !Signature || BeginPlayIndex < 0)
    {
        UE_LOG(LogFortMission, Error, TEXT("Finder: AFortMission_VehicleSpawn::BeginPlay not found (MissionTimerSet slot 0x%X, VehicleDestroyed %s, query signature %s), Save the World's placed hoverboards don't spawn"),
            MissionSlot, Destroyed ? L"yes" : L"no", Signature ? L"yes" : L"no");
        return;
    }
    // VehicleDestroyed's exec is the shared stub exec (46 natives on 11.20): its own UFunction gets Core's native.
    Destroyed->SetNativeFunc(&execVehicleDestroyed);
    OnSpawnQueryFinishedFunction = StaticClass()->AddNativeFunction(L"OnSpawnQueryFinished", &execOnSpawnQueryFinished, Signature);
    Hooks::SwapVTable(L"AFortMission_VehicleSpawn::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
    UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMission_VehicleSpawn::BeginPlay slot 0x%X (stripped to its Super call), restored; VehicleDestroyed native"), BeginPlayIndex);
#endif
}
