#pragma once

#include "Athena/AI/FortAthenaPatrolPath.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

namespace Reflection
{
    class FParams;
}

// What a point provider's IsEnabled and GetValidLocation are asked to look at, from 14.10: one byte, which the build doesn't
// reflect, for places inside the storm circle only (0x12B92E0 and 0x12B8C50 read it).
struct FFortAthenaLivingWorldPointProviderFilterRules
{
    // Sets the PointFilter of a call to either; nothing before 14.10, whose functions don't have one.
    static void Set(Reflection::FParams& Params, bool bOnlyInSafeZone);
};

// A patrol path as one of the living world's places (from 14.00). The manager's OnPatrolPathAdded makes it, with the path's
// tags; all of its class is intact (14.00's vtable of the interface: 0x6546CD0 + 0x630).
class AFortAthenaPatrolPathPointProvider : public AActor
{
    DefineUnrealClass(AFortAthenaPatrolPathPointProvider, LagerRuntime)

public:
    DefineUProperty(FGameplayTagContainer, FiltersTags)
    DefineUProperty(FWeakObjectPtr, PatrolPathWeakPtr)

    static bool IsAvailable() { return StaticClass() && Member_FiltersTags.IsAvailable() && Member_PatrolPathWeakPtr.IsAvailable(); }

    AFortAthenaPatrolPath* GetPatrolPath() const { return reinterpret_cast<AFortAthenaPatrolPath*>(PatrolPathWeakPtr.Get()); }

    // IFortAthenaLivingWorldPointProviderInterface's: whether the path has room for one more (MaxConcurrentUsage), one more
    // asked for, spawned (its controller gets the path) or not spawned after all.
    bool IsEnabled(bool bOnlyInSafeZone);
    void OnEventRequested();
    void OnSpawnedActor(AActor* SpawnedActor);
    void OnSpawnedActorFailed();
};
