#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Building/BuildingGameplayActor.h"

// Where a round of Operation: Infiltration has its intel (12.60 to 14.20).
class AInfiltrationCarryObjectSpawnPoint : public ABuildingGameplayActor
{
    DefineUnrealClass(AInfiltrationCarryObjectSpawnPoint, FortniteGame)

public:
    // The intel in the world, null between the rounds.
    DefineUProperty(AActor*, CachedIntelActor)

    static bool IsAvailable() { return StaticClass() && Member_CachedIntelActor.IsAvailable(); }
};

class AFortAthenaMutator_Infiltration : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Infiltration, FortniteGame)

public:
    DefineUProperty(AInfiltrationCarryObjectSpawnPoint*, CurrentSpawnPoint)

    // The match's, null in any other mode.
    static AFortAthenaMutator_Infiltration* GetCurrent(const UObject* WorldContextObject);
};
