#pragma once

class FEvent;

struct FPlatformProcess
{
    static const wchar_t* UserName(bool bOnlyAlphaNumeric = true);
    // Epic's CreateSynchEvent: a new FEvent (FEventWin), the caller's to delete. Epic's GetSynchEventFromPool recycles
    // them; Core makes few.
    static FEvent* CreateSynchEvent(bool bIsManualReset = false);
};
