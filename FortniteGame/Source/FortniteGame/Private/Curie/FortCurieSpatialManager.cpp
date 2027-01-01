#include "pch.h"
#include "Curie/FortCurieSpatialManager.h"
#include "Building/BuildingSMActor.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Curie/FortCurieManager.h"
#include "Finder.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCurie, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCurie)

// How many of a match's first ignitions and spreads are logged.
static constexpr int32_t LoggedFires = 20;

static bool GetCollidingBounds(const AActor* Actor, FBox& OutBounds)
{
    FVector Origin;
    FVector Extent;
    if (!Actor)
    {
        return false;
    }
    Actor->GetActorBounds(true, Origin, Extent);
    if (Extent.X <= 0.0f && Extent.Y <= 0.0f && Extent.Z <= 0.0f)
    {
        return false;
    }
    OutBounds = FBox(Origin - Extent, Origin + Extent);
    return true;
}

// 14.60 (CL-14786821) moved the managers' config members and the Curie.Fire console variables into this asset. Null before.
static const UFortCurieSettings* GetCurieSettings(const AActor* Actor)
{
    if (!UFortCurieManager::HasCurieSettings() || !UFortCurieSettings::HasManagerConfigs())
    {
        return nullptr;
    }
    const UFortCurieManager* const CurieManager = Cast<UFortCurieManager>(UFortCurieBlueprintFunctionLibrary::GetCurieManager(reinterpret_cast<UObject*>(const_cast<AActor*>(Actor))));
    return CurieManager ? CurieManager->CurieSettings : nullptr;
}

// UFortCurieFirePropagationManager's config DefaultFireBoundsExpansion (13.00's DefaultGame.ini: 30 each way).
static FVector DefaultFireBoundsExpansion(const AActor* Actor)
{
    if (const UFortCurieSettings* const Settings = GetCurieSettings(Actor))
    {
        return Settings->FirePropagationManagerConfig.DefaultFireBoundsExpansion;
    }
    static const UClass* const ManagerClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortCurieFirePropagationManager");
    static UProperty* const Property = ManagerClass ? const_cast<UClass*>(ManagerClass)->FindPropertyByName(FName(L"DefaultFireBoundsExpansion", FNAME_Find)) : nullptr;
    if (!Property || Property->ElementSize != sizeof(FVector))
    {
        return FVector(0.0f, 0.0f, 0.0f);
    }
    return *reinterpret_cast<const FVector*>(reinterpret_cast<const uint8_t*>(const_cast<UClass*>(ManagerClass)->GetDefaultObject()) + Property->GetOffset_ForInternal());
}

bool UFortCurieSpatialManager::GetActorBounds(const AActor* Actor, const UObject* CurieComponent, const FGameplayTag* ElementIdentifier, FBox* OutBounds) const
{
#if WITH_SERVER_CODE
    return OutBounds && GetCollidingBounds(Actor, *OutBounds);
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
static bool GetBuildingsInBounds(const UObject* WorldContextObject, const FBox& Bounds, TArray<AActor*>& OutActors)
{
    TArray<uint8_t> ObjectTypes;
    for (uint8_t ObjectType = 0; ObjectType < 32; ++ObjectType)
    {
        ObjectTypes.Add(ObjectType);
    }
    const TArray<AActor*> Found = UKismetSystemLibrary::BoxOverlapActors(const_cast<UObject*>(WorldContextObject), Bounds.GetCenter(), Bounds.GetExtent(), ObjectTypes,
        ABuildingActor::StaticClass(), TArray<AActor*>());
    for (AActor* const Actor : Found)
    {
        const ABuildingActor* const Building = Cast<ABuildingActor>(reinterpret_cast<UObject*>(Actor));
        if (Building && !Building->bDestroyed)
        {
            OutActors.AddUnique(Actor);
        }
    }
    static int32_t Logged = 0;
    if (Logged < LoggedFires)
    {
        ++Logged;
        const FVector Center = Bounds.GetCenter();
        UE_LOG(LogFortCurie, Log, TEXT("Fire: what burns at (%.0f, %.0f, %.0f) has %d buildings around it"), Center.X, Center.Y, Center.Z, OutActors.Num());
    }
    return OutActors.Num() > 0;
}

static bool CanFireReach(const AActor* Actor, const AActor* OtherActor)
{
    FBox Bounds;
    FBox OtherBounds;
    if (Actor == OtherActor || !GetCollidingBounds(Actor, Bounds) || !GetCollidingBounds(OtherActor, OtherBounds))
    {
        return false;
    }
    const FVector Expansion = DefaultFireBoundsExpansion(Actor);
    const FVector Min = Bounds.Min - Expansion;
    const FVector Max = Bounds.Max + Expansion;
    const bool bReaches = Min.X <= OtherBounds.Max.X && OtherBounds.Min.X <= Max.X && Min.Y <= OtherBounds.Max.Y && OtherBounds.Min.Y <= Max.Y
        && Min.Z <= OtherBounds.Max.Z && OtherBounds.Min.Z <= Max.Z;
    static int32_t Logged = 0;
    if (bReaches && Logged < LoggedFires)
    {
        ++Logged;
        UE_LOG(LogFortCurie, Log, TEXT("Fire: %s burns and can spread to %s"), *Actor->GetName(), *OtherActor->GetName());
    }
    return bReaches;
}

// Everything a fire on Actor can spread to, as 13.00's NotifyElementAttached puts it together from the three members.
static void GetFireNeighbors(const AActor* Actor, TArray<AActor*>& OutActors)
{
    FBox Bounds;
    if (!GetCollidingBounds(Actor, Bounds))
    {
        return;
    }
    const FVector Expansion = DefaultFireBoundsExpansion(Actor);
    TArray<AActor*> Buildings;
    GetBuildingsInBounds(reinterpret_cast<const UObject*>(Actor), FBox(Bounds.Min - Expansion, Bounds.Max + Expansion), Buildings);
    for (AActor* const Building : Buildings)
    {
        if (CanFireReach(Actor, Building))
        {
            OutActors.AddUnique(Building);
        }
    }
}

// 13.20: the neighbours of the actor NotifyElementAttached is handling, from the place that looked for them until the
// place that keeps them. Both run once per call, in that order, on the game thread.
static TArray<AActor*> AttachedNeighbors;

// The value of UFortCurieFirePropagationManager's FireNeighborHandleToSupportingFireMap (unreflected, Epic's names from
// 21.40): for an actor that something next to it burns, how many do (21.40 has a set of them), their connections, their
// weight, and the interact 13.00 begins on it with no magnitude. Tick lights only what has one.
struct FFortFireNeighborData
{
    int32_t NumIgnitedNeighbors = 0;
    int32_t ConnectivityPointSum = 0;
    float UpwardMobilitySum = 0.0f;
    int32_t ZeroMagnitudeInteractHandle = 0;
};
static_assert(sizeof(FFortFireNeighborData) == 0x10);

// 14.20 (CL-14354056): NotifyElementDetached (0x24A5A40) ends the interact at +0x10, and nothing the build kept reads what
// is new at +0xC, where 21.40 has this bool. With an element of the wrong size (0x24 bytes there) the hash chains of the
// build's map break and its Find never ends.
struct FFortFireNeighborData1420
{
    int32_t NumIgnitedNeighbors = 0;
    int32_t ConnectivityPointSum = 0;
    float UpwardMobilitySum = 0.0f;
    bool bHasPendingZeroMagnitudeInteract = false;
    int32_t ZeroMagnitudeInteractHandle = 0;
};
static_assert(sizeof(FFortFireNeighborData1420) == 0x14);

static Finder::FFortCurieSpatialManagerCalls InlinedCalls;
static uintptr_t OriginalAddToFire = 0;
static uintptr_t OriginalEnableTick = 0;
// 15.20: the new fire's actors, from the call that puts the first one in until the entry is complete.
static uint8_t* NewFireActors = nullptr;

// What 13.00's NotifyElementAttached does with each neighbour CanPropagateBetweenActors lets through (0x21BBE0C to
// 0x21BC016), gone from 13.20 with the inlined stub. NotifyElementDetached there still takes both back. Left out: the
// interact without magnitude 13.00 then begins on a neighbour's first fire (0x21BC0B6), which lights nothing.
template <typename FEntry>
static void AddFireNeighborsOfSize(uint8_t* FirePropagationManager, const AActor* Actor, const TArray<AActor*>& Neighbors)
{
    UBuildingStructuralSupportSystem* const StructuralSupportSystem = UBuildingStructuralSupportSystem::GetCurrent(reinterpret_cast<const UObject*>(FirePropagationManager));
    if (!InlinedCalls.UpdateNeighbor || !StructuralSupportSystem)
    {
        return;
    }
    using FIsPlayerBuilt = bool (*)(const void*, const AActor*);
    using FUpdateNeighbor = void (*)(void*, UBuildingStructuralSupportSystem*, FEntry*, AActor*, const AActor*, bool, bool);
    const FIsPlayerBuilt IsPlayerBuilt = reinterpret_cast<FIsPlayerBuilt>(InlinedCalls.IsPlayerBuilt);
    TArray<FObjectKey>& ActorNeighbors = reinterpret_cast<TMap<FObjectKey, TArray<FObjectKey>>*>(FirePropagationManager + InlinedCalls.NeighborsOffset)->FindOrAdd(FObjectKey(reinterpret_cast<const UObject*>(Actor)));
    TMap<FObjectKey, FEntry>& Entries = *reinterpret_cast<TMap<FObjectKey, FEntry>*>(FirePropagationManager + InlinedCalls.NeighborEntriesOffset);
    const bool bPlayerBuilt = IsPlayerBuilt(FirePropagationManager, Actor);
    for (AActor* const Neighbor : Neighbors)
    {
        // Counted in once for each time NotifyElementDetached counts it out.
        const FObjectKey Key(reinterpret_cast<const UObject*>(Neighbor));
        if (ActorNeighbors.Contains(Key))
        {
            continue;
        }
        ActorNeighbors.Add(Key);
        reinterpret_cast<FUpdateNeighbor>(InlinedCalls.UpdateNeighbor)(FirePropagationManager, StructuralSupportSystem, &Entries.FindOrAdd(Key), Neighbor, Actor, true,
            bPlayerBuilt && IsPlayerBuilt(FirePropagationManager, Neighbor));
    }
}

// Whether an entry of the build's has a size Core knows.
static bool HasKnownNeighborEntry()
{
    return InlinedCalls.NeighborEntrySize == static_cast<int32_t>(sizeof(FFortFireNeighborData)) || InlinedCalls.NeighborEntrySize == static_cast<int32_t>(sizeof(FFortFireNeighborData1420));
}

// An entry of another size is left out: Tick then drops the neighbour, and the fire stays where it is.
static void AddFireNeighbors(uint8_t* FirePropagationManager, const AActor* Actor, const TArray<AActor*>& Neighbors)
{
    if (InlinedCalls.NeighborEntrySize == static_cast<int32_t>(sizeof(FFortFireNeighborData)))
    {
        AddFireNeighborsOfSize<FFortFireNeighborData>(FirePropagationManager, Actor, Neighbors);
    }
    else if (InlinedCalls.NeighborEntrySize == static_cast<int32_t>(sizeof(FFortFireNeighborData1420)))
    {
        AddFireNeighborsOfSize<FFortFireNeighborData1420>(FirePropagationManager, Actor, Neighbors);
    }
}
#endif

bool UFortCurieSpatialManager::GetActorsInBounds(const FBox* Bounds, TArray<AActor*>* OutActors) const
{
#if WITH_SERVER_CODE
    return Bounds && Bounds->IsValid && OutActors && GetBuildingsInBounds(this, *Bounds, *OutActors);
#else
    return false;
#endif
}

bool UFortCurieSpatialManager::CanPropagateBetweenActors(const AActor* Actor, const AActor* OtherActor) const
{
#if WITH_SERVER_CODE
    return CanFireReach(Actor, OtherActor);
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
// 13.20 (CL-13777676) inlines the three stubs, so NotifyElementAttached rejects every neighbour and there is no call of
// theirs to redirect. Epic's calls ran at the first of these places; the other three are where the result is used:
//  - NotifyElementAttached's player-built test (0x225C7F5), which chose how to look for neighbours. Its answer is unread;
//  - the move of the neighbours left (always none) into the new fire's entry (0x225D050);
//  - the same for a fire that already burns (0x225CD63). What a fire lights has that fire's fuel, so it joins it here and
//    never gets an entry of its own; Tick looks for the neighbours only of what burnt before the fire reached it;
//  - Tick (0x2267C09), where a building that caught fire brings only the actors attached to it.
// Tick checks every one again before it lights it (Curie container, not burning yet, fuel).
static void HookInlinedCalls(const Finder::FFortCurieSpatialManagerCalls& Calls)
{
    InlinedCalls = Calls;
    const auto IsPlayerBuiltCall = +[](uint8_t* FirePropagationManager, const AActor* Actor)
    {
        AttachedNeighbors.Reset();
        GetFireNeighbors(Actor, AttachedNeighbors);
        AddFireNeighbors(FirePropagationManager, Actor, AttachedNeighbors);
        return false;
    };
    const auto MoveNeighborsCall = +[](TArray<AActor*>* Neighbors, TArray<AActor*>* Found)
    {
        *Neighbors = MoveTemp(*Found);
        for (AActor* const Actor : AttachedNeighbors)
        {
            Neighbors->AddUnique(Actor);
        }
        AttachedNeighbors.Reset();
        return Neighbors;
    };
    // TSparseArray::AddUninitialized on the fire's actors, once for each fire the actor joins. The build then goes through
    // its own list (always empty). Tick drops a neighbour that is in the fire already.
    const auto AddToFireCall = +[](uint8_t* FireActors, void* Allocation)
    {
        void* const Result = reinterpret_cast<void* (*)(void*, void*)>(OriginalAddToFire)(FireActors, Allocation);
        TArray<AActor*>& Pending = *reinterpret_cast<TArray<AActor*>*>(FireActors + InlinedCalls.PendingFromActors);
        for (AActor* const Actor : AttachedNeighbors)
        {
            Pending.AddUnique(Actor);
        }
        return Result;
    };
    // The build frees and replaces the new fire's list right after this, so its neighbours go in at the tick's call.
    const auto AddToNewFireCall = +[](uint8_t* FireActors, void* Allocation)
    {
        NewFireActors = FireActors;
        return reinterpret_cast<void* (*)(void*, void*)>(OriginalAddToFire)(FireActors, Allocation);
    };
    const auto EnableTickCall = +[](void* TickFunction, bool bInEnabled)
    {
        if (uint8_t* const FireActors = std::exchange(NewFireActors, nullptr))
        {
            TArray<AActor*>& Pending = *reinterpret_cast<TArray<AActor*>*>(FireActors + InlinedCalls.PendingFromActors);
            for (AActor* const Actor : AttachedNeighbors)
            {
                Pending.AddUnique(Actor);
            }
            AttachedNeighbors.Reset();
        }
        reinterpret_cast<void (*)(void*, bool)>(OriginalEnableTick)(TickFunction, bInEnabled);
    };
    // Returns by value: the caller hands over uninitialized memory for the array and frees it.
    const auto GetAttachedActorsCall = +[](const ABuildingSMActor* Building, void* Result)
    {
        TArray<AActor*>* const Actors = new (Result) TArray<AActor*>();
        for (ABuildingActor* const Attached : Building->GetAttachedBuildingActors())
        {
            Actors->Add(reinterpret_cast<AActor*>(Attached));
        }
        GetFireNeighbors(reinterpret_cast<const AActor*>(Building), *Actors);
        return Actors;
    };
    const bool bFind = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorsInBounds (fire's NotifyElementAttached, inlined)", Calls.IsPlayerBuiltAttached, reinterpret_cast<void*>(IsPlayerBuiltCall));
    OriginalAddToFire = Calls.AddToFireAttached ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Calls.AddToFireAttached), 1, 5) : 0;
    OriginalEnableTick = Calls.EnableTickAttached ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Calls.EnableTickAttached), 1, 5) : 0;
    const bool bKeep = OriginalEnableTick
        ? Hooks::RedirectCall(L"UFortCurieFirePropagationManager::NotifyElementAttached's new fire", Calls.AddToNewFireAttached, reinterpret_cast<void*>(AddToNewFireCall))
            && Hooks::RedirectCall(L"UFortCurieFirePropagationManager::NotifyElementAttached's neighbours", Calls.EnableTickAttached, reinterpret_cast<void*>(EnableTickCall))
        : Hooks::RedirectCall(L"UFortCurieFirePropagationManager::NotifyElementAttached's neighbours", Calls.MoveNeighborsAttached, reinterpret_cast<void*>(MoveNeighborsCall));
    const bool bJoin = OriginalAddToFire
        && Hooks::RedirectCall(L"UFortCurieFirePropagationManager::NotifyElementAttached's neighbours (joined fire)", Calls.AddToFireAttached, reinterpret_cast<void*>(AddToFireCall));
    const bool bTick = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorsInBounds (fire's Tick, inlined)", Calls.GetAttachedActorsTick, reinterpret_cast<void*>(GetAttachedActorsCall));
    if (Calls.UpdateNeighbor && !HasKnownNeighborEntry())
    {
        Log::Error(L"Fire: this build's entry for a neighbour of a fire is 0x{:X} bytes, a size Core doesn't know: fire doesn't spread between buildings", Calls.NeighborEntrySize);
    }
    else if (bFind && bKeep && bJoin && bTick && Calls.UpdateNeighbor)
    {
        Log::Info(L"Fire: a burning building finds the buildings around it again (UFortCurieSpatialManager's stripped members, inlined on this build)");
    }
    else
    {
        Log::Error(L"Fire: UFortCurieSpatialManager's inlined members are not all restored (find {}, keep {}, join {}, tick {}), fire doesn't spread as it should", bFind, bKeep, bJoin, bTick);
    }
}
#endif

void UFortCurieSpatialManager::HookCalls()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    bHooked = true;
    if (UFortCurieFirePropagationManager::OwnsGrass())
    {
        UFortCurieFirePropagationManager::HookCalls();
        return;
    }
    Finder::FFortCurieSpatialManagerCalls Calls;
    if (!Finder::ResolveFortCurieSpatialManagerLive(Calls))
    {
        return;
    }
    if (Calls.IsPlayerBuiltAttached)
    {
        HookInlinedCalls(Calls);
        return;
    }
    const auto GetActorBoundsCall = +[](const UFortCurieSpatialManager* This, const AActor* Actor, const UObject* CurieComponent, const FGameplayTag* ElementIdentifier, FBox* OutBounds)
    {
        return This->GetActorBounds(Actor, CurieComponent, ElementIdentifier, OutBounds);
    };
    const auto GetActorsInBoundsCall = +[](const UFortCurieSpatialManager* This, const FBox* Bounds, TArray<AActor*>* OutActors)
    {
        return This->GetActorsInBounds(Bounds, OutActors);
    };
    const auto CanPropagateCall = +[](const UFortCurieSpatialManager* This, const AActor* Actor, const AActor* OtherActor)
    {
        return This->CanPropagateBetweenActors(Actor, OtherActor);
    };
    const bool bBounds = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorBounds", Calls.GetActorBounds, reinterpret_cast<void*>(GetActorBoundsCall));
    const bool bAttached = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorsInBounds (fire's NotifyElementAttached)", Calls.GetActorsInBoundsAttached, reinterpret_cast<void*>(GetActorsInBoundsCall));
    const bool bTick = Hooks::RedirectCall(L"UFortCurieSpatialManager::GetActorsInBounds (fire's Tick)", Calls.GetActorsInBoundsTick, reinterpret_cast<void*>(GetActorsInBoundsCall));
    const bool bCanPropagate = Hooks::RedirectCall(L"UFortCurieSpatialManager::CanPropagateBetweenActors", Calls.CanPropagateBetweenActors, reinterpret_cast<void*>(CanPropagateCall));
    if (bBounds && bAttached && bTick && bCanPropagate)
    {
        Log::Info(L"Fire: a burning building finds the buildings around it again (UFortCurieSpatialManager's three stripped members)");
    }
    else
    {
        Log::Error(L"Fire: UFortCurieSpatialManager's stripped members are not all restored (bounds {}, attached {}, tick {}, propagate {}), fire doesn't spread as it should", bBounds, bAttached,
            bTick, bCanPropagate);
    }
#endif
}

UObject* UFortCurieBlueprintFunctionLibrary::GetCurieManager(UObject* WorldContextObject)
{
    UFunction* const Function = FindStaticFunction_GetCurieManager();
    Reflection::FParams Params(Function, true);
    if (!Function || !WorldContextObject || !Params.Set(L"WorldContextObject", WorldContextObject) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return nullptr;
    }
    return Params.Take<UObject*>(L"ReturnValue");
}

UObject* UFortCurieBlueprintFunctionLibrary::GetCurieComponentFromActor(AActor* Actor, bool bCreateIfNecessary)
{
    UFunction* const Function = FindStaticFunction_GetCurieComponentFromActor();
    Reflection::FParams Params(Function, true);
    if (!Function || !Actor || !Params.Set(L"Actor", Actor) || !Params.Set(L"bCreateIfNecessary", bCreateIfNecessary) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return nullptr;
    }
    return Params.Take<UObject*>(L"ReturnValue");
}

bool UFortCurieBlueprintFunctionLibrary::HasCurieElementAttached(AActor* Actor, const FGameplayTag& ElementIdentifier)
{
    UFunction* const Function = FindStaticFunction_HasCurieElementAttached();
    Reflection::FParams Params(Function, true);
    return Function && Actor && Params.Set(L"Actor", Actor) && Params.Set(L"ElementIdentifier", ElementIdentifier) && Params.Call(StaticClass()->GetDefaultObject()) && Params.Take<bool>(L"ReturnValue");
}

bool UFortCurieBlueprintFunctionLibrary::ExecuteEndFireInteract(UObject* WorldContextObject, AActor* Target, int32_t InteractHandle)
{
    UFunction* const Function = FindStaticFunction_ExecuteEndFireInteract();
    Reflection::FParams Params(Function, true);
    if (!Function || !WorldContextObject || !Params.Set(L"WorldContextObject", WorldContextObject) || !Params.Set(L"Target", Target) || !Params.Set(L"InteractHandle", InteractHandle)
        || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return false;
    }
    return Params.Take<bool>(L"ReturnValue");
}

static Finder::FFortCurieLandscapeFire LandscapeFire;

// A building on burning grass: its one interaction with the fire, for as long as any of the areas burns.
struct FFortCurieLandscapeFireOverlap
{
    TWeakObjectPtr<AActor> Building;
    int32_t InteractHandle = 0;
    TArray<int32_t> ElementSources;
};
static TArray<FFortCurieLandscapeFireOverlap> LandscapeFireOverlaps;

// Grass that caught fire during this tick of the grass grid. Its buildings wait for the timer manager's next tick: one
// that catches fire at once lights grass itself (NotifyActorIgnited), and the grid is still walking its cells.
struct FFortCurieIgnitedGrass
{
    TWeakObjectPtr<UFortCurieSpatialManager> SpatialManager;
    FBox Bounds;
    int32_t ElementSource = 0;
    FGameplayTag FireTag;
    TSharedPtr<FFortCurieFirePropagationData> PropagationData;
};
static TArray<FFortCurieIgnitedGrass> IgnitedGrass;

static int32_t GetSpatialManagerMemberOffset(const wchar_t* Name)
{
    UProperty* const Property = UFortCurieSpatialManager::StaticClass()->FindPropertyByName(FName(Name, FNAME_Find));
    return Property ? Property->GetOffset_ForInternal() : 0;
}

UFortCurieSpatialManager* UFortCurieSpatialManager::FromElementSpatialGrid(uint8_t* ElementSpatialGrid)
{
    static const int32_t Offset = GetSpatialManagerMemberOffset(L"ElementSpatialGrid");
    return reinterpret_cast<UFortCurieSpatialManager*>(ElementSpatialGrid - Offset);
}

UFortCurieSpatialManager* FFortCurieGrassGrid::GetSpatialManager() const
{
    static const int32_t Offset = GetSpatialManagerMemberOffset(L"GrassGrid");
    return reinterpret_cast<UFortCurieSpatialManager*>(reinterpret_cast<uintptr_t>(this) - Offset);
}

// 21.40 has this at the end of UFortCurieFirePropagationManager::NotifyCurieElementAttached: the actor's fire bounds go to
// IgniteGrassInBounds with the actor's own propagation data. 13.x's stripped body also names the collision profile
// FortSupplyDropGroundTrace (likely a trace for the ground below the actor); IgniteGrassInBounds only lights grass whose
// surface is inside the bounds, so an actor above the ground lights none without it.
// 13.20's own bug, kept: IgniteGrassInBounds skips a cell when the hit just above its grass is another actor than the
// burning one (0x225A396), and that map's PlayableBoundsVolume (a TriggerVolume over the whole island, not in 13.00's) is a
// hit in every cell. So a burning wall lights no grass there; an actor right above a cell's middle still does. 21.40 leaves
// AVolume hits out (HandleRootLandscapeCellTraceCompleted).
void FFortCurieGrassGrid::NotifyActorIgnited(AActor* Actor, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
#if WITH_SERVER_CODE
    FBox Bounds;
    if (!PropagationData.IsValid() || !GetCollidingBounds(Actor, Bounds))
    {
        return;
    }
    const FVector Expansion = DefaultFireBoundsExpansion(Actor);
    const FBox FireBounds(Bounds.Min - Expansion, Bounds.Max + Expansion);
    // Nothing the build kept reads this delay, so it was this function's.
    static const IConsoleVariable* const InitialDelayVariable = IConsoleManager::Get().FindConsoleVariable(L"Curie.Fire.GrassFireInitialPropagationDelay");
    const UFortCurieSettings* const Settings = GetCurieSettings(Actor);
    const float InitialDelay = InitialDelayVariable ? InitialDelayVariable->GetFloat() : Settings ? Settings->SpatialManagerConfig.GrassFireInitialPropagationDelay : 0.0f;
    using FIgniteGrassInBounds = void (*)(FFortCurieGrassGrid*, const FBox*, AActor*, const TSharedPtr<FFortCurieFirePropagationData>*, float);
    reinterpret_cast<FIgniteGrassInBounds>(LandscapeFire.IgniteGrassInBounds)(this, &FireBounds, Actor, &PropagationData, InitialDelay);
    static int32_t Logged = 0;
    if (Logged < LoggedFires)
    {
        ++Logged;
        UE_LOG(LogFortCurie, Log, TEXT("Fire: %s burns and lights the grass around it"), *Actor->GetName());
    }
#endif
}

// 21.40 adds the building to the neighbours the grass's fire can spread to. 13.x interacts with it instead, with
// Curie.Fire.LandscapePropagationApplicationMagnitude ("The interact magnitude for landscape to building actor
// propagation."), as its spatial manager's Tick still does for the actors it tracks (0x21F3460). The parameters carry the
// grass's propagation data, so what it lights burns the same fire's fuel.
void UFortCurieFirePropagationManager::NotifyBuildingBeganLandscapeFireOverlap(AActor* Building, int32_t ElementSource, const FGameplayTag* FireTag,
    const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
#if WITH_SERVER_CODE
    FFortCurieLandscapeFireOverlap* const Known = LandscapeFireOverlaps.FindByPredicate([Building](const FFortCurieLandscapeFireOverlap& Overlap) { return Overlap.Building.Get() == Building; });
    if (Known)
    {
        Known->ElementSources.AddUnique(ElementSource);
        return;
    }
    UObject* const CurieManager = UFortCurieBlueprintFunctionLibrary::GetCurieManager(reinterpret_cast<UObject*>(Building));
    UObject* const Component = CurieManager ? UFortCurieBlueprintFunctionLibrary::GetCurieComponentFromActor(Building, true) : nullptr;
    // UCurieComponent's container handle (+0xB0) isn't reflected; it is the member before Identifier (+0xB8).
    const UProperty* const Identifier = Component ? Component->GetClass()->FindPropertyByName(FName(L"Identifier", FNAME_Find)) : nullptr;
    const int32_t* const ContainerHandle = Identifier ? reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(Component) + Identifier->GetOffset_ForInternal() - 8) : nullptr;
    if (!ContainerHandle || !*ContainerHandle)
    {
        return;
    }
    // What burns already isn't lit again, as in the fire manager's own Tick.
    UFunction* const HasElementAttached = Component->FindFunction(FName(L"HasElementAttached", FNAME_Find));
    Reflection::FParams Params(HasElementAttached, true);
    if (!HasElementAttached || !Params.Set(L"ElementIdentifier", *FireTag) || !Params.Call(Component) || Params.Take<bool>(L"ReturnValue"))
    {
        return;
    }

    // Epic's TFunctionRef: the function, then what it captured (the propagation data; from 14.60 the magnitude after it).
    struct FInitializeParams
    {
        void* Function;
        const void* Captures;
    };
    struct FCaptures
    {
        const TSharedPtr<FFortCurieFirePropagationData>* PropagationData;
        float Magnitude;
    };
    const UFortCurieSettings* const Settings = GetCurieSettings(Building);
    const FCaptures Capture{ &PropagationData, Settings ? Settings->SpatialManagerConfig.FireLandscapePropagationApplicationMagnitude : 0.0f };
    const FInitializeParams InitializeParams{ LandscapeFire.InitializeLandscapeInteractParams, &Capture };
    const uintptr_t Data = reinterpret_cast<uintptr_t>(PropagationData.Get());
    TSharedPtr<const uint8_t> InteractParams;
    // The propagation data starts with the two shared pointers the call takes: the instigator and the effects.
    if (LandscapeFire.bInteractParamsTakeSource)
    {
        const int32_t SourceContainerHandle = 0;
        CallVirtual<void*>(CurieManager, LandscapeFire.CreateInteractParamsIndex, &InteractParams, ContainerHandle, FireTag, reinterpret_cast<const void*>(Data), reinterpret_cast<const void*>(Data + 0x10),
            &SourceContainerHandle, &InitializeParams);
    }
    else
    {
        CallVirtual<void*>(CurieManager, LandscapeFire.CreateInteractParamsIndex, &InteractParams, ContainerHandle, FireTag, reinterpret_cast<const void*>(Data), reinterpret_cast<const void*>(Data + 0x10),
            &InitializeParams);
    }
    if (!InteractParams.IsValid())
    {
        return;
    }
    using FBeginInteract = void* (*)(UObject*, int32_t*, const int32_t*, const FGameplayTag*, const TSharedPtr<const uint8_t>*);
    int32_t InteractHandle = 0;
    reinterpret_cast<FBeginInteract>(LandscapeFire.BeginInteract)(CurieManager, &InteractHandle, ContainerHandle, FireTag, &InteractParams);
    if (!InteractHandle)
    {
        return;
    }
    FFortCurieLandscapeFireOverlap Overlap;
    Overlap.Building = Building;
    Overlap.InteractHandle = InteractHandle;
    Overlap.ElementSources.Add(ElementSource);
    LandscapeFireOverlaps.Add(MoveTemp(Overlap));
    static int32_t Logged = 0;
    if (Logged < LoggedFires)
    {
        ++Logged;
        UE_LOG(LogFortCurie, Log, TEXT("Fire: burning grass reaches %s"), *Building->GetName());
    }
#endif
}

void UFortCurieFirePropagationManager::NotifyBuildingEndedLandscapeFireOverlap(int32_t ElementSource)
{
#if WITH_SERVER_CODE
    IgnitedGrass.RemoveAll([ElementSource](const FFortCurieIgnitedGrass& Grass) { return Grass.ElementSource == ElementSource; });
    for (int32_t Index = LandscapeFireOverlaps.Num() - 1; Index >= 0; --Index)
    {
        FFortCurieLandscapeFireOverlap& Overlap = LandscapeFireOverlaps[Index];
        AActor* const Building = Overlap.Building.Get();
        Overlap.ElementSources.RemoveAll([ElementSource](int32_t Source) { return Source == ElementSource; });
        if (Building && Overlap.ElementSources.Num() > 0)
        {
            continue;
        }
        const int32_t InteractHandle = Overlap.InteractHandle;
        LandscapeFireOverlaps.RemoveAtSwap(Index);
        if (Building)
        {
            UFortCurieBlueprintFunctionLibrary::ExecuteEndFireInteract(reinterpret_cast<UObject*>(Building), Building, InteractHandle);
        }
    }
#endif
}

#if WITH_SERVER_CODE
static void NotifyBuildingsOnIgnitedGrass()
{
    const TArray<FFortCurieIgnitedGrass> Ignited = MoveTemp(IgnitedGrass);
    IgnitedGrass.Reset();
    for (const FFortCurieIgnitedGrass& Grass : Ignited)
    {
        const UFortCurieSpatialManager* const SpatialManager = Grass.SpatialManager.Get();
        TArray<AActor*> Buildings;
        if (!SpatialManager || !SpatialManager->GetActorsInBounds(&Grass.Bounds, &Buildings))
        {
            continue;
        }
        for (AActor* const Building : Buildings)
        {
            UFortCurieFirePropagationManager::NotifyBuildingBeganLandscapeFireOverlap(Building, Grass.ElementSource, &Grass.FireTag, Grass.PropagationData);
        }
    }
}

// NotifyActorIgnited's kept checks found the ignited actor's material to light grass (or that it has none).
static bool bShouldIgniteLandscapeGrass = false;

// The area ProcessLocationToIgnite just added, for the stripped block right after.
static FFortCurieIgnitedGrass NewFireArea;
#endif

void UFortCurieSpatialManager::HookLandscapeFireCalls()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    bHooked = true;
    if (UFortCurieFirePropagationManager::OwnsGrass() || !Finder::ResolveFortCurieLandscapeFireLive(LandscapeFire))
    {
        return;
    }
    using FNotifyActorIgnited = void (*)(FFortCurieGrassGrid*, AActor*, const TSharedPtr<FFortCurieFirePropagationData>*, UObject*);
    using FAddElementEffectArea = int32_t* (*)(uint8_t*, int32_t*, const FBox*, const FGameplayTag*, const TSharedPtr<FFortCurieFirePropagationData>*);
    using FFindElementEffectArea = void* (*)(uint8_t*, const int32_t*);
    static FNotifyActorIgnited NotifyActorIgnited = nullptr;
    static FAddElementEffectArea AddElementEffectArea = nullptr;
    static FFindElementEffectArea FindElementEffectArea = nullptr;
    NotifyActorIgnited = reinterpret_cast<FNotifyActorIgnited>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(LandscapeFire.NotifyActorIgnitedCall), 1, 5));
    AddElementEffectArea = reinterpret_cast<FAddElementEffectArea>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(LandscapeFire.AddElementEffectAreaCall), 1, 5));
    FindElementEffectArea = reinterpret_cast<FFindElementEffectArea>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(LandscapeFire.FindElementEffectAreaCalls[0]), 1, 5));

    const auto NotifyActorIgnitedCall = +[](FFortCurieGrassGrid* This, AActor* Actor, const TSharedPtr<FFortCurieFirePropagationData>* PropagationData, UObject* CurieComponent)
    {
        bShouldIgniteLandscapeGrass = false;
        NotifyActorIgnited(This, Actor, PropagationData, CurieComponent);
        if (bShouldIgniteLandscapeGrass)
        {
            bShouldIgniteLandscapeGrass = false;
            This->NotifyActorIgnited(Actor, *PropagationData);
        }
    };
    // What the build calls there is FFortGameplayTags::Get, whose result nothing reads.
    const auto ShouldIgniteLandscapeCall = +[]() -> void*
    {
        bShouldIgniteLandscapeGrass = true;
        return nullptr;
    };
    // The new area itself. Epic's stripped block after it was 21.40's GetBuildingActorsInElementVolume(area) and
    // UFortCurieFirePropagationManager::NotifyBuildingBeganLandscapeFireOverlap for each building. All the build kept of it
    // is the tag test below, which gets two tags and not the area: its handle and bounds are locals of
    // ProcessLocationToIgnite, no stripped call takes them, and no delegate tells of a new area. So this call, which has
    // both, runs as it is and leaves them for the test.
    const auto AddElementEffectAreaCall = +[](uint8_t* This, int32_t* Result, const FBox* Bounds, const FGameplayTag* ElementTag, const TSharedPtr<FFortCurieFirePropagationData>* PropagationData)
    {
        int32_t* const Handle = AddElementEffectArea(This, Result, Bounds, ElementTag, PropagationData);
        static const int32_t Offset = GetSpatialManagerMemberOffset(L"ElementSpatialGrid");
        NewFireArea.SpatialManager = reinterpret_cast<UFortCurieSpatialManager*>(This - Offset);
        NewFireArea.Bounds = *Bounds;
        NewFireArea.ElementSource = *Result;
        NewFireArea.FireTag = *ElementTag;
        NewFireArea.PropagationData = *PropagationData;
        return Handle;
    };
    // FGameplayTag::MatchesTag(FireTag, FireTag), whose answer only led to the stripped block.
    const auto IsFireAreaCall = +[](const FGameplayTag*, const FGameplayTag*)
    {
        const UFortCurieSpatialManager* const SpatialManager = NewFireArea.SpatialManager.Get();
        UWorld* const World = SpatialManager ? SpatialManager->GetWorld() : nullptr;
        if (World && NewFireArea.ElementSource && NewFireArea.PropagationData.IsValid())
        {
            // A world that ended before its timer's tick left its areas here, and its timer went with it.
            IgnitedGrass.RemoveAll([SpatialManager](const FFortCurieIgnitedGrass& Grass) { return Grass.SpatialManager.Get() != SpatialManager; });
            const bool bFirst = IgnitedGrass.Num() == 0;
            IgnitedGrass.Add(MoveTemp(NewFireArea));
            if (bFirst)
            {
                World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([]() { NotifyBuildingsOnIgnitedGrass(); }));
            }
        }
        NewFireArea = FFortCurieIgnitedGrass();
        return false;
    };
    // TickGrassFireBurnout and ExtinguishGrassInBounds, before they remove a cell's area: the start of Epic's stripped
    // block (21.40: UFortCurieFirePropagationManager::NotifyBuildingEndedLandscapeFireOverlap). Its answer only led there.
    const auto FindElementEffectAreaCall = +[](uint8_t* This, const int32_t* Handle)
    {
        void* const Area = FindElementEffectArea(This, Handle);
        if (Area)
        {
            UFortCurieFirePropagationManager::NotifyBuildingEndedLandscapeFireOverlap(*Handle);
        }
        return Area;
    };
    const bool bIgnited = Hooks::RedirectCall(L"FFortCurieGrassGrid::NotifyActorIgnited's grass test", LandscapeFire.ShouldIgniteLandscapeCall, reinterpret_cast<void*>(ShouldIgniteLandscapeCall))
        && Hooks::RedirectCall(L"FFortCurieGrassGrid::NotifyActorIgnited", LandscapeFire.NotifyActorIgnitedCall, reinterpret_cast<void*>(NotifyActorIgnitedCall));
    // The ends first: an area must never burn with nothing to end its buildings' interactions.
    const bool bEnds = Hooks::RedirectCall(L"FFortCurieGrassGrid's ended area (first)", LandscapeFire.FindElementEffectAreaCalls[0], reinterpret_cast<void*>(FindElementEffectAreaCall))
        && Hooks::RedirectCall(L"FFortCurieGrassGrid's ended area (second)", LandscapeFire.FindElementEffectAreaCalls[1], reinterpret_cast<void*>(FindElementEffectAreaCall));
    const bool bBegins = bEnds && Hooks::RedirectCall(L"FFortCurieGrassGrid::ProcessLocationToIgnite's new area", LandscapeFire.AddElementEffectAreaCall, reinterpret_cast<void*>(AddElementEffectAreaCall))
        && Hooks::RedirectCall(L"FFortCurieGrassGrid::ProcessLocationToIgnite's buildings", LandscapeFire.IsFireAreaCall, reinterpret_cast<void*>(IsFireAreaCall));
    if (bIgnited && bBegins)
    {
        Log::Info(L"Fire: burning buildings light the grass around them and burning grass the buildings on it again (FFortCurieGrassGrid's stripped parts)");
    }
    else
    {
        Log::Error(L"Fire: FFortCurieGrassGrid's stripped parts are not all restored (from buildings {}, to buildings {}), fire doesn't spread as it should", bIgnited, bBegins);
    }
#endif
}
