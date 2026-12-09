#pragma once

// Epic's FCriticalSection (HAL/CriticalSection.h), with its Windows body (FWindowsCriticalSection): a recursive lock.
class FCriticalSection
{
public:
    FCriticalSection()
    {
        InitializeCriticalSection(&CriticalSection);
    }

    ~FCriticalSection()
    {
        DeleteCriticalSection(&CriticalSection);
    }

    FCriticalSection(const FCriticalSection&) = delete;
    FCriticalSection& operator=(const FCriticalSection&) = delete;

    void Lock()
    {
        EnterCriticalSection(&CriticalSection);
    }

    void Unlock()
    {
        LeaveCriticalSection(&CriticalSection);
    }

private:
    CRITICAL_SECTION CriticalSection;
};
