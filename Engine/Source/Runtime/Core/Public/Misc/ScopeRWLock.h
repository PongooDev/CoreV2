#pragma once

#include "HAL/CriticalSection.h"

enum FRWScopeLockType
{
    SLT_ReadOnly = 0,
    SLT_Write,
};

// Epic's FRWScopeLock (Misc/ScopeRWLock.h): holds the lock for its scope, shared or exclusive.
class FRWScopeLock
{
public:
    explicit FRWScopeLock(FRWLock& InLockObject, FRWScopeLockType InLockType)
        : LockObject(InLockObject), LockType(InLockType)
    {
        if (LockType != SLT_ReadOnly)
        {
            LockObject.WriteLock();
        }
        else
        {
            LockObject.ReadLock();
        }
    }

    ~FRWScopeLock()
    {
        if (LockType != SLT_ReadOnly)
        {
            LockObject.WriteUnlock();
        }
        else
        {
            LockObject.ReadUnlock();
        }
    }

    FRWScopeLock(const FRWScopeLock&) = delete;
    FRWScopeLock& operator=(const FRWScopeLock&) = delete;

private:
    FRWLock& LockObject;
    FRWScopeLockType LockType;
};
