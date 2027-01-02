#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_SafeZoneStateBasedActorSpawner.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Finder.h"
#include "GameFramework/Pawn.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogSafeZoneStateBasedActorSpawner, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogSafeZoneStateBasedActorSpawner)

bool FSafeZoneStateBasedActorSpawnerData::IsAvailable()
{
    return StaticStruct() && Member_NameId.IsAvailable() && Member_bEnabled.IsAvailable() && Member_SafeZoneStateToStartSpawning.IsAvailable() && Member_SafeZoneIndexToSpawnIn.IsAvailable()
        && Member_DelayBeforeSpawning.IsAvailable() && Member_TimeBetweenSpawns_Min.IsAvailable() && Member_TimeBetweenSpawns_Max.IsAvailable() && Member_TotalActorsToSpawn_Min.IsAvailable()
        && Member_TotalActorsToSpawn_Max.IsAvailable() && Member_DelayBeforeSpawning_BySafeZoneIndex.IsAvailable() && Member_TimeBetweenSpawns_Min_BySafeZoneIndex.IsAvailable()
        && Member_TimeBetweenSpawns_Max_BySafeZoneIndex.IsAvailable() && Member_TotalActorsToSpawn_Min_BySafeZoneIndex.IsAvailable() && Member_TotalActorsToSpawn_Max_BySafeZoneIndex.IsAvailable()
        && Member_bAvoidRepeatClassSpawning.IsAvailable() && Member_SpawnClassesData.IsAvailable() && Member_BasePlacementQuery.IsAvailable() && Member_SpawnActorPlacementQuery.IsAvailable()
        && Member_SpawnedActorRemovalQuery.IsAvailable() && Member_BaseQueryingAttemptIntervalTimeSeconds.IsAvailable() && Member_SpawnedActorRemovalQueryInterval.IsAvailable();
}

bool AFortAthenaMutator_SafeZoneStateBasedActorSpawner::IsAvailable()
{
    return StaticClass() && Member_ActorSpawningDatas.IsAvailable() && Member_ActorSpawners.IsAvailable() && FSafeZoneStateBasedActorSpawnerData::IsAvailable()
        && FSafeZoneStateBasedActorSpawnerClassToSpawnData::IsAvailable() && USafeZoneStateBasedActorSpawner::IsAvailable();
}

#if WITH_SERVER_CODE
static void (*SpawnerMutatorBeginPlay)(AFortAthenaMutator_SafeZoneStateBasedActorSpawner* This) = nullptr;
static UFunction* OnBaseQueryFinishedFunction = nullptr;
static UFunction* OnFindActorSpawnLocationQueryFinishedFunction = nullptr;
static UFunction* RemoveSpawnedActorsQueryFinishedFunction = nullptr;

// What 15.30's USafeZoneStateBasedActorSpawner keeps past its reflected members.
struct FSafeZoneStateBasedActorSpawnerState
{
    // The data in its mutator's ActorSpawningDatas (Epic's spawner has a copy), and that one's classes with a weight.
    int32_t DataIndex = 0;
    TArray<int32_t> SpawnClasses;
    // Each of SpawnClasses' place in UsedSpawnClasses, with bAvoidRepeatClassSpawning.
    TArray<int32_t> UsedFlags;
    // The queries for a place that still run.
    TArray<FWeakObjectPtr> SpawnLocationQueries;
    TArray<FVector> BaseQueryLocations;
    // -1: no limit.
    int32_t ActorSpawnsRemaining = 0;
    bool bBaseQueryFinished = false;
    bool bRemovalQueryRunning = false;
    FTimerHandle BaseQueryTimer;
    FTimerHandle SpawnTimer;
    FTimerHandle RemovalTimer;
};

// The mutator's spawners'; a playlist has one such mutator.
static TMap<const USafeZoneStateBasedActorSpawner*, FSafeZoneStateBasedActorSpawnerState> SpawnerStates;
// The classes whose turn was, which all the spawners of the mutator share by SharedAssetID.
static TArray<bool> UsedSpawnClasses;
static TMap<FName, int32_t> UsedFlagBySharedAssetID;

static float RandomRange(float Min, float Max)
{
    return Min + (Max - Min) * FMath::FRand();
}

static FSafeZoneStateBasedActorSpawnerData& DataOf(const USafeZoneStateBasedActorSpawner* Spawner)
{
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = Spawner->OwningActorSpawnerMutator;
    return Mutator->ActorSpawningDatas[SpawnerStates.Find(Spawner)->DataIndex];
}

// A setting of the circle the data names, or the one by circle where it names none.
static float GetSettingValue(const FSafeZoneStateBasedActorSpawnerData& Data, const FScalableFloat& Setting, const FScalableFloat& SettingBySafeZoneIndex, int32_t SafeZoneIndex)
{
    return Data.SafeZoneIndexToSpawnIn >= 0 ? Setting.GetValueAtLevel(0.0f) : SettingBySafeZoneIndex.GetValueAtLevel(static_cast<float>(SafeZoneIndex));
}

// 15.30 0x2303670: one of Classes by weight, leaving out the ones whose turn was. -1 without any.
static int32_t PickWeighted(const TStructArray<FSafeZoneStateBasedActorSpawnerClassToSpawnData>& Classes, const TArray<int32_t>& Indices, const TArray<int32_t>& UsedFlags)
{
    const auto WeightOf = [&](int32_t Index)
    {
        const bool bUsed = UsedFlags.Num() > Index && UsedSpawnClasses[UsedFlags[Index]];
        const FScalableFloat& Weight = Classes[Indices[Index]].Weight;
        return bUsed ? 0.0f : FMath::Max(Weight.GetValueAtLevel(0.0f), 0.0f);
    };
    float Total = 0.0f;
    for (int32_t Index = 0; Index < Indices.Num(); ++Index)
    {
        Total += WeightOf(Index);
    }
    float Pick = FMath::FRand() * Total;
    int32_t Last = -1;
    for (int32_t Index = 0; Index < Indices.Num(); ++Index)
    {
        const float Weight = WeightOf(Index);
        if (Weight <= 0.0f)
        {
            continue;
        }
        Last = Index;
        if (Pick < Weight)
        {
            break;
        }
        Pick -= Weight;
    }
    return Last;
}

// 15.30 asks the game mode's UAthenaAISpawner for the pawn (RequestSpawn, 0x2086700), which answers later; the bot
// manager's SpawnAI makes the same pawn of the same component list at once (as Mando's Bounty's Mandalorian's).
static APawn* SpawnAIFromData(AFortAthenaMutator_SafeZoneStateBasedActorSpawner* Mutator, UClass* SpawnerData, const FVector& Location, const FRotator& Rotation)
{
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(Mutator);
    if (!GameMode || !SpawnerData || !UFortServerBotManagerAthena::HasSpawnAI() || !UFortAthenaAISpawnerData::HasCreateComponentListFromClass())
    {
        return nullptr;
    }
    if (!GameMode->GetServerBotManager())
    {
        GameMode->CreateServerBotManager(nullptr, nullptr);
    }
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(reinterpret_cast<UObject*>(Mutator));
    UObject* const Components = BotManager ? UFortAthenaAISpawnerData::CreateComponentListFromClass(SpawnerData, reinterpret_cast<UObject*>(BotManager)) : nullptr;
    return Components ? BotManager->SpawnAI(Location, Rotation, Components) : nullptr;
}
#endif

void USafeZoneStateBasedActorSpawner::Initialize(AFortAthenaMutator_SafeZoneStateBasedActorSpawner* InOwningMutator, int32_t DataIndex)
{
#if WITH_SERVER_CODE
    OwningActorSpawnerMutator = InOwningMutator;
    FSafeZoneStateBasedActorSpawnerState& State = SpawnerStates.FindOrAdd(this);
    State.DataIndex = DataIndex;
    FSafeZoneStateBasedActorSpawnerData& Data = DataOf(this);
    const FName NameId = Data.NameId;
    const TStructArray<FSafeZoneStateBasedActorSpawnerClassToSpawnData>& Classes = Data.SpawnClassesData;
    for (int32_t Index = 0; Index < Classes.Num(); ++Index)
    {
        const FSafeZoneStateBasedActorSpawnerClassToSpawnData& Entry = Classes[Index];
        const FScalableFloat& Weight = Entry.Weight;
        if (Weight.GetValueAtLevel(0.0f) <= 0.0f)
        {
            continue;
        }
        State.SpawnClasses.Add(Index);
        if (Data.GetMember_bAvoidRepeatClassSpawning())
        {
            const FName SharedAssetID = Entry.SharedAssetID;
            const int32_t* const Shared = SharedAssetID.IsNone() ? nullptr : UsedFlagBySharedAssetID.Find(SharedAssetID);
            const int32_t Flag = Shared ? *Shared : UsedSpawnClasses.Num();
            if (!Shared)
            {
                UsedSpawnClasses.Add(false);
                if (!SharedAssetID.IsNone())
                {
                    UsedFlagBySharedAssetID.Add(SharedAssetID, Flag);
                }
            }
            State.UsedFlags.Add(Flag);
        }
    }
    if (!static_cast<UEnvQuery*>(Data.SpawnActorPlacementQuery) || State.SpawnClasses.Num() == 0)
    {
        UE_LOG(LogSafeZoneStateBasedActorSpawner, Warning, TEXT("USafeZoneStateBasedActorSpawner::Initialize [%s] %s, it spawns nothing"), *NameId.ToString(),
            State.SpawnClasses.Num() == 0 ? TEXT("has no class with a weight") : TEXT("has no SpawnActorPlacementQuery"));
    }
    if (static_cast<UEnvQuery*>(Data.BasePlacementQuery))
    {
        AttemptToStartBaseQuerying();
    }
#endif
}

UEnvQueryInstanceBlueprintWrapper* USafeZoneStateBasedActorSpawner::RunQuery(UEnvQuery* Query, uint8_t RunMode, UFunction* Handler, bool bSafeZoneParams)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    UEnvQueryInstanceBlueprintWrapper* const Instance = Query && Handler && Mutator ? UEnvQueryManager::RunEQSQuery(Mutator, Query, this, static_cast<EEnvQueryRunMode::Type>(RunMode), nullptr) : nullptr;
    if (!Instance || UEnvQueryManager::IsQueryRunning(Instance) == TOptional<bool>(false))
    {
        return nullptr;
    }
    FMulticastScriptDelegate& Finished = Instance->OnQueryFinishedEvent;
    Finished.AddUniqueDynamic(this, Handler->GetFName());
    if (bSafeZoneParams)
    {
        Instance->SetNamedParam(FName(L"SafeZoneIndex"), static_cast<float>(Mutator->GetSafeZoneIndex()));
        Instance->SetNamedParam(FName(L"SafeZoneRadius"), Mutator->GetSafeZoneRadius());
    }
    return Instance;
#else
    return nullptr;
#endif
}

void USafeZoneStateBasedActorSpawner::AttemptToStartBaseQuerying()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    UWorld* const World = Mutator ? Mutator->GetWorld() : nullptr;
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    if (!World || !State)
    {
        return;
    }
    FSafeZoneStateBasedActorSpawnerData& Data = DataOf(this);
    if (!UNavigationSystem::IsNavigationBeingBuilt(reinterpret_cast<UObject*>(Mutator)) && RunQuery(Data.BasePlacementQuery, EEnvQueryRunMode::AllMatching, OnBaseQueryFinishedFunction, false))
    {
        return;
    }
    World->GetTimerManager().SetTimer(State->BaseQueryTimer, FTimerDelegate::CreateUObject(this, &USafeZoneStateBasedActorSpawner::AttemptToStartBaseQuerying), Data.BaseQueryingAttemptIntervalTimeSeconds, false);
#endif
}

void USafeZoneStateBasedActorSpawner::OnSafeZoneStateChanged(uint8_t NewState)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    UWorld* const World = Mutator ? Mutator->GetWorld() : nullptr;
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    if (!World || !State)
    {
        return;
    }
    FSafeZoneStateBasedActorSpawnerData& Data = DataOf(this);
    const int32_t SafeZoneIndex = Mutator->GetSafeZoneIndex();
    if (NewState != Data.SafeZoneStateToStartSpawning || (Data.SafeZoneIndexToSpawnIn >= 0 && Data.SafeZoneIndexToSpawnIn != SafeZoneIndex) || !static_cast<UEnvQuery*>(Data.SpawnActorPlacementQuery))
    {
        return;
    }
    World->GetTimerManager().ClearTimer(State->SpawnTimer);
    if (State->ActorSpawnsRemaining != -1)
    {
        // Epic aborts them (AbortAllEQSQueries); one that isn't listed has its answer left alone.
        State->SpawnLocationQueries.Empty();
    }
    const int32_t Min = static_cast<int32_t>(GetSettingValue(Data, Data.TotalActorsToSpawn_Min, Data.TotalActorsToSpawn_Min_BySafeZoneIndex, SafeZoneIndex));
    const int32_t Max = static_cast<int32_t>(GetSettingValue(Data, Data.TotalActorsToSpawn_Max, Data.TotalActorsToSpawn_Max_BySafeZoneIndex, SafeZoneIndex));
    State->ActorSpawnsRemaining = Min < 0 || Max < 0 ? -1 : FMath::RandRange(Min, FMath::Max(Min, Max));
    const float Delay = GetSettingValue(Data, Data.DelayBeforeSpawning, Data.DelayBeforeSpawning_BySafeZoneIndex, SafeZoneIndex);
    UE_LOG(LogSafeZoneStateBasedActorSpawner, Log, TEXT("USafeZoneStateBasedActorSpawner::OnSafeZoneStateChanged [%s] circle %d, state %d: %d to spawn in %.1f s"), *static_cast<FName>(Data.NameId).ToString(), SafeZoneIndex,
        static_cast<int32_t>(NewState), State->ActorSpawnsRemaining, Delay);
    Mutator->NotifyActorSpawnPhaseStarted(Data, SafeZoneIndex);
    if (State->ActorSpawnsRemaining == 0)
    {
        return;
    }
    if (Delay <= 0.0f)
    {
        HandleQueuedActorSpawn();
        return;
    }
    World->GetTimerManager().SetTimer(State->SpawnTimer, FTimerDelegate::CreateUObject(this, &USafeZoneStateBasedActorSpawner::HandleQueuedActorSpawn), Delay, false);
#endif
}

void USafeZoneStateBasedActorSpawner::HandleQueuedActorSpawn()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    UWorld* const World = Mutator ? Mutator->GetWorld() : nullptr;
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    if (!World || !State || (State->ActorSpawnsRemaining <= 0 && State->ActorSpawnsRemaining != -1))
    {
        return;
    }
    FSafeZoneStateBasedActorSpawnerData& Data = DataOf(this);
    float NextSpawn = Data.BaseQueryingAttemptIntervalTimeSeconds;
    if (!static_cast<UEnvQuery*>(Data.BasePlacementQuery) || State->bBaseQueryFinished)
    {
        FindSpawnLocationThenSpawnActor();
        if (State->ActorSpawnsRemaining != -1 && --State->ActorSpawnsRemaining == 0)
        {
            World->GetTimerManager().ClearTimer(State->SpawnTimer);
            return;
        }
        const int32_t SafeZoneIndex = Mutator->GetSafeZoneIndex();
        NextSpawn = RandomRange(GetSettingValue(Data, Data.TimeBetweenSpawns_Min, Data.TimeBetweenSpawns_Min_BySafeZoneIndex, SafeZoneIndex),
            GetSettingValue(Data, Data.TimeBetweenSpawns_Max, Data.TimeBetweenSpawns_Max_BySafeZoneIndex, SafeZoneIndex));
    }
    // A rate of 0 or less would set no timer.
    World->GetTimerManager().SetTimer(State->SpawnTimer, FTimerDelegate::CreateUObject(this, &USafeZoneStateBasedActorSpawner::HandleQueuedActorSpawn), FMath::Max(NextSpawn, 0.001f), false);
#endif
}

void USafeZoneStateBasedActorSpawner::FindSpawnLocationThenSpawnActor()
{
#if WITH_SERVER_CODE
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    if (!State || State->SpawnClasses.Num() == 0)
    {
        return;
    }
    if (UEnvQueryInstanceBlueprintWrapper* const Query = RunQuery(DataOf(this).SpawnActorPlacementQuery, EEnvQueryRunMode::RandomBest25Pct, OnFindActorSpawnLocationQueryFinishedFunction, true))
    {
        State->SpawnLocationQueries.Add(FWeakObjectPtr(Query));
    }
#endif
}

// The second half of 15.30's OnFindActorSpawnLocationQueryFinished (0x2316280).
void USafeZoneStateBasedActorSpawner::SpawnActorAt(const FVector& SpawnLocation)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    UWorld* const World = Mutator->GetWorld();
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    FSafeZoneStateBasedActorSpawnerData& Data = DataOf(this);
    const TStructArray<FSafeZoneStateBasedActorSpawnerClassToSpawnData>& Classes = Data.SpawnClassesData;
    // 15.30 asks the mutator's ShouldOverrideClassesToSpawn for other classes first; native code always says no.
    int32_t Picked = PickWeighted(Classes, State->SpawnClasses, State->UsedFlags);
    if (Picked < 0 && State->UsedFlags.Num() > 0)
    {
        for (const int32_t Flag : State->UsedFlags)
        {
            UsedSpawnClasses[Flag] = false;
        }
        Picked = PickWeighted(Classes, State->SpawnClasses, State->UsedFlags);
    }
    if (Picked < 0)
    {
        return;
    }
    if (State->UsedFlags.Num() > 0)
    {
        UsedSpawnClasses[State->UsedFlags[Picked]] = true;
    }
    FVector Location = SpawnLocation;
    // Nothing of 15.50's own use of it is left: the middle of the building grid's cell, whose side is 512.
    if (FSafeZoneStateBasedActorSpawnerData::HasSpawnInCenterOfBuildingGridCell() && static_cast<const FScalableFloat&>(Data.bSpawnInCenterOfBuildingGridCell).GetValueAtLevel(0.0f) > 0.0f)
    {
        constexpr float CellSize = 512.0f;
        Location.X = (FMath::FloorToFloat(Location.X / CellSize) + 0.5f) * CellSize;
        Location.Y = (FMath::FloorToFloat(Location.Y / CellSize) + 0.5f) * CellSize;
    }
    const FRotator Rotation(0.0f, RandomRange(0.0f, 360.0f), 0.0f);
    const FSafeZoneStateBasedActorSpawnerClassToSpawnData& Entry = Classes[State->SpawnClasses[Picked]];
    UClass* const Class = Entry.SpawnActorType == 0 ? static_cast<UClass*>(Entry.ActorClassToSpawn) : static_cast<UClass*>(Entry.AISpawnerData);
    AActor* Actor = nullptr;
    if (Class && Entry.SpawnActorType == 0)
    {
        FTransform Transform;
        Transform.Rotation = Rotation.Quaternion();
        Transform.SetLocation(Location);
        Actor = World->SpawnActor(Class, &Transform);
    }
    else if (Class)
    {
        Actor = reinterpret_cast<AActor*>(SpawnAIFromData(Mutator, Class, Location, Rotation));
    }
    if (!Actor)
    {
        UE_LOG(LogSafeZoneStateBasedActorSpawner, Warning, TEXT("USafeZoneStateBasedActorSpawner [%s] %s didn't spawn at %.0f, %.0f, %.0f"), *static_cast<FName>(Data.NameId).ToString(),
            Class ? *Class->GetName() : TEXT("(no class)"), Location.X, Location.Y, Location.Z);
        return;
    }
    OnPostActorSpawned(Actor);
#endif
}

void USafeZoneStateBasedActorSpawner::OnPostActorSpawned(AActor* SpawnedActor)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    FSafeZoneStateBasedActorSpawnerData& Data = DataOf(this);
    if (!State->RemovalTimer.IsValid() && static_cast<UEnvQuery*>(Data.SpawnedActorRemovalQuery))
    {
        Mutator->GetWorld()->GetTimerManager().SetTimer(State->RemovalTimer, FTimerDelegate::CreateUObject(this, &USafeZoneStateBasedActorSpawner::FindSpawnedActorsToRemove), Data.SpawnedActorRemovalQueryInterval, true);
    }
    TArray<AActor*>& Actors = SpawnedActors;
    Actors.Add(SpawnedActor);
    UE_LOG(LogSafeZoneStateBasedActorSpawner, Log, TEXT("USafeZoneStateBasedActorSpawner::OnPostActorSpawned [%s] %s"), *static_cast<FName>(Data.NameId).ToString(), *SpawnedActor->GetName());
    Mutator->NotifyActorSpawned(SpawnedActor, Data);
#endif
}

void USafeZoneStateBasedActorSpawner::FindSpawnedActorsToRemove()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = OwningActorSpawnerMutator;
    UWorld* const World = Mutator ? Mutator->GetWorld() : nullptr;
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(this);
    if (!World || !State || State->bRemovalQueryRunning)
    {
        return;
    }
    // The garbage collector clears a destroyed actor's entry.
    TArray<AActor*>& Actors = SpawnedActors;
    for (int32_t Index = Actors.Num() - 1; Index >= 0; --Index)
    {
        if (!Actors[Index])
        {
            Actors.RemoveAt(Index);
        }
    }
    if (Actors.Num() == 0)
    {
        World->GetTimerManager().ClearTimer(State->RemovalTimer);
        return;
    }
    State->bRemovalQueryRunning = RunQuery(DataOf(this).SpawnedActorRemovalQuery, EEnvQueryRunMode::AllMatching, RemoveSpawnedActorsQueryFinishedFunction, true) != nullptr;
#endif
}

DEFINE_FUNCTION(USafeZoneStateBasedActorSpawner::execOnBaseQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    if (FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(static_cast<USafeZoneStateBasedActorSpawner*>(Context)))
    {
        State->bBaseQueryFinished = true;
        State->BaseQueryLocations = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    }
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(USafeZoneStateBasedActorSpawner::execOnFindActorSpawnLocationQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    USafeZoneStateBasedActorSpawner* const This = static_cast<USafeZoneStateBasedActorSpawner*>(Context);
    FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(This);
    for (int32_t Index = State && QueryInstance ? State->SpawnLocationQueries.Num() - 1 : -1; Index >= 0; --Index)
    {
        if (State->SpawnLocationQueries[Index].Get() != QueryInstance)
        {
            continue;
        }
        State->SpawnLocationQueries.RemoveAt(Index);
        const TArray<FVector> Locations = QueryInstance->GetResultsAsLocations();
        if (Locations.Num() > 0)
        {
            This->SpawnActorAt(Locations[0]);
        }
        else
        {
            UE_LOG(LogSafeZoneStateBasedActorSpawner, Log, TEXT("USafeZoneStateBasedActorSpawner::OnFindActorSpawnLocationQueryFinished [%s] no place (status %d)"), *static_cast<FName>(DataOf(This).NameId).ToString(),
                static_cast<int32_t>(QueryStatus));
        }
        break;
    }
#endif
    P_NATIVE_END;
}

DEFINE_FUNCTION(USafeZoneStateBasedActorSpawner::execRemoveSpawnedActorsQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, QueryInstance);
    P_GET_PROPERTY(UByteProperty, QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    USafeZoneStateBasedActorSpawner* const This = static_cast<USafeZoneStateBasedActorSpawner*>(Context);
    if (FSafeZoneStateBasedActorSpawnerState* const State = SpawnerStates.Find(This))
    {
        State->bRemovalQueryRunning = false;
        TArray<AActor*>& Actors = This->SpawnedActors;
        for (AActor* const Actor : QueryInstance ? QueryInstance->GetResultsAsActors() : TArray<AActor*>())
        {
            const int32_t Index = Actor ? Actors.Find(Actor) : -1;
            if (Index >= 0)
            {
                Actors.RemoveAt(Index);
                Actor->K2_DestroyActor();
            }
        }
        AFortAthenaMutator_SafeZoneStateBasedActorSpawner* const Mutator = This->OwningActorSpawnerMutator;
        if (Actors.Num() == 0 && Mutator && Mutator->GetWorld())
        {
            Mutator->GetWorld()->GetTimerManager().ClearTimer(State->RemovalTimer);
        }
    }
#endif
    P_NATIVE_END;
}

bool USafeZoneStateBasedActorSpawner::AddQueryHandlers()
{
#if WITH_SERVER_CODE
    const UFunction* const Signature = Finder::ResolveClassFunctionMap() && UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    if (!Signature)
    {
        return false;
    }
    OnBaseQueryFinishedFunction = StaticClass()->AddNativeFunction(L"OnBaseQueryFinished", &execOnBaseQueryFinished, Signature);
    OnFindActorSpawnLocationQueryFinishedFunction = StaticClass()->AddNativeFunction(L"OnFindActorSpawnLocationQueryFinished", &execOnFindActorSpawnLocationQueryFinished, Signature);
    RemoveSpawnedActorsQueryFinishedFunction = StaticClass()->AddNativeFunction(L"RemoveSpawnedActorsQueryFinished", &execRemoveSpawnedActorsQueryFinished, Signature);
    return OnBaseQueryFinishedFunction && OnFindActorSpawnLocationQueryFinishedFunction && RemoveSpawnedActorsQueryFinishedFunction;
#else
    return false;
#endif
}

int32_t AFortAthenaMutator_SafeZoneStateBasedActorSpawner::GetSafeZoneIndex() const
{
    const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(const_cast<AFortAthenaMutator_SafeZoneStateBasedActorSpawner*>(this));
    return GameMode ? static_cast<int32_t>(GameMode->SafeZonePhase) : -1;
}

float AFortAthenaMutator_SafeZoneStateBasedActorSpawner::GetSafeZoneRadius() const
{
    UWorld* const World = GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(static_cast<AGameStateBase*>(World->GameState))) : nullptr;
    AFortAthenaMapInfo* const MapInfo = GameState ? static_cast<AFortAthenaMapInfo*>(GameState->MapInfo) : nullptr;
    const int32_t SafeZoneIndex = GetSafeZoneIndex();
    if (!MapInfo || SafeZoneIndex < 0 || !AFortAthenaMapInfo::HasSafeZoneDefinition())
    {
        return -1.0f;
    }
    const FFortSafeZoneDefinition& Definition = MapInfo->SafeZoneDefinition;
    return static_cast<const FScalableFloat&>(Definition.Radius).GetValueAtLevel(static_cast<float>(SafeZoneIndex));
}

void AFortAthenaMutator_SafeZoneStateBasedActorSpawner::NotifyActorSpawnPhaseStarted(const FSafeZoneStateBasedActorSpawnerData& Data, int32_t SafeZoneIndex)
{
    if (UFunction* const Function = FindFunction(FName(L"OnActorSpawnPhaseStarted")))
    {
        Reflection::FParams Params(Function, true);
        Params.CopyStruct(L"SafeZoneStateBasedActorSpawnerData", &Data);
        Params.Set(L"SafeZoneIndex", SafeZoneIndex);
        Params.Call(this);
    }
}

void AFortAthenaMutator_SafeZoneStateBasedActorSpawner::NotifyActorSpawned(AActor* SpawnedActor, const FSafeZoneStateBasedActorSpawnerData& Data)
{
    if (UFunction* const Function = FindFunction(FName(L"OnActorSpawned")))
    {
        Reflection::FParams Params(Function, true);
        Params.Set(L"SpawnedActor", SpawnedActor);
        Params.CopyStruct(L"SafeZoneStateBasedActorSpawnerData", &Data);
        Params.Set(L"NameId", static_cast<FName>(Data.NameId));
        Params.Call(this);
    }
}

// 15.30 0x2319500.
void AFortAthenaMutator_SafeZoneStateBasedActorSpawner::OnSafeZoneStateChanged(uint8_t NewState)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    const TArray<USafeZoneStateBasedActorSpawner*>& Spawners = ActorSpawners;
    for (int32_t Index = 0; Index < Spawners.Num(); ++Index)
    {
        if (Spawners[Index])
        {
            Spawners[Index]->OnSafeZoneStateChanged(NewState);
        }
    }
#endif
}

// 15.30 0x2309010. Its EndPlay empties the spawners and unbinds the delegate, which lets go of a dead mutator by itself.
void AFortAthenaMutator_SafeZoneStateBasedActorSpawner::BeginPlayHK(AFortAthenaMutator_SafeZoneStateBasedActorSpawner* This)
{
#if WITH_SERVER_CODE
    SpawnerMutatorBeginPlay(This);
    TMulticastDelegate<uint8_t>* const StateChanged = AFortSafeZoneIndicator::GetOnSafeZoneStateChangedDelegate();
    if (This->Role != ROLE_Authority || !StateChanged)
    {
        return;
    }
    TArray<USafeZoneStateBasedActorSpawner*>& Spawners = This->ActorSpawners;
    Spawners.Empty();
    SpawnerStates.Empty();
    UsedSpawnClasses.Empty();
    UsedFlagBySharedAssetID.Empty();
    TStructArray<FSafeZoneStateBasedActorSpawnerData>& Datas = This->ActorSpawningDatas;
    for (int32_t Index = 0; Index < Datas.Num(); ++Index)
    {
        if (!Datas[Index].GetMember_bEnabled())
        {
            continue;
        }
        if (USafeZoneStateBasedActorSpawner* const Spawner = NewObject<USafeZoneStateBasedActorSpawner>(reinterpret_cast<UObject*>(This), USafeZoneStateBasedActorSpawner::StaticClass()))
        {
            Spawners.Add(Spawner);
            Spawner->Initialize(This, Index);
        }
    }
    const bool bBound = StateChanged->AddUObject(This, &AFortAthenaMutator_SafeZoneStateBasedActorSpawner::OnSafeZoneStateChanged).IsValid();
    UE_LOG(LogSafeZoneStateBasedActorSpawner, Log, TEXT("%s: %d of its %d spawners are on, the storm circle's state %s"), *This->GetName(), Spawners.Num(), Datas.Num(), bBound ? TEXT("bound") : TEXT("not bound"));
#endif
}

void AFortAthenaMutator_SafeZoneStateBasedActorSpawner::HookVTables()
{
#if WITH_SERVER_CODE
    UObject* const Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const BaseDefault = Default ? AFortAthenaMutator::StaticClass()->GetDefaultObject(false) : nullptr;
    const int32_t BeginPlayIndex = Natives::AFortAthenaMutator_BeginPlayIndex;
    if (!BaseDefault || SpawnerMutatorBeginPlay)
    {
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    // 15.50's slot holds a jump to its parent's (0x119A5A0).
    const auto BodyOf = [BeginPlayIndex](void** Table) { return Finder::Unthunk(reinterpret_cast<uintptr_t>(Table[BeginPlayIndex])); };
    if (BeginPlayIndex >= 0 && BodyOf(VTable) != BodyOf(*reinterpret_cast<void***>(BaseDefault)))
    {
        // 15.30's own.
        return;
    }
    if (BeginPlayIndex < 0 || !IsAvailable() || !AFortSafeZoneIndicator::GetOnSafeZoneStateChangedDelegate() || !USafeZoneStateBasedActorSpawner::AddQueryHandlers())
    {
        UE_LOG(LogSafeZoneStateBasedActorSpawner, Warning, TEXT("Finder: AFortAthenaMutator_SafeZoneStateBasedActorSpawner isn't restored (BeginPlay slot 0x%X, a member, the storm circle's state delegate or the queries' finish is missing)"), BeginPlayIndex);
        return;
    }
    SpawnerMutatorBeginPlay = reinterpret_cast<decltype(SpawnerMutatorBeginPlay)>(VTable[BeginPlayIndex]);
    Hooks::SwapVTable(L"AFortAthenaMutator_SafeZoneStateBasedActorSpawner::BeginPlay", VTable, BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK));
#endif
}
