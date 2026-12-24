#pragma once

#include "Athena/AI/FortAthenaPatrolPath.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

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
    bool IsEnabled();
    void OnEventRequested();
    void OnSpawnedActor(AActor* SpawnedActor);
    void OnSpawnedActorFailed();
};
