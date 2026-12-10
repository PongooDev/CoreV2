#include "pch.h"
#include "CoreGlobals.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Natives.h"

bool IsInGameThread()
{
    if (Natives::GIsGameThreadIdInitialized && *Natives::GIsGameThreadIdInitialized)
    {
        return GetCurrentThreadId() == *Natives::GGameThreadId;
    }

    return true;
}

// Epic's FRunnableThreadWin (Windows/WindowsRunnableThread.h): FRunnableThread on a Windows thread. Create waits until
// the runnable's Init has run on it.
class FRunnableThreadWin : public FRunnableThread
{
public:
    ~FRunnableThreadWin() override
    {
        if (Thread != nullptr)
        {
            Kill(true);
        }
        delete ThreadInitSyncEvent;
        ThreadInitSyncEvent = nullptr;
    }

    bool Kill(bool bShouldWait = true) override
    {
        if (Runnable)
        {
            Runnable->Stop();
        }
        if (bShouldWait)
        {
            WaitForSingleObject(Thread, INFINITE);
        }
        CloseHandle(Thread);
        Thread = nullptr;
        return true;
    }

    void WaitForCompletion() override
    {
        WaitForSingleObject(Thread, INFINITE);
    }

protected:
    bool CreateInternal(FRunnable* InRunnable, const wchar_t* InThreadName, uint32_t InStackSize, EThreadPriority InThreadPri) override
    {
        Runnable = InRunnable;
        ThreadName = InThreadName ? InThreadName : L"Unnamed";
        ThreadInitSyncEvent = FPlatformProcess::CreateSynchEvent(true);
        DWORD Id = 0;
        Thread = CreateThread(nullptr, InStackSize, _ThreadProc, this, STACK_SIZE_PARAM_IS_A_RESERVATION | CREATE_SUSPENDED, &Id);
        if (Thread == nullptr)
        {
            Runnable = nullptr;
            return false;
        }
        ThreadID = Id;
        // Epic names the thread with the debugger exception (SetThreadName); Core's crash handler sees every exception,
        // so the name goes through SetThreadDescription (Windows 10 1607 and later) when there is one.
        using FSetThreadDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
        if (const auto SetThreadDescription = reinterpret_cast<FSetThreadDescription>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")))
        {
            SetThreadDescription(Thread, *ThreadName);
        }
        SetThreadPriority(Thread, TranslateThreadPriority(InThreadPri));
        ResumeThread(Thread);
        if (ThreadInitSyncEvent)
        {
            ThreadInitSyncEvent->Wait();
        }
        return true;
    }

private:
    static int TranslateThreadPriority(EThreadPriority Priority)
    {
        switch (Priority)
        {
        case TPri_AboveNormal: return THREAD_PRIORITY_HIGHEST;
        case TPri_BelowNormal: return THREAD_PRIORITY_BELOW_NORMAL;
        case TPri_Highest: return THREAD_PRIORITY_HIGHEST;
        case TPri_TimeCritical: return THREAD_PRIORITY_HIGHEST;
        case TPri_Lowest: return THREAD_PRIORITY_LOWEST;
        case TPri_SlightlyBelowNormal: return THREAD_PRIORITY_NORMAL - 1;
        default: return THREAD_PRIORITY_NORMAL;
        }
    }

    static DWORD WINAPI _ThreadProc(LPVOID pThis)
    {
        return static_cast<FRunnableThreadWin*>(pThis)->Run();
    }

    uint32_t Run()
    {
        uint32_t ExitCode = 1;
        if (Runnable->Init())
        {
            if (ThreadInitSyncEvent)
            {
                ThreadInitSyncEvent->Trigger();
            }
            ExitCode = Runnable->Run();
            Runnable->Exit();
        }
        else if (ThreadInitSyncEvent)
        {
            ThreadInitSyncEvent->Trigger();
        }
        return ExitCode;
    }

    HANDLE Thread = nullptr;
    FEvent* ThreadInitSyncEvent = nullptr;
};

FRunnableThread* FRunnableThread::Create(FRunnable* InRunnable, const wchar_t* ThreadName, uint32_t InStackSize, EThreadPriority InThreadPri)
{
    FRunnableThread* NewThread = new FRunnableThreadWin();
    if (!NewThread->CreateInternal(InRunnable, ThreadName, InStackSize, InThreadPri))
    {
        delete NewThread;
        NewThread = nullptr;
    }
    return NewThread;
}
