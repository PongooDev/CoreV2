#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class AFortAthenaAIBotController;
class APawn;

// The team part of an AI spawner data (from 13.00).
class UFortAthenaAISpawnerDataComponent_AIBotAffiliation : public UObject
{
    DefineUnrealClass(UFortAthenaAISpawnerDataComponent_AIBotAffiliation, FortniteGame)
    DefineBitfieldUProperty(bIsAnAthenaGameParticipant)

public:
    // Gives OnSpawned its team step back where the null server bot manager is inlined (16.00). Older builds keep the
    // step and only lack the manager (UFortServerBotManagerAthena::HookAffiliationCall).
    static void HookOnSpawned();

private:
    // The rest of OnSpawned, from where it asks for the manager.
    static void AssignTeamAndSquad(UFortAthenaAISpawnerDataComponent_AIBotAffiliation* This, APawn* Pawn, AFortAthenaAIBotController* BotController);
};
