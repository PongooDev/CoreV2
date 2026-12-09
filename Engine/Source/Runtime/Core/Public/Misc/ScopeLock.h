#pragma once

#include "HAL/CriticalSection.h"

// Epic's FScopeLock (Misc/ScopeLock.h): holds the critical section for its scope.
class FScopeLock
{
public:
    explicit FScopeLock(FCriticalSection* InSynchObject)
        : SynchObject(InSynchObject)
    {
        SynchObject->Lock();
    }

    ~FScopeLock()
    {
        SynchObject->Unlock();
    }

    FScopeLock(const FScopeLock&) = delete;
    FScopeLock& operator=(const FScopeLock&) = delete;

private:
    FCriticalSection* SynchObject;
};
