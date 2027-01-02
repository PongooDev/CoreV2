#pragma once

#include "Abilities/FortGameplayAbility.h"
#include "ReflectionParams.h"

class AFortPlayerPawn;

// A challenger's ability while a duel with a character runs (from 16.00): it listens for either's death and tells the client
// what its banner shows.
class UFortGameplayAbility_ObserveDuels : public UFortGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility_ObserveDuels, FortniteGame)
    DefineUFunction(AddDuel)

public:
    void AddDuel(AFortPlayerPawn* ChallengerPlayerPawn, AFortPlayerPawn* ChallengedNPC)
    {
        Reflection::FParams Params(FindStaticFunction_AddDuel());
        if (Params.Set(L"ChallengerPlayerPawn", ChallengerPlayerPawn) && Params.Set(L"ChallengedNPC", ChallengedNPC))
        {
            Params.Call(this);
        }
    }
};
