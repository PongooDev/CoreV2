#pragma once

#include "Abilities/FortGameplayAbility.h"
#include "Building/BuildingSMActor.h"
#include "FortTeamInfo.h"

#include <cstdint>

class AFortPlayerController;
class UFortAbilitySet;

// A trap: placed by a player (AFortDecoTool) or loaded from the world record.
class ABuildingTrap : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingTrap, FortniteGame)

public:
    // Which pawns set it off. A damage trap keeps ABuildingTrap's default (1.8.2 0x486470): its team's pawns are left out,
    // the rest are hit. A jump or launch pad's blueprint lets its team's pawns in.
    DefineUStructProperty(FFortTargetFilter, TriggerFilter)
    DefineUProperty(UFortAbilitySet*, AbilitySet)
    // The building the trap is on.
    DefineOptionalUProperty(ABuildingSMActor*, AttachedTo)
    static bool HasAttachedTo() { return Member_AttachedTo.IsAvailable(); }

    // Core's: what AFortPlayerController::PostPlaceDecoActor does for a trap in Battle Royale: it gets its placer's team.
    void OnPlacedBy(AFortPlayerController* Placer);
};
