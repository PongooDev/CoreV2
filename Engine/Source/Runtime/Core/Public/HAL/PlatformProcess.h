#pragma once

#include "Containers/UnrealString.h"

class FEvent;

struct FPlatformProcess
{
    static const wchar_t* UserName(bool bOnlyAlphaNumeric = true);
    // The folder of the module this code is in (Core.dll's), with its last slash; empty where Windows won't say.
    static FString GetModulesDirectory();
    // Epic's CreateSynchEvent: a new FEvent (FEventWin), the caller's to delete. Epic's GetSynchEventFromPool recycles
    // them; Core makes few.
    static FEvent* CreateSynchEvent(bool bIsManualReset = false);
};
