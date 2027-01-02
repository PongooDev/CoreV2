#include "pch.h"
#include "Curie/FortCurieFirePropagationManager.h"
#include "Building/BuildingSMActor.h"
#include "Curie/FortCurieManager.h"
#include "Curie/FortCurieSpatialManager.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ObjectLayout.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortCurieFirePropagationManager, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortCurieFirePropagationManager)

// How many of a match's first spreads of each kind are logged.
static constexpr int32_t LoggedSpreads = 20;

// 15.50+: the value of FireNeighborHandleToSupportingFireMap, 21.40's FFortFireNeighborData. FortCurieSpatialManager.cpp has
// the smaller ones of 13.00 to 15.30.
struct FFortFireNeighborEntry
{
    int32_t ConnectivityPointSum = 0;
    float UpwardMobilitySum = 0.0f;
    bool bHasPendingZeroMagnitudeInteract = false;
    int32_t ZeroMagnitudeInteractHandle = 0;
    TSet<FObjectKey> IgnitedNeighbors;
    TSet<int32_t> IgnitedNeighborLandscapeAreas;
};
static_assert(sizeof(FFortFireNeighborEntry) == 0xB0);

// 21.40's TTuple<FCurieContainerHandle, TSharedRef<FCurieInteractParams>>; ProcessPendingZeroMagnitudeInteracts (0x27FC700)
// begins them.
struct FPendingZeroMagnitudeInteract
{
    FObjectKey Neighbor;
    TSharedPtr<uint8_t> InteractParams;
};
static_assert(sizeof(FPendingZeroMagnitudeInteract) == 0x18);

static Finder::FFortCurieFirePropagation FirePropagation;

#if WITH_SERVER_CODE
template <typename T>
static T& GetUnreflectedMember(UFortCurieFirePropagationManager* Manager, ptrdiff_t Offset)
{
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(Manager) + Offset);
}

static TMap<FObjectKey, FFortFireNeighborEntry>& GetFireNeighborToSupportingFireMap(UFortCurieFirePropagationManager* Manager)
{
    return GetUnreflectedMember<TMap<FObjectKey, FFortFireNeighborEntry>>(Manager, FirePropagation.NeighborDataOffset);
}

static UFortCurieManager* GetFortCurieManager(const UObject* WorldContextObject)
{
    return Cast<UFortCurieManager>(UFortCurieBlueprintFunctionLibrary::GetCurieManager(const_cast<UObject*>(WorldContextObject)));
}

// 16.20 on: what IsCurieParticipant (0x14C0AC8) and GetFirePropagationFuelCost (0x4839120) take for the entity. Core's name.
struct FCurieParticipantInfo
{
    uint8_t EntityType = 0;
    FGameplayTag EntityTag;
};

static bool IsCurieParticipant(const UObject* Object, uint8_t& OutEntityType, FGameplayTag& OutEntityTag)
{
    if (FirePropagation.FindOrCreateContainerHandle)
    {
        FCurieParticipantInfo Info;
        const bool bParticipant = reinterpret_cast<bool (*)(const UObject*, FCurieParticipantInfo*)>(FirePropagation.IsCurieParticipant)(Object, &Info);
        OutEntityType = Info.EntityType;
        OutEntityTag = Info.EntityTag;
        return bParticipant;
    }
    return reinterpret_cast<bool (*)(const UObject*, uint8_t*, FGameplayTag*)>(FirePropagation.IsCurieParticipant)(Object, &OutEntityType, &OutEntityTag);
}

// UCurieComponent's container handle (15.50: +0xB0) isn't reflected; it is the member before Identifier (+0xB8).
static const int32_t* GetContainerHandle(const UObject* CurieComponent)
{
    const UProperty* const Identifier = CurieComponent ? CurieComponent->GetClass()->FindPropertyByName(FName(L"Identifier", FNAME_Find)) : nullptr;
    return Identifier ? reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(CurieComponent) + Identifier->GetOffset_ForInternal() - 8) : nullptr;
}

// The actor's container, made when it has none; 0 for an actor that takes part in nothing.
static int32_t FindOrCreateContainerHandle(UFortCurieManager* CurieManager, AActor* Actor)
{
    if (FirePropagation.FindOrCreateContainerHandle)
    {
        int32_t ContainerHandle = 0;
        reinterpret_cast<int32_t* (*)(UFortCurieManager*, int32_t*, AActor*)>(FirePropagation.FindOrCreateContainerHandle)(CurieManager, &ContainerHandle, Actor);
        return ContainerHandle;
    }
    const int32_t* const ContainerHandle = GetContainerHandle(UFortCurieBlueprintFunctionLibrary::GetCurieComponentFromActor(Actor, true));
    return ContainerHandle ? *ContainerHandle : 0;
}

static float GetFirePropagationFuelCost(const UFortCurieFirePropagationManager* Manager, uint8_t EntityType, const FGameplayTag& EntityTag)
{
    if (FirePropagation.FindOrCreateContainerHandle)
    {
        const FCurieParticipantInfo Info{ EntityType, EntityTag };
        return reinterpret_cast<float (*)(const UFortCurieFirePropagationManager*, const FCurieParticipantInfo*)>(FirePropagation.GetFirePropagationFuelCost)(Manager, &Info);
    }
    return reinterpret_cast<float (*)(const UFortCurieFirePropagationManager*, uint8_t, const FGameplayTag*)>(FirePropagation.GetFirePropagationFuelCost)(Manager, EntityType, &EntityTag);
}

static bool HasElementAttached(UObject* CurieComponent, const FGameplayTag& ElementIdentifier)
{
    UFunction* const Function = CurieComponent->FindFunction(FName(L"HasElementAttached", FNAME_Find));
    Reflection::FParams Params(Function, true);
    return Function && Params.Set(L"ElementIdentifier", ElementIdentifier) && Params.Call(CurieComponent) && Params.Take<bool>(L"ReturnValue");
}
#endif

bool UFortCurieFirePropagationManager::OwnsGrass()
{
    static const bool bOwnsGrass = !Finder::StringRefs(L"UFortCurieFirePropagationManager::NotifyFireAttached").empty();
    return bOwnsGrass;
}

UProperty* UFortCurieFirePropagationManager::FindActiveActorFiresProperty()
{
    UProperty* const Property = StaticClass()->FindPropertyByName(FName(L"ActiveActorFires", FNAME_Find));
    return Property ? Property : StaticClass()->FindPropertyByName(FName(L"ActiveFires", FNAME_Find));
}

// Not a DefineUProperty: an entry's sets can't be copied, which its setter does.
TArray<FFortCurieActorFireEntry>& UFortCurieFirePropagationManager::GetActiveActorFires()
{
    static const int32_t Offset = FindActiveActorFiresProperty()->GetOffset_ForInternal();
    return *reinterpret_cast<TArray<FFortCurieActorFireEntry>*>(reinterpret_cast<uint8_t*>(this) + Offset);
}

int32_t FFortCurieActorFireEntry::TakeInteractHandle(const FObjectKey& Neighbor, int32_t NeighborContainerHandle)
{
    int32_t TakenHandle = 0;
    const auto Take = [&TakenHandle](auto& HandleMap, const auto& Key)
    {
        if (const int32_t* const InteractHandle = HandleMap.Find(Key))
        {
            TakenHandle = *InteractHandle;
            HandleMap.Remove(Key);
        }
    };
    if (FirePropagation.ElementContainerHandleOffset)
    {
        Take(reinterpret_cast<TMap<int32_t, int32_t>&>(NeighborToInteractHandleMap), NeighborContainerHandle);
    }
    else
    {
        Take(NeighborToInteractHandleMap, Neighbor);
    }
    return TakenHandle;
}

bool UFortCurieFirePropagationManager::DoesActorRegisterWithStructuralGrid(const AActor* Actor)
{
    const ABuildingSMActor* const Building = Cast<ABuildingSMActor>(const_cast<AActor*>(Actor));
    return Building && Building->bRegisterWithStructuralGrid && !Building->bIsForPreviewing;
}

void UFortCurieFirePropagationManager::NotifyBuildingBeganActorFireOverlap(ABuildingActor* Building, AActor* ElementSource, int32_t SourceContainerHandle,
    const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
#if WITH_SERVER_CODE
    uint8_t EntityType = 0;
    FGameplayTag EntityTag;
    const UWorld* const World = GetWorld();
    if (!PropagationData.IsValid() || !Building || !ElementSource || Building == ElementSource || Building->bDestroyed || !World || !IsCurieParticipant(Building, EntityType, EntityTag))
    {
        return;
    }
    using FUpdateFireNeighborData = uint8_t (*)(UFortCurieFirePropagationManager*, AActor*, AActor*, bool, bool);
    // 16.30 on (0x2EA3370): the source's container too, which the neighbour's entry keeps instead of the actor.
    using FUpdateContainerFireNeighborData = uint8_t (*)(UFortCurieFirePropagationManager*, AActor*, AActor*, int32_t, bool, bool);
    const bool bStructural = DoesActorRegisterWithStructuralGrid(ElementSource) && DoesActorRegisterWithStructuralGrid(Building);
    const uint8_t Update = FirePropagation.ElementContainerHandleOffset
        ? reinterpret_cast<FUpdateContainerFireNeighborData>(FirePropagation.UpdateFireNeighborData)(this, Building, ElementSource, SourceContainerHandle, true, bStructural)
        : reinterpret_cast<FUpdateFireNeighborData>(FirePropagation.UpdateFireNeighborData)(this, Building, ElementSource, true, bStructural);
    if (!Update)
    {
        return;
    }
    const FObjectKey SourceKey(ElementSource);
    GetUnreflectedMember<TMap<FObjectKey, TSet<FObjectKey>>>(this, FirePropagation.IgnitedNeighborsOffset).FindOrAdd(SourceKey).Add(FObjectKey(Building));

    TArray<FFortCurieActorFireEntry>& Fires = GetActiveActorFires();
    bool bKnownFire = false;
    for (FFortCurieActorFireEntry& Fire : Fires)
    {
        if (Fire.PropagationData.Get() == PropagationData.Get() || Fire.PropagatedNeighbors.Contains(SourceKey))
        {
            Fire.PropagatedNeighbors.Add(SourceKey);
            Fire.AvailablePropagationNeighbors.Add(Building);
            bKnownFire = true;
        }
    }
    if (!bKnownFire)
    {
        FFortCurieActorFireEntry& Fire = Fires[Fires.AddDefaulted()];
        Fire.LastPropagationTime = World->GetTimeSeconds();
        Fire.PropagationData = PropagationData;
        Fire.PropagatedNeighbors.Add(SourceKey);
        Fire.AvailablePropagationNeighbors.Add(Building);
    }
    PrimaryTickFunction.SetTickFunctionEnable(true);
    static int32_t Logged = 0;
    if (Logged < LoggedSpreads)
    {
        ++Logged;
        UE_LOG(LogFortCurieFirePropagationManager, Log, TEXT("Fire: %s burns and can spread to %s"), *ElementSource->GetName(), *Building->GetName());
    }
#endif
}

void UFortCurieFirePropagationManager::BeginNeighborZeroMagnitudeFireInteract(AActor* Neighbor, FFortFireNeighborEntry& NeighborData, const FGameplayTag& FireTag,
    const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
#if WITH_SERVER_CODE
    UFortCurieManager* const CurieManager = GetFortCurieManager(this);
    const int32_t ContainerHandle = CurieManager && !NeighborData.ZeroMagnitudeInteractHandle && !NeighborData.bHasPendingZeroMagnitudeInteract ? FindOrCreateContainerHandle(CurieManager, Neighbor) : 0;
    if (!ContainerHandle)
    {
        return;
    }
    // Epic's TFunctionRef: the function, then what it captured (nothing it reads).
    struct FInitializeParams
    {
        void* Function;
        const void* Captures;
    };
    const uint8_t NoCaptures = 0;
    const FInitializeParams InitializeParams{ FirePropagation.InitializeZeroMagnitudeInteractParams, &NoCaptures };
    const int32_t SourceContainerHandle = 0;
    TSharedPtr<uint8_t> InteractParams;
    CallVirtual<void*>(CurieManager, FirePropagation.CreateInteractParamsIndex, &InteractParams, &ContainerHandle, &FireTag, &PropagationData->InstigatorInfo, &SourceContainerHandle, &InitializeParams);
    if (!InteractParams.IsValid())
    {
        return;
    }
    NeighborData.bHasPendingZeroMagnitudeInteract = true;
    FPendingZeroMagnitudeInteract Pending;
    Pending.Neighbor = FObjectKey(Neighbor);
    Pending.InteractParams = MoveTemp(InteractParams);
    GetUnreflectedMember<TArray<FPendingZeroMagnitudeInteract>>(this, FirePropagation.PendingInteractsOffset).Add(MoveTemp(Pending));
    PrimaryTickFunction.SetTickFunctionEnable(true);
#endif
}

// 21.40's second UpdateFireNeighborData (0x149ADED80), with a burning area as the source. Nothing of it is left on 15.50 but
// the set of areas in the neighbour's entry, which Tick and the other UpdateFireNeighborData count.
bool UFortCurieFirePropagationManager::AddLandscapeFireNeighbor(AActor* Neighbor, int32_t ElementSource, const FGameplayTag& FireTag, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
#if WITH_SERVER_CODE
    const UFortCurieManager* const CurieManager = GetFortCurieManager(this);
    const UFortCurieSettings* const Settings = CurieManager ? CurieManager->CurieSettings : nullptr;
    if (!Settings)
    {
        return false;
    }
    FFortFireNeighborEntry& NeighborData = GetFireNeighborToSupportingFireMap(this).FindOrAdd(FObjectKey(Neighbor));
    if (NeighborData.IgnitedNeighborLandscapeAreas.Contains(ElementSource))
    {
        return false;
    }
    NeighborData.IgnitedNeighborLandscapeAreas.Add(ElementSource);
    NeighborData.UpwardMobilitySum += 1.0f;
    NeighborData.ConnectivityPointSum += Settings->FirePropagationManagerConfig.DefaultConnectivityPoints;
    if (NeighborData.IgnitedNeighbors.Num() + NeighborData.IgnitedNeighborLandscapeAreas.Num() == 1)
    {
        BeginNeighborZeroMagnitudeFireInteract(Neighbor, NeighborData, FireTag, PropagationData);
    }
    return true;
#else
    return false;
#endif
}

void UFortCurieFirePropagationManager::NotifyBuildingBeganLandscapeFireOverlap(ABuildingActor* Building, int32_t ElementSource, const FGameplayTag& FireTag,
    const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
#if WITH_SERVER_CODE
    uint8_t EntityType = 0;
    FGameplayTag EntityTag;
    const UWorld* const World = GetWorld();
    if (!PropagationData.IsValid() || !ElementSource || !Building || Building->bDestroyed || !World || !IsCurieParticipant(Building, EntityType, EntityTag)
        || !AddLandscapeFireNeighbor(Building, ElementSource, FireTag, PropagationData))
    {
        return;
    }
    TArray<FFortCurieActorFireEntry>& Fires = GetActiveActorFires();
    FFortCurieActorFireEntry* Fire = Fires.FindByPredicate([&PropagationData](const FFortCurieActorFireEntry& Entry) { return Entry.PropagationData.Get() == PropagationData.Get(); });
    if (!Fire)
    {
        Fire = &Fires[Fires.AddDefaulted()];
        // What stands on burning grass doesn't wait for the delay between two spreads.
        Fire->LastPropagationTime = World->GetTimeSeconds() - GetFortCurieManager(this)->CurieSettings->FirePropagationManagerConfig.FirePropagationDelay;
        Fire->PropagationData = PropagationData;
    }
    Fire->AvailablePropagationNeighbors.Add(Building);
    PrimaryTickFunction.SetTickFunctionEnable(true);
    static int32_t Logged = 0;
    if (Logged < LoggedSpreads)
    {
        ++Logged;
        UE_LOG(LogFortCurieFirePropagationManager, Log, TEXT("Fire: burning grass reaches %s"), *Building->GetName());
    }
#endif
}

void UFortCurieFirePropagationManager::NotifyBuildingEndedLandscapeFireOverlap(ABuildingActor* Building, int32_t ElementSource, const FGameplayTag& FireTag)
{
#if WITH_SERVER_CODE
    const UFortCurieManager* const CurieManager = GetFortCurieManager(this);
    const UFortCurieSettings* const Settings = CurieManager ? CurieManager->CurieSettings : nullptr;
    const FObjectKey BuildingKey(Building);
    TMap<FObjectKey, FFortFireNeighborEntry>& NeighborMap = GetFireNeighborToSupportingFireMap(this);
    FFortFireNeighborEntry* const NeighborData = NeighborMap.Find(BuildingKey);
    if (!Building || !Settings || !NeighborData || !NeighborData->IgnitedNeighborLandscapeAreas.Remove(ElementSource))
    {
        return;
    }
    const FFortCurieFirePropagationManagerConfig& Config = Settings->FirePropagationManagerConfig;
    NeighborData->UpwardMobilitySum -= 1.0f;
    NeighborData->ConnectivityPointSum -= Config.DefaultConnectivityPoints;
    if (NeighborData->IgnitedNeighbors.Num() + NeighborData->IgnitedNeighborLandscapeAreas.Num() > 0)
    {
        return;
    }
    const int32_t ZeroMagnitudeInteractHandle = NeighborData->ZeroMagnitudeInteractHandle;
    NeighborMap.Remove(BuildingKey);
    if (ZeroMagnitudeInteractHandle)
    {
        UFortCurieBlueprintFunctionLibrary::ExecuteEndFireInteract(this, Building, ZeroMagnitudeInteractHandle);
    }

    // As NotifyBuildingEndedActorFireOverlap: what the fire was still lighting gets its fuel back.
    bool bBurnsOrHasNone = false;
    if (FirePropagation.FindOrCreateContainerHandle)
    {
        bBurnsOrHasNone = UFortCurieBlueprintFunctionLibrary::HasCurieElementAttached(Building, FireTag);
    }
    else
    {
        UObject* const Component = UFortCurieBlueprintFunctionLibrary::GetCurieComponentFromActor(Building, false);
        bBurnsOrHasNone = !Component || HasElementAttached(Component, FireTag);
    }
    uint8_t EntityType = 0;
    FGameplayTag EntityTag;
    if (bBurnsOrHasNone || !IsCurieParticipant(Building, EntityType, EntityTag))
    {
        return;
    }
    const float FuelCost = GetFirePropagationFuelCost(this, EntityType, EntityTag);
    const int32_t ContainerHandle = FirePropagation.ElementContainerHandleOffset ? FindOrCreateContainerHandle(GetFortCurieManager(this), Building) : 0;
    for (int32_t Index = 0; Index < GetActiveActorFires().Num(); ++Index)
    {
        FFortCurieActorFireEntry& Fire = GetActiveActorFires()[Index];
        const int32_t EndedHandle = Fire.PropagatedNeighbors.Contains(BuildingKey) && !Fire.ExtinguishedNeighbors.Contains(BuildingKey) ? Fire.TakeInteractHandle(BuildingKey, ContainerHandle) : 0;
        if (!EndedHandle)
        {
            continue;
        }
        Fire.PropagatedNeighbors.Remove(BuildingKey);
        if (Fire.PropagationData.IsValid())
        {
            Fire.PropagationData->PropagationFuel += FuelCost * Config.IncompletePropagationRefundFuelMultiplier;
        }
        UFortCurieBlueprintFunctionLibrary::ExecuteEndFireInteract(this, Building, EndedHandle);
    }
#endif
}

#if WITH_SERVER_CODE
// The end of 21.40's NotifyCurieElementAttached: what is attached to the burning actor, then every building in its fire's
// bounds, each once.
static void NotifyBuildingsAroundFire(UFortCurieFirePropagationManager* Manager, AActor* ElementSource, int32_t SourceContainerHandle, const FBox& FireBounds,
    const TSharedPtr<FFortCurieFirePropagationData>& PropagationData)
{
    TArray<AActor*> NeighboringBuildings;
    if (const ABuildingSMActor* const Building = Cast<ABuildingSMActor>(ElementSource))
    {
        for (ABuildingActor* const Attached : Building->GetAttachedBuildingActors())
        {
            NeighboringBuildings.AddUnique(Attached);
        }
    }
    const UFortCurieManager* const CurieManager = GetFortCurieManager(Manager);
    if (const UFortCurieSpatialManager* const SpatialManager = CurieManager ? CurieManager->SpatialManager : nullptr)
    {
        SpatialManager->GetActorsInBounds(&FireBounds, &NeighboringBuildings);
    }
    for (AActor* const Neighbor : NeighboringBuildings)
    {
        Manager->NotifyBuildingBeganActorFireOverlap(Cast<ABuildingActor>(Neighbor), ElementSource, SourceContainerHandle, PropagationData);
    }
}

// The data NotifyFireAttached looked up, until it asks for the bounds of the actor that burns with it.
static TSharedPtr<FFortCurieFirePropagationData> AttachedPropagationData;
// 16.30 on: the container of that fire.
static int32_t AttachedContainerHandle = 0;
#endif

void UFortCurieFirePropagationManager::HookCalls()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass())
    {
        return;
    }
    bHooked = true;
    if (!Finder::ResolveFortCurieFirePropagationLive(FirePropagation))
    {
        return;
    }
    const UScriptStruct* const EntryStruct = FFortCurieActorFireEntry::StaticStruct();
    const int32_t EntrySize = EntryStruct ? EntryStruct->GetPropertiesSize() : 0;
    const bool bMembers = FindActiveActorFiresProperty() && Member_PrimaryTickFunction.IsAvailable();
    const bool bManagers = UFortCurieManager::HasFireManagers();
    const bool bConfig = FFortCurieFirePropagationManagerConfig::HasSpreadConfig();
    const bool bTick = FTickFunction::ResolveNatives();
    if (EntrySize != static_cast<int32_t>(sizeof(FFortCurieActorFireEntry)) || !bMembers || !bManagers || !bConfig || !bTick)
    {
        Log::Error(L"Fire: the fire propagation manager isn't the one Core knows (a fire is 0x{:X} bytes, members {}, managers {}, settings {}, tick function {}), fire doesn't spread", EntrySize, bMembers, bManagers,
            bConfig, bTick);
        return;
    }

    struct FGetPropagationDataCaptures
    {
        UFortCurieFirePropagationManager* Manager;
        const TSharedPtr<FFortCurieFirePropagationData>* PropagationData;
    };
    struct FGetPropagationData
    {
        const FGameplayTag* FireTag;
        const FGetPropagationDataCaptures* Captures;
    };
    using FGetPropagationDataFunction = bool (*)(UObject*, const int32_t*, const FGetPropagationData*);
    using FGetFireBoundsForActor = FBox* (*)(UFortCurieFirePropagationManager*, FBox*, AActor*);
    using FAddElementEffectArea = int32_t* (*)(uint8_t*, int32_t*, const FBox*, const FGameplayTag*, const TSharedPtr<FFortCurieFirePropagationData>*);
    using FRemoveElementEffectArea = void* (*)(uint8_t*, const int32_t*);
    static FGetPropagationDataFunction GetPropagationData = nullptr;
    static FGetFireBoundsForActor GetFireBoundsForActor = nullptr;
    static FAddElementEffectArea AddElementEffectArea = nullptr;
    static FRemoveElementEffectArea RemoveElementEffectArea = nullptr;
    // The fire's tag, which the manager keeps and hands to every new area.
    static FGameplayTag LandscapeFireTag;
    const auto CallTarget = [](const uint8_t* Call) { return Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5); };
    GetPropagationData = reinterpret_cast<FGetPropagationDataFunction>(CallTarget(FirePropagation.GetPropagationDataCall));
    GetFireBoundsForActor = reinterpret_cast<FGetFireBoundsForActor>(CallTarget(FirePropagation.GetFireBoundsCall));
    AddElementEffectArea = reinterpret_cast<FAddElementEffectArea>(CallTarget(FirePropagation.AddElementEffectAreaCall));
    RemoveElementEffectArea = reinterpret_cast<FRemoveElementEffectArea>(CallTarget(FirePropagation.RemoveElementEffectAreaCalls[0]));

    // Epic's look-up of the neighbours ran after the grass was lit, a few calls on; none of what is left there has the
    // manager, the actor and the fire's data. These two calls have them, whether anything is attached to the actor or not.
    const auto GetPropagationDataCall = +[](UObject* CurieManager, const int32_t* ContainerHandle, const FGetPropagationData* Visitor)
    {
        const bool bFound = GetPropagationData(CurieManager, ContainerHandle, Visitor);
        AttachedPropagationData = *Visitor->Captures->PropagationData;
        return bFound;
    };
    // 16.20 on (0x2D664A0): the element container, the tag and the captures, without an answer.
    using FGetContainerPropagationDataFunction = void (*)(UObject*, const FGameplayTag*, const FGetPropagationDataCaptures*);
    const auto GetContainerPropagationDataCall = +[](UObject* ElementContainer, const FGameplayTag* FireTag, const FGetPropagationDataCaptures* Captures)
    {
        reinterpret_cast<FGetContainerPropagationDataFunction>(GetPropagationData)(ElementContainer, FireTag, Captures);
        AttachedPropagationData = *Captures->PropagationData;
        AttachedContainerHandle = FirePropagation.ElementContainerHandleOffset
            ? *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(ElementContainer) + FirePropagation.ElementContainerHandleOffset) : 0;
    };
    const auto GetFireBoundsCall = +[](UFortCurieFirePropagationManager* Manager, FBox* OutBounds, AActor* Actor)
    {
        FBox* const Result = GetFireBoundsForActor(Manager, OutBounds, Actor);
        // Taken first: a neighbour's interact may light it, which comes back here.
        const TSharedPtr<FFortCurieFirePropagationData> PropagationData = MoveTemp(AttachedPropagationData);
        AttachedPropagationData = nullptr;
        const FBox FireBounds = *OutBounds;
        NotifyBuildingsAroundFire(Manager, Actor, AttachedContainerHandle, FireBounds, PropagationData);
        return Result;
    };
    // IgniteGrassGridCell: 21.40 asks for the buildings in the area right after it.
    const auto AddElementEffectAreaCall = +[](uint8_t* ElementSpatialGrid, int32_t* OutArea, const FBox* Bounds, const FGameplayTag* ElementTag, const TSharedPtr<FFortCurieFirePropagationData>* PropagationData)
    {
        int32_t* const Result = AddElementEffectArea(ElementSpatialGrid, OutArea, Bounds, ElementTag, PropagationData);
        const UFortCurieSpatialManager* const SpatialManager = UFortCurieSpatialManager::FromElementSpatialGrid(ElementSpatialGrid);
        const UFortCurieManager* const CurieManager = GetFortCurieManager(SpatialManager);
        UFortCurieFirePropagationManager* const Manager = CurieManager ? CurieManager->FirePropagationManager : nullptr;
        TArray<AActor*> Buildings;
        if (!Manager || !*OutArea || !SpatialManager->GetActorsInBounds(Bounds, &Buildings))
        {
            return Result;
        }
        LandscapeFireTag = *ElementTag;
        for (AActor* const Building : Buildings)
        {
            Manager->NotifyBuildingBeganLandscapeFireOverlap(Cast<ABuildingActor>(Building), *OutArea, *ElementTag, *PropagationData);
        }
        return Result;
    };
    // 21.40 looks the area's buildings up by its bounds; the entries name the ones that were on it.
    const auto RemoveElementEffectAreaCall = +[](uint8_t* ElementSpatialGrid, const int32_t* Area)
    {
        const int32_t ElementSource = *Area;
        void* const Result = RemoveElementEffectArea(ElementSpatialGrid, Area);
        const UFortCurieManager* const CurieManager = GetFortCurieManager(UFortCurieSpatialManager::FromElementSpatialGrid(ElementSpatialGrid));
        UFortCurieFirePropagationManager* const Manager = CurieManager ? CurieManager->FirePropagationManager : nullptr;
        if (!Manager || !ElementSource)
        {
            return Result;
        }
        TArray<FObjectKey> Neighbors;
        for (const auto& [Neighbor, NeighborData] : GetFireNeighborToSupportingFireMap(Manager))
        {
            if (NeighborData.IgnitedNeighborLandscapeAreas.Contains(ElementSource))
            {
                Neighbors.Add(Neighbor);
            }
        }
        for (const FObjectKey& Neighbor : Neighbors)
        {
            if (ABuildingActor* const Building = Cast<ABuildingActor>(Neighbor.ResolveObjectPtr()))
            {
                Manager->NotifyBuildingEndedLandscapeFireOverlap(Building, ElementSource, LandscapeFireTag);
            }
            else
            {
                GetFireNeighborToSupportingFireMap(Manager).Remove(Neighbor);
            }
        }
        return Result;
    };
    const bool bActors = Hooks::RedirectCall(L"UFortCurieFirePropagationManager::NotifyFireAttached's propagation data", FirePropagation.GetPropagationDataCall,
        FirePropagation.FindOrCreateContainerHandle ? reinterpret_cast<void*>(GetContainerPropagationDataCall) : reinterpret_cast<void*>(GetPropagationDataCall))
        && Hooks::RedirectCall(L"UFortCurieFirePropagationManager::NotifyFireAttached's neighbours", FirePropagation.GetFireBoundsCall, reinterpret_cast<void*>(GetFireBoundsCall));
    // The ends first: an area must never burn with nothing to end its buildings' part.
    const bool bLandscape = Hooks::RedirectCall(L"UFortCurieFirePropagationManager's ended grass (first)", FirePropagation.RemoveElementEffectAreaCalls[0], reinterpret_cast<void*>(RemoveElementEffectAreaCall))
        && Hooks::RedirectCall(L"UFortCurieFirePropagationManager's ended grass (second)", FirePropagation.RemoveElementEffectAreaCalls[1], reinterpret_cast<void*>(RemoveElementEffectAreaCall))
        && Hooks::RedirectCall(L"UFortCurieFirePropagationManager::IgniteGrassGridCell's buildings", FirePropagation.AddElementEffectAreaCall, reinterpret_cast<void*>(AddElementEffectAreaCall));
    if (bActors && bLandscape)
    {
        Log::Info(L"Fire: burning buildings and burning grass spread to the buildings around them again (UFortCurieFirePropagationManager's stripped parts)");
    }
    else
    {
        Log::Error(L"Fire: UFortCurieFirePropagationManager's stripped parts are not all restored (from buildings {}, from grass {}), fire doesn't spread as it should", bActors, bLandscape);
    }
#endif
}
