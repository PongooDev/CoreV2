#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/EngineBaseTypes.h"
#include "Math/Box.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"

class AActor;
class ABuildingActor;
class UFortCurieFirePropagationManager;
struct FFortFireNeighborEntry;
struct FGameplayTag;

// One fire's shared state: who started it, its gameplay effects and the fuel left for everything it spreads to.
struct FFortCurieFirePropagationData
{
    // The FCurieInstigatorInfo and the gameplay effects, which only the build reads.
    TSharedPtr<uint8_t> InstigatorInfo;
    TSharedPtr<uint8_t> EffectsInfo;
    float PropagationFuel;
};
static_assert(offsetof(FFortCurieFirePropagationData, PropagationFuel) == 0x20);

// 15.50+: one fire among buildings, FFortCurieFireEntry up to 16.20 (21.40's names for the members reflection doesn't have;
// 21.40 keys them by container instead of by actor).
struct FFortCurieActorFireEntry
{
    DefineRenamedUnrealStruct(FFortCurieActorFireEntry, FFortCurieFireEntry, FortniteGame)

public:
    float LastPropagationTime = 0.0f;
    TSet<FObjectKey> PropagatedNeighbors;
    TSet<FObjectKey> ExtinguishedNeighbors;
    // 16.30 on: a TMap<int32_t, int32_t> by the neighbour's container handle (TakeInteractHandle).
    TMap<FObjectKey, int32_t> NeighborToInteractHandleMap;
    TSharedPtr<FFortCurieFirePropagationData> PropagationData;
    TArray<AActor*> AvailablePropagationNeighbors;

    // The interact the fire began with the neighbour, no longer in the map; 0 when there is none. Core's.
    int32_t TakeInteractHandle(const FObjectKey& Neighbor, int32_t NeighborContainerHandle);
};
static_assert(sizeof(FFortCurieActorFireEntry) == 0x118);
static_assert(sizeof(TMap<FObjectKey, int32_t>) == sizeof(TMap<int32_t, int32_t>));

struct FFortCurieFirePropagationManagerTickFunction : public FTickFunction
{
    DefineUnrealStruct(FFortCurieFirePropagationManagerTickFunction, FortniteGame)
};

// 13.00+: the fire's own manager.
// 15.50 (CL-15526472) moved the grass's fire here from FFortCurieGrassGrid, and strips the start of every spread to a
// building: from what burns (the end of NotifyFireAttached 0x27F8730, where NotifyBuildingBeganActorFireOverlap is inlined
// down to its first checks) and from burning grass, whose end is gone too. The spread itself (Tick 0x2802CB0), its end
// between buildings (NotifyFireDetached 0x27F90D0) and what lights grass (IgniteGrassInBounds 0x27F5D60) are intact.
// The bodies are 21.40's (NotifyBuildingBeganActorFireOverlap 0x149ABD9D0).
class UFortCurieFirePropagationManager : public UObject
{
    DefineUnrealClass(UFortCurieFirePropagationManager, FortniteGame)
    DefineUStructProperty(FFortCurieFirePropagationManagerTickFunction, PrimaryTickFunction)

public:
    // 13.00 to 15.30: what burning grass does to the buildings on it, run from FFortCurieGrassGrid::ProcessLocationToIgnite
    // and where the area ends (FortCurieSpatialManager.cpp).
    static void NotifyBuildingBeganLandscapeFireOverlap(AActor* Building, int32_t ElementSource, const FGameplayTag* FireTag, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData);
    static void NotifyBuildingEndedLandscapeFireOverlap(int32_t ElementSource);

    // 15.50+.
    static bool OwnsGrass();
    static void HookCalls();
    TArray<FFortCurieActorFireEntry>& GetActiveActorFires();
    // SourceContainerHandle: 16.30 on (0x2EA27B0 takes it before the fire's data), 0 before.
    void NotifyBuildingBeganActorFireOverlap(ABuildingActor* Building, AActor* ElementSource, int32_t SourceContainerHandle, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData);
    void NotifyBuildingBeganLandscapeFireOverlap(ABuildingActor* Building, int32_t ElementSource, const FGameplayTag& FireTag, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData);
    void NotifyBuildingEndedLandscapeFireOverlap(ABuildingActor* Building, int32_t ElementSource, const FGameplayTag& FireTag);

private:
    // ActiveFires up to 16.20, ActiveActorFires from 16.30 (CL-16163563).
    static UProperty* FindActiveActorFiresProperty();
    static bool DoesActorRegisterWithStructuralGrid(const AActor* Actor);
    // The neighbour's entry for a burning area of grass, and whether it is a new one.
    bool AddLandscapeFireNeighbor(AActor* Neighbor, int32_t ElementSource, const FGameplayTag& FireTag, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData);
    void BeginNeighborZeroMagnitudeFireInteract(AActor* Neighbor, FFortFireNeighborEntry& NeighborData, const FGameplayTag& FireTag, const TSharedPtr<FFortCurieFirePropagationData>& PropagationData);
};
