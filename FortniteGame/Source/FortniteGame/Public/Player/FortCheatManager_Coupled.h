#pragma once

#include "Player/ChildCheatManager.h"

class FOutputDevice;

// The child cheat managers that belong to one mode or feature (13.20 FortCheatManager_Uranium, 14.40
// UFortCheatManager_ArsenicInterface). A build without them has no such class (StaticClass is null there).
class UFortCheatManager_Coupled : public UChildCheatManager
{
    DefineUnrealClass(UFortCheatManager_Coupled, FortniteGame)

public:
    // UObject::ProcessConsoleExec's override, "return false" in every build Core has with the class (14.40 slot 0x46
    // 0x9B5D40, 15.10 0x9D9250, 15.20 slot 0x47 0x9DBB60), so no command ever reached a coupled cheat manager. By its members
    // (TargetedObject, OwningController) Epic's likely looked up what it's coupled to first and ran Super with it. Core's
    // cheats find their own mode and say so when it isn't there: it only runs Super.
    static bool ProcessConsoleExecHK(UFortCheatManager_Coupled* This, const wchar_t* Cmd, FOutputDevice& Ar, UObject* Executor);

    static void HookVTables();
};
