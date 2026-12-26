#pragma once

#include "Containers/Array.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class AController;
class AFortAthenaMutator_ConsumePickups;
class AFortPawn;
class AFortPickup;
class AFortPlayerPawn;
class UFortItem;

// 14.40: a player whose interaction with a pickup feeds on it instead of taking it (Midas' Revenge's Shadows,
// ArsenicCore_ControllerComponent_ConsumePickups_C). The client's prompt, time and ability are intact, and so is
// ServerSetPickupBeingConsumed; the feeding itself isn't in the build.
class UFortControllerComponent_ConsumePickups : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_ConsumePickups, ArsenicCoreRuntime)
    DefineUFunction(OnItemConsumed)
    DefineUFunction(OnRep_ConsumePickups)

public:
    // Replicated, both.
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_ConsumePickups>, ConsumePickupsMutator)
    DefineBitfieldUProperty(bConsumePickups)
    // What AFortAthenaMutator_ConsumePickups drops when the player dies for good.
    DefineUProperty(TArray<UFortItem*>, ItemsToDropOnDeath)
    DefineUProperty(AActor*, PickupActorBeingConsumed)
    DefineUProperty(AActor*, PickupActorThatWasLastConsumed)

    static bool IsAvailable()
    {
        return StaticClass() && Member_ConsumePickupsMutator.IsAvailable() && Member_bConsumePickups.IsAvailable() && Member_ItemsToDropOnDeath.IsAvailable()
            && Member_PickupActorBeingConsumed.IsAvailable() && Member_PickupActorThatWasLastConsumed.IsAvailable();
    }

    // Core's: the controller's component, null where it has none.
    static UFortControllerComponent_ConsumePickups* FindFor(AController* Controller);
    // Core's: whether the pawn's player feeds on pickups, and takes none.
    static bool ConsumesPickups(const AFortPlayerPawn* Pawn);
    // Core's: feeds the pawn's player with the pickup, when they do that. Whether they do.
    static bool TryConsumePickup(AFortPlayerPawn* Pawn, AFortPickup* Pickup);

    void SetConsumePickups(bool bInConsumePickups);

    static void HookInteract();

private:
    void ConsumePickup(AFortPlayerPawn* Pawn, AFortPickup* Pickup);
    static bool ServerOnAttemptInteractHK(void* Interface, const void* InteractType);
    static inline bool (*ServerOnAttemptInteractOG)(void* Interface, const void* InteractType) = nullptr;
};
