#pragma once

#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "Reflection.h"

// The game mode's spawning policy manager (11.00 CL-9603448; 21.40 Public/Athena/FortAthenaSpawningPolicyManager.h). It
// watches the game state's gameplay mutators (IGameplayMutatorObserverInterface): OnGameplayMutatorRegistered (0x12A9CA0)
// adds each AFortAthenaMutator_SpawningPolicyBase to SpawningPolicyMutatorList and turns its tick on with the first, and
// its Tick (slot 0x86, 0x12B5710) calls each policy's spawning update (vtable +0xAE8; the bots mutator's 0x1406040 runs
// Phoebe's spawning and arms UnpauseWarmupFailSafe). All intact; only the game mode's spawn of it is gone.
class AFortAthenaSpawningPolicyManager : public AActor
{
    DefineUnrealClass(AFortAthenaSpawningPolicyManager, FortniteGame)

public:
    DefineUProperty(TArray<UObject*>, SpawningPolicyMutatorList)
    static bool IsAvailable() { return StaticClass() && Member_SpawningPolicyMutatorList.IsAvailable(); }
};
