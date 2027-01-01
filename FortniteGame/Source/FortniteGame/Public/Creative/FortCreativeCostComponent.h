#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class AFortPawn;

// What a Creative device asks for an item in building materials (the Vending Machine, an item spawner's pickups).
class UFortCreativeCostComponent : public UActorComponent
{
    DefineUnrealClass(UFortCreativeCostComponent, FortniteGame)
    // By EFortResourceType.
    DefineUProperty(TArray<int32_t>, ItemCosts)
    DefineUFunction(TakeWorldResourcesFromPlayer)

public:
    // Whether Pawn's player has paid. False when they can't.
    bool TakeWorldResourcesFromPlayer(AFortPawn* Pawn);

    static void HookNatives();

private:
    static bool TakeWorldResourcesFromPlayerHK(UFortCreativeCostComponent* This, AFortPawn* Pawn);
    DECLARE_FUNCTION(execTakeWorldResourcesFromPlayer);

    static inline bool (*TakeWorldResourcesFromPlayerOG)(UFortCreativeCostComponent* This, AFortPawn* Pawn) = nullptr;
    // The controller's own question whether its materials never run out.
    static inline int32_t HasInfiniteResourcesIndex = -1;
};
