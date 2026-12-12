#pragma once

#include "UObject/Object.h"

// A cheat manager that UFortCheatManager owns (ChildCheatManagers, 12.21 +0xC8) and forwards console commands to: its
// ProcessConsoleExec (12.21 0x22117B0) tries each child's first, then its own exec functions. Builds before the split
// have no such class (StaticClass is null there).
class UChildCheatManager : public UObject
{
    DefineUnrealClass(UChildCheatManager, FortniteGame)
};
