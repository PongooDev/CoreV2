#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_EQSActorSpawner.h"
#include "AI/Navigation/NavigationSystem.h"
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
static bool RunBaseQuery(UObject* Querier, AActor* WorldContext, UEnvQuery* Query, UFunction* Handler)
{
    if (!Query || !Handler || UNavigationSystem::IsNavigationBeingBuilt(reinterpret_cast<UObject*>(WorldContext)))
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
    const bool bBound = StateChanged && StateChanged->AddUObject(This, &AFortAthenaMutator_EQSActorSpawner::OnSafeZoneStateChanged).IsValid();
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
    EQSActorSpawnerBeginPlay = reinterpret_cast<decltype(EQSActorSpawnerBeginPlay)>(VTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_EQSActorSpawner::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
    UE_LOG(LogEQSActorSpawner, Log, TEXT("Finder: AFortAthenaMutator_EQSActorSpawner::BeginPlay is stripped, restored (slot 0x%X, the data's copy 0x%X long)"), BeginPlayIndex, FEQSActorSpawnerData::StaticStruct()->GetStructureSize());
#endif
}
