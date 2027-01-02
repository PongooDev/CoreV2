#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_EQSActorSpawner.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogEQSActorSpawner, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogEQSActorSpawner)

static void (*EQSActorSpawnerBeginPlay)(AFortAthenaMutator_EQSActorSpawner* This) = nullptr;
static UFunction* OnBaseQueryFinishedFunction = nullptr;
static UFunction* OnMutatorBaseQueryFinishedFunction = nullptr;
static UFunction* OnSafeZoneUpdatedFunction = nullptr;

// 16.30's and 16.40's sizes of the two classes, whose unreflected members are written below by their place after a reflected one.
static constexpr int32_t MutatorSize = 0x3B0;
static constexpr int32_t SpawnerSize = 0x310;

// Each base query's locations and whether it is done: the interface's GetBaseQueryResults (16.40 0x46735E4) gives the spawner's
// (+0x2D0) and the mutator's (+0x340), and 0x466ADFC waits for the bits (+0x2F4 bit 1, +0x31C bit 0).
static constexpr int32_t SpawnerResultsAfterOwner = 0x38;
static constexpr int32_t SpawnerFlagsAfterOwner = 0x5C;
static constexpr int32_t MutatorResultsAfterSpawners = 0x10;
static constexpr int32_t MutatorFlagsAfterInterval = 4;

#if WITH_SERVER_CODE
// A base query's points are the navmesh's. Epic's server had the whole island's; Core builds the tiles as the match starts, from
// the middle outwards, and a playlist without a warmup asks at once: 133 points of 16.40's Impossible Escape's 6400, no room for a
// helicopter. So it waits for the part its query searches, a grid of 120000 around the storm's centre, and not for ever: a build
// that runs out of time gives what it has. The spawners wait on their own (0x4677400 sets its timer again, no try is lost).
static constexpr float BaseQueryReach = 60000.0f;
static constexpr float BaseQueryTilesShare = 0.95f;
static constexpr float MaxNavigationWait = 180.0f;

static bool IsNavigationReadyForBaseQuery(AActor* WorldContext)
{
    UWorld* const World = WorldContext->GetWorld();
    const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(WorldContext);
    const AFortSafeZoneIndicator* const Indicator = GameMode ? static_cast<AFortSafeZoneIndicator*>(GameMode->SafeZoneIndicator) : nullptr;
    if (!Indicator || !UAthenaNavSystem::HasGeneratedPlayerBotNavigationData(World))
    {
        return false;
    }
    static FWeakObjectPtr WaitingFor;
    static float WaitingSince = 0.0f;
    const float Now = World->GetTimeSeconds();
    if (WaitingFor.Get() != reinterpret_cast<const UObject*>(Indicator))
    {
        WaitingFor = FWeakObjectPtr(reinterpret_cast<const UObject*>(Indicator));
        WaitingSince = Now;
    }
    const FVector Center = Indicator->GetSafeZoneCenter();
    const FVector Reach(BaseQueryReach, BaseQueryReach, 0.0f);
    const float Share = UAthenaNavSystem::GetPlayerBotTilesShare(World, FBox(Center - Reach, Center + Reach));
    if (Share < BaseQueryTilesShare && Now - WaitingSince < MaxNavigationWait)
    {
        return false;
    }
    UE_LOG(LogEQSActorSpawner, Log, TEXT("%s: %.0f%% of the navmesh within %.0f of %.0f %.0f is there after %.0f s"), *WorldContext->GetName(), Share * 100.0f, BaseQueryReach, Center.X, Center.Y, Now - WaitingSince);
    return true;
}

static bool RunBaseQuery(UObject* Querier, AActor* WorldContext, UEnvQuery* Query, UFunction* Handler)
{
    if (!Query || !Handler || !IsNavigationReadyForBaseQuery(WorldContext))
    {
        return false;
    }
    UEnvQueryInstanceBlueprintWrapper* const Instance = UEnvQueryManager::RunEQSQuery(reinterpret_cast<UObject*>(WorldContext), Query, Querier, EEnvQueryRunMode::AllMatching, nullptr);
    if (!Instance || UEnvQueryManager::IsQueryRunning(Instance) == TOptional<bool>(false))
    {
        return false;
    }
    FMulticastScriptDelegate& Finished = Instance->OnQueryFinishedEvent;
    Finished.AddUniqueDynamic(Querier, Handler->GetFName());
    return true;
}
#endif

bool UEQSActorSpawner::IsAvailable()
{
    return StaticClass() && StaticClass()->GetPropertiesSize() == SpawnerSize && Member_OwningActorSpawnerMutator.IsAvailable() && Member_SpawnerHelperDestroyActorsInAreaList.IsAvailable()
        && FEQSActorSpawnerData::IsAvailable();
}

FEQSActorSpawnerData& UEQSActorSpawner::GetNativeSpawnerData() const
{
    return *reinterpret_cast<FEQSActorSpawnerData*>(reinterpret_cast<uintptr_t>(this) + Member_OwningActorSpawnerMutator.GetOffsetChecked() - FEQSActorSpawnerData::StaticStruct()->GetStructureSize());
}

void UEQSActorSpawner::Initialize(AFortAthenaMutator_EQSActorSpawner* InOwningMutator, const FEQSActorSpawnerData& InSpawnerData)
{
#if WITH_SERVER_CODE
    OwningActorSpawnerMutator = InOwningMutator;
    FEQSActorSpawnerData& Data = GetNativeSpawnerData();
    FEQSActorSpawnerData::StaticStruct()->CopyScriptStruct(&Data, &InSpawnerData);
    // The mutator starts the storm circle's ones through StartSpawningManually too, which only takes these and is the one reader of
    // the copy's trigger (16.40 0x468291B). The mutator's own data keeps it.
    Data.SpawningTrigger = static_cast<uint8_t>(EEQSActorSpawnerTriggerType::Manual);
    TArray<UObject*>& Helpers = SpawnerHelperDestroyActorsInAreaList;
    for (UClass* const HelperClass : static_cast<TArray<UClass*>&>(Data.SpawnerHelperDestroyActorsInAreaClasses))
    {
        if (UObject* const Helper = HelperClass ? NewObject<UObject>(this, HelperClass) : nullptr)
        {
            Helpers.Add(Helper);
        }
    }
    if (static_cast<UEnvQuery*>(Data.BasePlacementQuery))
    {
        AttemptToStartBaseQuerying();
    }
#endif
}

void UEQSActorSpawner::AttemptToStartBaseQuerying()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_EQSActorSpawner* const Mutator = OwningActorSpawnerMutator;
    FEQSActorSpawnerData& Data = GetNativeSpawnerData();
    if (!Mutator || !Mutator->GetWorld() || RunBaseQuery(this, Mutator, Data.BasePlacementQuery, OnBaseQueryFinishedFunction))
    {
        return;
    }
    FTimerHandle Handle;
    Mutator->GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &UEQSActorSpawner::AttemptToStartBaseQuerying), FMath::Max(static_cast<float>(Data.BaseQueryingAttemptIntervalTimeSeconds), 0.1f), false);
#endif
}

DEFINE_FUNCTION(UEQSActorSpawner::execOnBaseQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    const uintptr_t Owner = reinterpret_cast<uintptr_t>(Context) + Member_OwningActorSpawnerMutator.GetOffsetChecked();
    *reinterpret_cast<TArray<FVector>*>(Owner + SpawnerResultsAfterOwner) = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    *reinterpret_cast<uint8_t*>(Owner + SpawnerFlagsAfterOwner) |= 2;
}

bool UEQSActorSpawner::AddQueryHandlers()
{
#if WITH_SERVER_CODE
    const UFunction* const Signature = Finder::ResolveClassFunctionMap() && UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    OnBaseQueryFinishedFunction = Signature ? StaticClass()->AddNativeFunction(L"OnBaseQueryFinished", &execOnBaseQueryFinished, Signature) : nullptr;
    return OnBaseQueryFinishedFunction != nullptr;
#else
    return false;
#endif
}

bool AFortAthenaMutator_EQSActorSpawner::IsAvailable()
{
    return StaticClass() && StaticClass()->GetPropertiesSize() == MutatorSize && Member_MutatorBasePlacementQuery.IsAvailable() && Member_MutatorBaseQueryingAttemptIntervalTimeSeconds.IsAvailable()
        && Member_ActorSpawningDatas.IsAvailable() && Member_ActorSpawners.IsAvailable() && FindStaticFunction_StartSpawningManually() && UEQSActorSpawner::IsAvailable();
}

bool AFortAthenaMutator_EQSActorSpawner::StartSpawningManually(FName NameId, int32_t OptionalActivationId)
{
    Reflection::FParams Params(StaticFunction_StartSpawningManually());
    Params.Set(L"NameId", NameId);
    Params.Set(L"OptionalActivationId", OptionalActivationId);
    Params.Call(this);
    return Params.Take<bool>(L"ReturnValue");
}

void AFortAthenaMutator_EQSActorSpawner::AttemptToStartMutatorBaseQuerying()
{
#if WITH_SERVER_CODE
    if (!GetWorld() || RunBaseQuery(this, this, MutatorBasePlacementQuery, OnMutatorBaseQueryFinishedFunction))
    {
        return;
    }
    FTimerHandle Handle;
    GetWorld()->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateUObject(this, &AFortAthenaMutator_EQSActorSpawner::AttemptToStartMutatorBaseQuerying), FMath::Max(static_cast<float>(MutatorBaseQueryingAttemptIntervalTimeSeconds), 0.1f), false);
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_EQSActorSpawner::execOnMutatorBaseQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    TArray<FVector>& Results = *reinterpret_cast<TArray<FVector>*>(reinterpret_cast<uintptr_t>(Context) + Member_ActorSpawners.GetOffsetChecked() + MutatorResultsAfterSpawners);
    Results = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(Context) + Member_MutatorBaseQueryingAttemptIntervalTimeSeconds.GetOffsetChecked() + MutatorFlagsAfterInterval) |= 1;
    UE_LOG(LogEQSActorSpawner, Log, TEXT("%s: its base placement query found %d places"), *Context->GetName(), Results.Num());
}

void AFortAthenaMutator_EQSActorSpawner::OnSafeZoneStateChanged(uint8_t NewState)
{
#if WITH_SERVER_CODE
    const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(this);
    const int32_t SafeZoneIndex = GameMode ? static_cast<int32_t>(GameMode->SafeZonePhase) : -1;
    TStructArray<FEQSActorSpawnerData>& Datas = ActorSpawningDatas;
    for (int32_t Index = 0; Index < Datas.Num(); ++Index)
    {
        const FEQSActorSpawnerData& Data = Datas[Index];
        const int32_t SpawnIndex = Data.SafeZoneIndexToSpawnIn;
        if (Data.GetMember_bEnabled() && static_cast<uint8_t>(Data.SpawningTrigger) != static_cast<uint8_t>(EEQSActorSpawnerTriggerType::Manual) && static_cast<uint8_t>(Data.SafeZoneStateToStartSpawning) == NewState
            && (SpawnIndex < 0 || SpawnIndex == SafeZoneIndex))
        {
            StartSpawningManually(Data.NameId, SafeZoneIndex);
        }
    }
#endif
}

// 16.40 has lost the storm circle's own state changes with their delegate (15.50 0x241FB30). StartNewSafeZonePhase still tells of
// each new circle, which holds first: EFortSafeZoneState::Holding, the one state the playlists' data asks for.
DEFINE_FUNCTION(AFortAthenaMutator_EQSActorSpawner::execOnSafeZoneUpdated)
{
    P_FINISH;
    static_cast<AFortAthenaMutator_EQSActorSpawner*>(Context)->OnSafeZoneStateChanged(2);
}

void AFortAthenaMutator_EQSActorSpawner::BeginPlayHK(AFortAthenaMutator_EQSActorSpawner* This)
{
#if WITH_SERVER_CODE
    EQSActorSpawnerBeginPlay(This);
    if (This->Role != ROLE_Authority)
    {
        return;
    }
    TArray<UEQSActorSpawner*>& Spawners = This->ActorSpawners;
    TStructArray<FEQSActorSpawnerData>& Datas = This->ActorSpawningDatas;
    for (int32_t Index = 0; Index < Datas.Num(); ++Index)
    {
        if (UEQSActorSpawner* const Spawner = Datas[Index].GetMember_bEnabled() ? NewObject<UEQSActorSpawner>(This, UEQSActorSpawner::StaticClass()) : nullptr)
        {
            Spawners.Add(Spawner);
            Spawner->Initialize(This, Datas[Index]);
        }
    }
    if (static_cast<UEnvQuery*>(This->MutatorBasePlacementQuery))
    {
        This->AttemptToStartMutatorBaseQuerying();
    }
    TMulticastDelegate<uint8_t>* const StateChanged = AFortSafeZoneIndicator::GetOnSafeZoneStateChangedDelegate();
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(This);
    bool bBound = StateChanged && StateChanged->AddUObject(This, &AFortAthenaMutator_EQSActorSpawner::OnSafeZoneStateChanged).IsValid();
    if (!bBound && OnSafeZoneUpdatedFunction && GameMode)
    {
        FMulticastScriptDelegate& SafeZoneUpdated = GameMode->OnSafeZoneUpdated;
        SafeZoneUpdated.AddUniqueDynamic(This, OnSafeZoneUpdatedFunction->GetFName());
        bBound = true;
    }
    UE_LOG(LogEQSActorSpawner, Log, TEXT("%s: %d of its %d spawners are on, the storm circle's state %s"), *This->GetName(), Spawners.Num(), Datas.Num(), bBound ? TEXT("bound") : TEXT("not bound"));
#endif
}

void AFortAthenaMutator_EQSActorSpawner::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const BaseDefault = Default ? AFortAthenaMutator::StaticClass()->GetDefaultObject(false) : nullptr;
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    if (!BaseDefault || EQSActorSpawnerBeginPlay)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    void** const BaseVTable = *reinterpret_cast<void***>(BaseDefault);
    if (BeginPlayIndex >= 0 && Finder::Unthunk(reinterpret_cast<uintptr_t>(VTable[BeginPlayIndex])) != Finder::Unthunk(reinterpret_cast<uintptr_t>(BaseVTable[BeginPlayIndex])))
    {
        // A build with its own.
        return;
    }
    const UFunction* const Signature = BeginPlayIndex >= 0 && IsAvailable() && UEQSActorSpawner::AddQueryHandlers() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    OnMutatorBaseQueryFinishedFunction = Signature ? StaticClass()->AddNativeFunction(L"OnMutatorBaseQueryFinished", &execOnMutatorBaseQueryFinished, Signature) : nullptr;
    if (!OnMutatorBaseQueryFinishedFunction)
    {
        UE_LOG(LogEQSActorSpawner, Warning, TEXT("Finder: AFortAthenaMutator_EQSActorSpawner isn't restored (BeginPlay slot 0x%X, a member, a size or the queries' finish is missing)"), BeginPlayIndex);
        return;
    }
    const UFunction* const UpdatedSignature = AFortGameModeAthena::HasSafeZoneUpdated() ? AFortGameModeAthena::StaticClass()->FindDelegateSignature(L"OnSafeZoneUpdated") : nullptr;
    OnSafeZoneUpdatedFunction = UpdatedSignature ? StaticClass()->AddNativeFunction(L"OnSafeZoneUpdated", &execOnSafeZoneUpdated, UpdatedSignature) : nullptr;
    EQSActorSpawnerBeginPlay = reinterpret_cast<decltype(EQSActorSpawnerBeginPlay)>(VTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_EQSActorSpawner::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    UE_LOG(LogEQSActorSpawner, Log, TEXT("Finder: AFortAthenaMutator_EQSActorSpawner::BeginPlay is stripped, restored (slot 0x%X, the data's copy 0x%X long)"), BeginPlayIndex, FEQSActorSpawnerData::StaticStruct()->GetStructureSize());
#endif
}
