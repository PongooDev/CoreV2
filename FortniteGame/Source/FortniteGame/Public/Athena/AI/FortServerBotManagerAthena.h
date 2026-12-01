#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class AFortAthenaMutator_Bots;
class AFortGameModeAthena;
class AFortGameStateAthena;

// The game mode's player bot manager (8.20+; 10.40's Phoebe subclass is BP_PhoebeManager_C). Its constructor (10.40
// CL-9380822 0x128FE90) registers its UpdatePrePhysics/UpdatePostPhysics tick functions with the level it is in, so it
// is made with the game mode as its outer. SpawnBot (0x12B1C50) refuses to configure a bot without CachedGameMode or
// CachedBotMutator.
class UFortServerBotManagerAthena : public UObject
{
    DefineUnrealClass(UFortServerBotManagerAthena, FortniteGame)

public:
    DefineUProperty(AFortGameModeAthena*, CachedGameMode)
    DefineUProperty(AFortGameStateAthena*, CachedGameState)
    DefineUProperty(AFortAthenaMutator_Bots*, CachedBotMutator)
    static bool IsAvailable() { return StaticClass() && Member_CachedGameMode.IsAvailable() && Member_CachedGameState.IsAvailable() && Member_CachedBotMutator.IsAvailable(); }
};
