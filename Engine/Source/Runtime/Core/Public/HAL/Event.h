#pragma once

#include <cstdint>

// Epic's FEvent (HAL/Event.h): a synchronisation event, auto-reset (Trigger wakes one waiter, then it is reset) or
// manual-reset (it stays triggered until Reset). Made with FPlatformProcess::CreateSynchEvent; its Windows body
// (FEventWin) is in PlatformMisc.cpp.
class FEvent
{
public:
    virtual bool Create(bool bIsManualReset = false) = 0;
    virtual bool IsManualReset() = 0;
    virtual void Trigger() = 0;
    virtual void Reset() = 0;
    // WaitTime in milliseconds (MAX_uint32: forever); false when it timed out.
    virtual bool Wait(uint32_t WaitTime, const bool bIgnoreThreadIdleStats = false) = 0;

    bool Wait()
    {
        return Wait(0xFFFFFFFFu);
    }

    virtual ~FEvent() = default;
};
