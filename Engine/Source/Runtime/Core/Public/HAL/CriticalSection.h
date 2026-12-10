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

// Epic's FRWLock (HAL/CriticalSection.h), with its Windows body (FWindowsRWLock): a slim reader/writer lock.
class FRWLock
{
public:
    FRWLock()
    {
        InitializeSRWLock(&Mutex);
    }

    FRWLock(const FRWLock&) = delete;
    FRWLock& operator=(const FRWLock&) = delete;

    void ReadLock()
    {
        AcquireSRWLockShared(&Mutex);
    }

    void WriteLock()
    {
        AcquireSRWLockExclusive(&Mutex);
    }

    void ReadUnlock()
    {
        ReleaseSRWLockShared(&Mutex);
    }

    void WriteUnlock()
    {
        ReleaseSRWLockExclusive(&Mutex);
    }

private:
    SRWLOCK Mutex;
};
