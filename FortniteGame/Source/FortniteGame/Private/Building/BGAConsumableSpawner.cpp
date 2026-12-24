#include "pch.h"
#include "Building/BGAConsumableSpawner.h"
#include "Athena/FortGameModeAthena.h"
#include "Engine/EngineTypes.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Finder.h"
#include "EnvironmentQuery/EnvQueryInstanceBlueprintWrapper.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "Items/BGAConsumableWrapperItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Templates/Casts.h"
#include "Misc/CString.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

// The placement query is asynchronous: UEnvQueryManager runs it on its tick over the next frames. Epic's spawner
// ran it as an instant query (21.40's class keeps the query's result, QueryResult, and binds no completion delegate:
// UEnvQueryManager::RunInstantQuery), which the client builds don't link. So the spawner waits for the async query's
// own completion, as the game's blueprints wait for theirs (5.30's Trap_Floor_Defender_Master binds its
// EQS_DefenderPadTeleportIn query's OnQueryFinishedEvent): the wrapper broadcasts OnQueryFinishedEvent once the
// result is in, which calls Core's OnQueryFinished native. Where that native couldn't be added (HookNatives), the
// spawner looks for its query's end on a timer, QueryCheckInterval seconds apart, for up to ten seconds.
static constexpr float QueryCheckInterval = 0.1f;
static constexpr int32_t QueryChecks = 100;
namespace
{

    // What the spawners of the current world spawned, taken out when the match's loot tables roll them again, and the
    // spawners that rolled (SpawnLateWorldConsumables).
    struct FSpawnedConsumables
    {
        FWeakObjectPtr World;
        TSet<FWeakObjectPtr> Rolled;
        TArray<FWeakObjectPtr> Actors;
    };
}

static FSpawnedConsumables Spawned;
namespace
{

    // The world's tally, logged once every spawner's query is done.
    struct FSpawnTally
    {
        int32_t Pending = 0;
        int32_t Spawners = 0;
        int32_t Actors = 0;
        int32_t Unplaced = 0;
        int32_t OnSpawner = 0;
        TMap<FString, int32_t> ByClass;
    };
}

static FSpawnTally Tally;

// Each spawner's placement query of the current roll. A roll again (the match's playlist has other loot tables) can
// come while the first roll's queries are still running, as in a -CoreBotMatch on a playlist with its own tables (6.22
// Team Terror, 4 s after the world's roll): their late ends would spawn the new roll's consumables a second time and
// count in the new roll's tally, so only the spawner's current query is taken.
static TMap<const UObject*, FWeakObjectPtr> CurrentQueries;

// The caller holds one Pending of its own until its roll is through (LogTallyWhenDone).
static void ResetTally()
{
    // TMap can't be copied or moved, so the tally is reset field by field.
    Tally.Spawners = Tally.Actors = Tally.Unplaced = Tally.OnSpawner = 0;
    Tally.ByClass.Empty();
    Tally.Pending = 0;
}

static void LogTallyWhenDone()
{
    if (--Tally.Pending > 0)
    {
        return;
    }
    Tally.ByClass.KeySort([](const FString& A, const FString& B) { return FCString::Strcmp(*A, *B) < 0; });
    FString Classes;
    for (const auto& Entry : Tally.ByClass)
    {
        Classes += FString::Printf(L"%s%s x%d", Classes.IsEmpty() ? L"" : L", ", *Entry.Key, Entry.Value);
    }
    UE_LOG(LogFortBuilding, Log, TEXT("Battle Royale: %d BGA consumable spawners spawned %d building gameplay actors (%s), %d on a spawner without query points, %d without a place"),
        Tally.Spawners, Tally.Actors, Classes.IsEmpty() ? L"none" : *Classes, Tally.OnSpawner, Tally.Unplaced);
}

// The fallback without Core's native: the query has ended once its wrapper has left its manager's running wrappers,
// or, where the build has no such list, once it has points.
static void CheckQueryEnded(FWeakObjectPtr World, FWeakObjectPtr Spawner, FWeakObjectPtr Query, int32_t ChecksLeft, bool bSeenRunning)
{
    UEnvQueryInstanceBlueprintWrapper* QueryInstance = static_cast<UEnvQueryInstanceBlueprintWrapper*>(Query.Get());
    const TOptional<bool> bRunning = UEnvQueryManager::IsQueryRunning(QueryInstance);
    bSeenRunning = bSeenRunning || bRunning.Get(false);
    const bool bEnded = !QueryInstance || (bSeenRunning && !bRunning.Get(true)) || QueryInstance->GetResultsAsLocations().Num() > 0;
    UWorld* QueryWorld = static_cast<UWorld*>(World.Get());
    if (!bEnded && ChecksLeft > 0 && QueryWorld)
    {
        FTimerHandle QueryTimerHandle;
        QueryWorld->GetTimerManager().SetTimer(QueryTimerHandle, FTimerDelegate::CreateLambda([World, Spawner, Query, ChecksLeft, bSeenRunning]()
        {
            CheckQueryEnded(World, Spawner, Query, ChecksLeft - 1, bSeenRunning);
        }), QueryCheckInterval, false);
        return;
    }
    if (ABGAConsumableSpawner* Owner = static_cast<ABGAConsumableSpawner*>(Spawner.Get()))
    {
        Owner->OnQueryFinished(QueryInstance);
    }
    else
    {
        LogTallyWhenDone();
    }
}

// The rotation that turns the actor's up onto the surface's normal (FQuat::FindBetweenNormals).
static FQuat AlignToSurface(const FVector& Normal)
{
    const FVector Up(0.0f, 0.0f, 1.0f);
    const float W = 1.0f + (Up | Normal);
    FQuat Result;
    if (W < 1e-6f)
    {
        // Upside down: half a turn about X.
        Result.X = 1.0f;
        Result.W = 0.0f;
        return Result;
    }
    const FVector Axis = FVector::CrossProduct(Up, Normal);
    const float Size = FMath::Sqrt(Axis.X * Axis.X + Axis.Y * Axis.Y + Axis.Z * Axis.Z + W * W);
    Result.X = Axis.X / Size;
    Result.Y = Axis.Y / Size;
    Result.Z = Axis.Z / Size;
    Result.W = W / Size;
    return Result;
}

void ABGAConsumableSpawner::SpawnWorldConsumables(UWorld* World)
{
#if WITH_SERVER_CODE
    if (!World || !StaticClass() || !UBGAConsumableWrapperItemDefinition::StaticClass())
    {
        return;
    }

    // A roll again: what the earlier one spawned goes first, and the actors those own. A rift's consumable
    // (BGA_RiftPortal_Athena_Spawner_C) only spawns the rift in its ReceiveBeginPlay, with itself as the owner, and the rift
    // outlives it: 14.10's first roll would leave its 29 or 30 rifts beside the second's.
    int32_t Removed = 0;
    int32_t RemovedOwned = 0;
    if (Spawned.World.Get() == World)
    {
        for (const FWeakObjectPtr& Actor : Spawned.Actors)
        {
            if (AActor* Consumable = static_cast<AActor*>(Actor.Get()))
            {
                // A copy: the array changes as the actors go.
                const TArray<AActor*> Owned = Consumable->Children;
                for (AActor* OwnedActor : Owned)
                {
                    if (OwnedActor && !OwnedActor->IsPendingKill())
                    {
                        OwnedActor->K2_DestroyActor();
                        ++RemovedOwned;
                    }
                }
                Consumable->K2_DestroyActor();
                ++Removed;
            }
        }
    }
    Spawned.World = World;
    Spawned.Actors.Empty();
    Spawned.Rolled.Empty();
    CurrentQueries.Empty();
    ResetTally();
    ++Tally.Pending;
    int32_t Hidden = 0;
    RollWorldSpawners(World, Hidden);
    if (Removed > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Battle Royale: the BGA consumables are rolled again, %d earlier ones taken out, with %d actors they had spawned (rifts)"), Removed, RemovedOwned);
    }
    if (Hidden > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Battle Royale: %d BGA consumable spawners' levels aren't shown yet, they roll at the bus"), Hidden);
    }
    LogTallyWhenDone();
#endif
}

void ABGAConsumableSpawner::SpawnLateWorldConsumables(UWorld* World)
{
#if WITH_SERVER_CODE
    if (!World || Spawned.World.Get() != World)
    {
        return;
    }
    // The earlier roll's queries may still run: this roll then joins its tally.
    if (Tally.Pending <= 0)
    {
        ResetTally();
    }
    ++Tally.Pending;
    int32_t Hidden = 0;
    const int32_t Rolled = RollWorldSpawners(World, Hidden);
    if (Rolled == 0)
    {
        --Tally.Pending;
        return;
    }
    UE_LOG(LogFortBuilding, Log, TEXT("Battle Royale: %d BGA consumable spawners came after the others rolled and roll now"), Rolled);
    LogTallyWhenDone();
#endif
}

// Rolls the spawners that haven't yet and gives their number, but for those whose level isn't shown (OutHidden): they can
// still be at the world's origin, where the placement query finds nothing. The caller starts and ends the tally.
int32_t ABGAConsumableSpawner::RollWorldSpawners(UWorld* World, int32_t& OutHidden)
{
    int32_t Rolled = 0;
#if WITH_SERVER_CODE
    for (TObjectIterator<ABGAConsumableSpawner> It; It; ++It)
    {
        ABGAConsumableSpawner* Spawner = *It;
        if (Spawner->GetWorld() != World || Spawner->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || Spawner->bDestroyed
            || Spawner->Role != ROLE_Authority)
        {
            continue;
        }
        const FWeakObjectPtr WeakSpawner(Spawner);
        if (Spawned.Rolled.Contains(WeakSpawner))
        {
            continue;
        }
        ULevel* const Level = ULevel::HasIsVisible() ? Spawner->GetLevel() : nullptr;
        if (Level && Level != World->PersistentLevel && !Level->bIsVisible)
        {
            ++OutHidden;
            continue;
        }
        Spawned.Rolled.Add(WeakSpawner);
        ++Rolled;
        ++Tally.Spawners;
        Spawner->AthenaPostApplyPlaylistDataTables();
    }
#endif
    return Rolled;
}

void ABGAConsumableSpawner::AthenaPostApplyPlaylistDataTables()
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const int32_t WorldLevel = GameState && GameState->WorldManager ? static_cast<int32_t>(GameState->WorldLevel) : -1;
    // The roll: the tier group (through the game mode's Athena redirects, as the containers' groups go) gives wrapper items
    // whose Count is how many of its class to place. The Athena redirect (5.10 0xBD4DA0) keeps only the containers', drops'
    // and vending groups, Loot_ForagedItem_GravityRocks and Loot_AthenaMeteorDrop, and turns every other group into None:
    // 4.2's apples and mushrooms (Loot_ForagedItem_Grassland, _Farmland, _Forest, _Swamp), 5.0's rifts (_AthenaRift) and
    // 5.10's Birthday cake slices (_TempEvent) never rolled (#356). Those groups are the spawner's own, so a group the
    // redirect drops is rolled as it is.
    TStructArray<FFortItemEntry>& Consumables = ConsumablesToSpawn;
    Consumables.Empty();
    FName TierGroup = SpawnLootTierGroup;
    if (AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(this))
    {
        const FName Redirected = GameMode->RedirectLootTierGroup(TierGroup);
        TierGroup = Redirected.IsNone() ? TierGroup : Redirected;
    }
    FName LootTierKey;
    int32_t LootTier = -1;
    const FGameplayTagContainer& ContextTags = StaticGameplayTags;
    if (TierGroup.IsNone() || !UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, LootTier, TierGroup, WorldLevel, -1, ContextTags)
        || !UFortLootPackage::PickLootDrops(Consumables, WorldLevel, LootTierKey, nullptr, ContextTags, false, false) || Consumables.Num() == 0)
    {
        return;
    }

    // Where: the placement query's points around the spawner, best (random) score first.
    UEnvQuery* Query = QueryTemplate;
    UEnvQueryInstanceBlueprintWrapper* QueryInstance = Query ? UEnvQueryManager::RunEQSQuery(this, Query, this, EEnvQueryRunMode::AllMatching, nullptr) : nullptr;
    CurrentQueries.FindOrAdd(this) = FWeakObjectPtr(QueryInstance);
    ++Tally.Pending;
    if (!QueryInstance)
    {
        OnQueryFinished(nullptr);
        return;
    }
    // The spawner's QueryConfig is the query's params, as an FEQSParametrizedQueryExecutionRequest runs its QueryTemplate
    // with its QueryConfig. 4.2's EQS_ConsumableBGAPlacement_ForagedItem_A binds its donut's radii to the params
    // Donut.InnerRadius and Donut.OuterRadius; run without them, both are 0, the donut has no points and every apple and
    // mushroom of a spawner was stacked on the spawner. The instance runs on the EQS manager's next tick, so the params
    // are in before its generator reads them.
    if (Member_QueryConfig.IsAvailable())
    {
        const TStructArray<FAIDynamicParam>& Params = QueryConfig;
        for (int32_t Index = 0; Index < Params.Num(); ++Index)
        {
            const FAIDynamicParam& Param = Params[Index];
            QueryInstance->SetNamedParam(Param.ParamName, Param.Value);
        }
    }

    // Until the query is done: its OnQueryFinishedEvent calls OnQueryFinished, bound before UEnvQueryManager first ticks
    // the query. A query RunEQSQuery couldn't start (FEnvQueryRequest::Execute gave it no ID, so its wrapper never joined
    // its manager's running wrappers) never broadcasts: it is done now, without points.
    if (!OnQueryFinishedFunction || !UEnvQueryInstanceBlueprintWrapper::HasOnQueryFinishedEvent())
    {
        CheckQueryEnded(FWeakObjectPtr(reinterpret_cast<UObject*>(GetWorld())), FWeakObjectPtr(this), FWeakObjectPtr(QueryInstance), QueryChecks, false);
        return;
    }
    if (UEnvQueryManager::IsQueryRunning(QueryInstance) == TOptional<bool>(false))
    {
        OnQueryFinished(QueryInstance);
        return;
    }
    FMulticastScriptDelegate& OnQueryFinishedEvent = QueryInstance->OnQueryFinishedEvent;
    OnQueryFinishedEvent.AddUniqueDynamic(this, OnQueryFinishedFunction->GetFName());
#endif
}

void ABGAConsumableSpawner::OnQueryFinished(UEnvQueryInstanceBlueprintWrapper* QueryInstance)
{
#if WITH_SERVER_CODE
    // An earlier roll's query, ended after the roll again: that roll's consumables are gone, and so is its tally.
    const FWeakObjectPtr* Current = CurrentQueries.Find(this);
    if (QueryInstance && (!Current || Current->Get() != reinterpret_cast<UObject*>(QueryInstance)))
    {
        return;
    }
    // Each consumable on its own point; without the query's points, on the spawner, as many as the roll asks for.
    const TArray<FVector> Locations = QueryInstance ? QueryInstance->GetResultsAsLocations() : TArray<FVector>();
    UWorld* World = GetWorld();
    TStructArray<FFortItemEntry>& Consumables = ConsumablesToSpawn;
    int32_t NextLocation = 0;
    for (int32_t Index = 0; World && Index < Consumables.Num(); ++Index)
    {
        FFortItemEntry& Entry = Consumables[Index];
        UBGAConsumableWrapperItemDefinition* Wrapper = Cast<UBGAConsumableWrapperItemDefinition>(reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition)));
        UClass* ConsumableClass = Wrapper ? static_cast<TAssetSubclassOf<AActor>&>(Wrapper->ConsumableClass).LoadSynchronous() : nullptr;
        if (!ConsumableClass)
        {
            continue;
        }
        // The spawner's call of GetNumberOfConsumablesToSpawn is compiled out of 21.40 too: one number for each item the
        // roll gave, in place of its Count (1 in all of 13.x's Loot_ForagedItem rows), is the best guess. Where the item has
        // no number (its maximum reads below 1), the Count stays.
        const bool bHasNumber = UBGAConsumableWrapperItemDefinition::HasNumberConsumablesToSpawn()
            && static_cast<FScalableFloat&>(Wrapper->MaxNumberConsumablesToSpawn).GetValueAtLevel(0.0f) >= 1.0f;
        const int32_t NumberToSpawn = bHasNumber ? Wrapper->GetNumberOfConsumablesToSpawn() : static_cast<int32_t>(Entry.Count);
        for (int32_t Count = 0; Count < NumberToSpawn; ++Count)
        {
            if (NextLocation >= Locations.Num() && Locations.Num() > 0)
            {
                ++Tally.Unplaced;
                continue;
            }
            FTransform SpawnTransform;
            SpawnTransform.SetLocation(Locations.Num() > 0 ? Locations[NextLocation++] : GetTransform().GetLocation());
            Tally.OnSpawner += Locations.Num() == 0 ? 1 : 0;
            if (bAlignSpawnedActorsToSurface)
            {
                const FVector Location = SpawnTransform.GetLocation();
                FVector Ground;
                FVector Normal(0.0f, 0.0f, 1.0f);
                UObject* GroundActor = nullptr;
                UObject* GroundComponent = nullptr;
                if (UKismetSystemLibrary::LineTraceSingle(this, Location + FVector(0.0f, 0.0f, 50.0f), Location - FVector(0.0f, 0.0f, 100.0f), 0, false, true, Ground, GroundActor, GroundComponent, &Normal))
                {
                    SpawnTransform.Rotation = AlignToSurface(Normal);
                }
            }
            FActorSpawnParameters SpawnParameters;
            SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            AActor* Consumable = World->SpawnActor(ConsumableClass, &SpawnTransform, SpawnParameters);
            if (!Consumable)
            {
                continue;
            }
            Spawned.Actors.Add(FWeakObjectPtr(Consumable));
            ++Tally.Actors;
            ++Tally.ByClass.FindOrAdd(ConsumableClass->GetName());
        }
    }
    LogTallyWhenDone();
#endif
}

DEFINE_FUNCTION(ABGAConsumableSpawner::execOnQueryFinished)
{
    P_GET_OBJECT(UEnvQueryInstanceBlueprintWrapper, Z_Param_QueryInstance);
    P_GET_PROPERTY(UByteProperty, Z_Param_QueryStatus);
    P_FINISH;
    P_NATIVE_BEGIN;
    // A query that ended otherwise than with Success (Failed: no point passed its tests) has no points: the roll goes on
    // the spawner, which the world's tally counts.
    static_cast<ABGAConsumableSpawner*>(Context)->OnQueryFinished(Z_Param_QueryInstance);
    P_NATIVE_END;
}

void ABGAConsumableSpawner::HookNatives()
{
    // OnQueryFinishedEvent calls it on the spawner (a BP_BGACSpawner_C, which has no function of that name) through the
    // class's FuncMap, with FEQSQueryDoneSignature's parameters.
    const UFunction* Signature = StaticClass() && Finder::ResolveClassFunctionMap() ? UEnvQueryInstanceBlueprintWrapper::GetQueryFinishedSignature() : nullptr;
    OnQueryFinishedFunction = Signature ? StaticClass()->AddNativeFunction(L"OnQueryFinished", &execOnQueryFinished, Signature) : nullptr;
}
