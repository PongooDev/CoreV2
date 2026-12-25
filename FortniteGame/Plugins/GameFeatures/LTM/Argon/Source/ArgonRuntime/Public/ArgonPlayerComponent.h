#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

class AController;
class UFortMontageItemDefinitionBase;

// Rally Royale's part of a player's controller. The mutator's HandleInitNewPlayer (14.30 0x13223B0, intact) makes it.
class UArgonPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UArgonPlayerComponent, ArgonRuntime)
    DefineUFunction(OnRep_EntireSquadDiedServerTimeForRespawn)

public:
    // Replicated: when the last of the squad died, for its longer respawn and its camera. The build's
    // FortGameStateAthena_GetRespawnTimeOverride (14.30 0x13205B0) reads it, and the respawn puts it back to -1 (0x131E920).
    DefineUProperty(float, EntireSquadDiedServerTimeForRespawn)
    DefineOptionalUProperty(UFortMontageItemDefinitionBase*, CachedFinishedRaceEmote)

    static bool IsAvailable() { return StaticClass() && Member_EntireSquadDiedServerTimeForRespawn.IsAvailable(); }
    static UArgonPlayerComponent* FindFor(AController* Controller);
};
