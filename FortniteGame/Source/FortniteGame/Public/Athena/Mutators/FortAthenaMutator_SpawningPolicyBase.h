#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"

class UEnvQuery;

// A mutator that keeps actors spawned from its spawning policy data items (8.20+), from GamePhaseToStartSpawning on.
class AFortAthenaMutator_SpawningPolicyBase : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SpawningPolicyBase, FortniteGame)

public:
    // EAthenaGamePhase.
    DefineUProperty(uint8_t, GamePhaseToStartSpawning)
};

// The EQS spawning policy: its BeginPlay (10.40 CL-9380822 0x12F6B10 -> 0x12F3D60) runs BasePlacementQuery once the
// world has the Fortnite nav system, and each item's ItemPlacementQuery picks its spots among the base query's results.
class AFortAthenaMutator_SpawningPolicyEQS : public AFortAthenaMutator_SpawningPolicyBase
{
    DefineUnrealClass(AFortAthenaMutator_SpawningPolicyEQS, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UEnvQuery>, BasePlacementQuery)
};
