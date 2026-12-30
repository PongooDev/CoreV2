#pragma once

#include "Player/FortCheatManager_Coupled.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"

// Knockout's cheat (15.30).
class UFortCheatManager_Cobalt : public UFortCheatManager_Coupled
{
    DefineUnrealClass(UFortCheatManager_Cobalt, FortniteGame)
    DefineUFunction(AwardCobaltTeamPoints)

public:
    void AwardCobaltTeamPoints(uint8_t TeamToAward, int32_t PointsToAward);

    static void HookNatives();

    DECLARE_FUNCTION(execAwardCobaltTeamPoints);
};
