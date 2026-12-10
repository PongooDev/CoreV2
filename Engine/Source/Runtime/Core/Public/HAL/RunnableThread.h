#pragma once

#include "Containers/UnrealString.h"

#include <cstdint>

class FRunnable;

// Epic's EThreadPriority (GenericPlatform/GenericPlatformAffinity.h).
enum EThreadPriority
{
    TPri_Normal,
    TPri_AboveNormal,
    TPri_BelowNormal,
    TPri_Highest,
    TPri_Lowest,
    TPri_SlightlyBelowNormal,
    TPri_TimeCritical,
    TPri_Num,
};

// Epic's FRunnableThread (HAL/RunnableThread.h): a thread running an FRunnable, made by Create. Core's own threads
// are Windows threads (FRunnableThreadWin, in ThreadingBase.cpp, as the engine's are), not the build's: the engine's
// FRunnableThread::Create isn't reachable on every build Core supports, and 1.1 to 1.9 start Core before the engine.
// Deleting the FRunnableThread kills the thread (Kill(true)).
class FRunnableThread
{
public:
    static FRunnableThread* Create(FRunnable* InRunnable, const wchar_t* ThreadName, uint32_t InStackSize = 0, EThreadPriority InThreadPri = TPri_Normal);

    virtual ~FRunnableThread() = default;

    // Stop on the runnable, and with bShouldWait the wait for Run to return.
    virtual bool Kill(bool bShouldWait = true) = 0;
    virtual void WaitForCompletion() = 0;

    uint32_t GetThreadID() const
    {
        return ThreadID;
    }

    const FString& GetThreadName() const
    {
        return ThreadName;
    }

protected:
    virtual bool CreateInternal(FRunnable* InRunnable, const wchar_t* InThreadName, uint32_t InStackSize, EThreadPriority InThreadPri) = 0;

    FString ThreadName;
    FRunnable* Runnable = nullptr;
    uint32_t ThreadID = 0;
};
