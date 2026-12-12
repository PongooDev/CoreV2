#pragma once

#include "Player/ChildCheatManager.h"
#include "UObject/Class.h"
#include "UObject/Stack.h"

#include <cstdint>

class UFortCheatManager;

// Save the World's cheats, which Epic moved off UFortCheatManager into this child cheat manager (12.21 has it; within
// UFortCheatManager). The shipping build compiles their bodies out like UFortCheatManager's.
class UFortCheatManagerSTW : public UChildCheatManager
{
    DefineUnrealClass(UFortCheatManagerSTW, FortniteGame)
    DefineUFunction(GiveBluGlo)
    DefineUFunction(GiveUsefulThings)
    DefineUFunction(GiveCheatInventory)

public:
    UFortCheatManager* GetOuterUFortCheatManager() const;

    // Save the World's BluGlo; without an amount, a full stack.
    void GiveBluGlo(int32_t Amount);
    void GiveUsefulThings(int32_t NumOfUsefulThings);
    void GiveCheatInventory();

    static void HookNatives();

    DECLARE_FUNCTION(execGiveBluGlo);
    DECLARE_FUNCTION(execGiveUsefulThings);
    DECLARE_FUNCTION(execGiveCheatInventory);
};
