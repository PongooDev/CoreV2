#pragma once

#include "Athena/AI/FortAthenaPatrolPath.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

namespace Reflection
{
    class FParams;
}

// What a point provider's IsEnabled and GetValidLocation are asked to look at, from 14.10: one byte, which the build doesn't
// reflect, for places inside the storm circle only (0x12B92E0 and 0x12B8C50 read it). 15.00 has a second (21.40's names), for
// places with room by the density. The patrol paths' check of it is stripped: GetValidLocation (0xB9B6F0) finds none when it is
// set. The volumes' own (15.10 0xBA6C60, 0xBA5990) only log that they don't support it.
struct FFortAthenaLivingWorldPointProviderFilterRules
{
    bool bOnlyInSafeZone;
    bool bCheckForActorDensity;

    // Sets the PointFilter of a call to either; nothing before 14.10, whose functions don't have one.
    static void Set(Reflection::FParams& Params, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter);
};

// A patrol path as one of the living world's places (from 14.00). The manager's OnPatrolPathAdded makes it, with the path's
// tags; all of its class is intact (14.00's vtable of the interface: 0x6546CD0 + 0x630).
//
// From 15.00 levels have some of their own as well, each for an AssociatedPatrolPath (the IO's elevators, the Mandalorian's
// camps), which a Blueprint switches on and off. Stripped there: IsEnabled (interface slot 7, 0xB9C800, answers false), and the
// manager's registering behind EnablePointProvider (0xB9A210) and DisablePointProvider (0xB99E70), both of which end in GetWorld().
class AFortAthenaPatrolPathPointProvider : public AActor
{
    DefineUnrealClass(AFortAthenaPatrolPathPointProvider, LagerRuntime)
    DefineUFunction(EnablePointProvider)
    DefineUFunction(DisablePointProvider)
    DefineUFunction(OnCurrentPlaylistLoaded)

public:
    DefineUProperty(FGameplayTagContainer, FiltersTags)
    DefineOptionalUProperty(FWeakObjectPtr, PatrolPathWeakPtr)
    // From 15.00, for PatrolPathWeakPtr: a placed one has it while it is enabled.
    DefineOptionalUProperty(FWeakObjectPtr, RuntimePatrolPathWeakPtr)
    DefineOptionalUProperty(AFortAthenaPatrolPath*, AssociatedPatrolPath)
    DefineBitfieldUProperty(bStartEnabled)
    DefineBitfieldUProperty(bDisableOnSuccessfulSpawn)

    static bool IsAvailable() { return StaticClass() && Member_FiltersTags.IsAvailable() && (Member_PatrolPathWeakPtr.IsAvailable() || Member_RuntimePatrolPathWeakPtr.IsAvailable()); }

    AFortAthenaPatrolPath* GetPatrolPath() const;

    // IFortAthenaLivingWorldPointProviderInterface's: whether the path has room for one more (MaxConcurrentUsage), one more
    // asked for, spawned (its controller gets the path) or not spawned after all.
    bool IsEnabled(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter);
    void OnEventRequested();
    void OnSpawnedActor(AActor* SpawnedActor, const FVector& PositionFromProvider);
    void OnSpawnedActorFailed();
    void EnablePointProvider();
    void DisablePointProvider();

    static void HookNatives();

private:
    bool IsEnabled_Implementation(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter) const;
    static bool IsEnabledHK(void* Interface, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter);
    DECLARE_FUNCTION(execEnablePointProvider);
    DECLARE_FUNCTION(execDisablePointProvider);
    DECLARE_FUNCTION(execOnCurrentPlaylistLoaded);
};
