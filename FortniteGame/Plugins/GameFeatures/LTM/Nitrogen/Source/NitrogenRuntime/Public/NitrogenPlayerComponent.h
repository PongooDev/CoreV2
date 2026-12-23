#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaMutator_Nitrogen;
class AFortSquadStart;

// Joy Ride's part of a player's controller (13.40, NitrogenPlayerComponent_BP_C). Its BeginPlay (0x122A810) and the client's
// halves are intact; nothing left in the build makes it, so the mutator does.
class UNitrogenPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UNitrogenPlayerComponent, NitrogenRuntime)

public:
    // Replicated: the clients' way to the mutator.
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_Nitrogen>, CachedMutator)
    // Where the player comes back next: FortGameModeAthena_HandleRespawnPlayerAfterDeath (0x122F680) reads it.
    DefineUProperty(AFortSquadStart*, CurrentRespawnSquadStart)

    static bool IsAvailable() { return StaticClass() && Member_CachedMutator.IsAvailable() && Member_CurrentRespawnSquadStart.IsAvailable(); }
};
