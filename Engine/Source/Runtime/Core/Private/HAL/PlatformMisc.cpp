#include "pch.h"
#include "HAL/PlatformMisc.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Natives.h"

const wchar_t* FPlatformMisc::GameDir()
{
    return Natives::FPlatformMisc_GameDir();
}

const wchar_t* FPlatformProcess::UserName(bool bOnlyAlphaNumeric)
{
    return Natives::FPlatformProcess_UserName(bOnlyAlphaNumeric);
}

// Epic's FEventWin (Windows/WindowsPlatformProcess.h): FEvent on a Windows event.
class FEventWin : public FEvent
{
public:
    ~FEventWin() override
    {
        if (Event != nullptr)
        {
            CloseHandle(Event);
        }
    }

    bool Create(bool bIsManualReset = false) override
    {
        Event = CreateEventW(nullptr, bIsManualReset, FALSE, nullptr);
        ManualReset = bIsManualReset;
        return Event != nullptr;
    }

    bool IsManualReset() override
    {
        return ManualReset;
    }

    void Trigger() override
    {
        SetEvent(Event);
    }

    void Reset() override
    {
        ResetEvent(Event);
    }

    bool Wait(uint32_t WaitTime, const bool bIgnoreThreadIdleStats = false) override
    {
        return WaitForSingleObject(Event, WaitTime) == WAIT_OBJECT_0;
    }

private:
    HANDLE Event = nullptr;
    bool ManualReset = false;
};

FString FPlatformProcess::GetModulesDirectory()
{
    HMODULE Module = nullptr;
    wchar_t Path[MAX_PATH] = {};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&FPlatformProcess::GetModulesDirectory), &Module)
        || !GetModuleFileNameW(Module, Path, MAX_PATH))
    {
        return FString();
    }
    const FString FullPath = Path;
    int32_t Slash = FullPath.Len() - 1;
    while (Slash >= 0 && FullPath[Slash] != L'\\' && FullPath[Slash] != L'/')
    {
        --Slash;
    }
    return FullPath.Left(Slash + 1);
}

FEvent* FPlatformProcess::CreateSynchEvent(bool bIsManualReset)
{
    FEvent* Event = new FEventWin();
    if (!Event->Create(bIsManualReset))
    {
        delete Event;
        Event = nullptr;
    }
    return Event;
}
