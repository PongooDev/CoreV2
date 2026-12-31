#pragma once

#include "Player/ChildCheatManager.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"

class UFortCheatManager;

// The quests' child cheat manager (from 15.00, within UFortCheatManager).
class UFortCheatManager_Quests : public UChildCheatManager
{
    DefineUnrealClass(UFortCheatManager_Quests, FortniteGame)
    DefineUFunction(TeleportToBountyTarget)

public:
    UFortCheatManager* GetOuterUFortCheatManager() const;

    void TeleportToBountyTarget();

    static void HookNatives();

    DECLARE_FUNCTION(execTeleportToBountyTarget);
};
