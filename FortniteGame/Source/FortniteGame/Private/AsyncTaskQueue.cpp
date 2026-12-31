#include "pch.h"
#include "AsyncTaskQueue.h"
#include "Natives.h"
#include "UObject/WeakObjectPtr.h"

bool UAsyncTaskQueue::IsAvailable()
{
    return StaticClass() && Natives::UAsyncTaskQueue_Add && (Natives::UAsyncTaskQueue_Start || Natives::UAsyncTaskQueue_ExecuteNextTask);
}

void UAsyncTaskQueue::Add(UObject* Owner, const FAsyncTaskDelegate& Task)
{
    if (!Natives::UAsyncTaskQueue_Add || !Task.IsBound())
    {
        return;
    }
    if (!Natives::UAsyncTaskQueue_AddTakesOwner)
    {
        // 10.00: the delegate alone, copied into the queue's new node; it is the step's UObject that is checked when its
        // turn comes (the delegate's IsSafeToExecute).
        reinterpret_cast<void (*)(UObject*, const void*)>(Natives::UAsyncTaskQueue_Add)(this, &Task);
        return;
    }
    // The owner by reference (7.00 reads its index and serial number off rdx), the delegate copied into the new task.
    const FWeakObjectPtr WeakOwner(Owner);
    Natives::UAsyncTaskQueue_Add(this, WeakOwner, &Task);
}

void UAsyncTaskQueue::Start()
{
    if (Natives::UAsyncTaskQueue_Start)
    {
        Natives::UAsyncTaskQueue_Start(this);
    }
    else if (Natives::UAsyncTaskQueue_ExecuteNextTask)
    {
        // As 16.00's callers have it inlined (the reset, 0x4EC2AE6).
        bool& bIsExecuting = *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(this) + Natives::UAsyncTaskQueue_ExecutingOffset);
        if (!bIsExecuting)
        {
            bIsExecuting = true;
            Natives::UAsyncTaskQueue_ExecuteNextTask(this);
        }
    }
}

bool UAsyncTaskQueue::CanStartWithCompletion()
{
    return IsAvailable() && Natives::UAsyncTaskQueue_StartWithCompletion;
}

void UAsyncTaskQueue::Start(FOnQueueComplete&& OnComplete)
{
    if (!Natives::UAsyncTaskQueue_StartWithCompletion)
    {
        Start();
        return;
    }
    // The native copies the delegate into its list and unbinds the one it was given.
    Natives::UAsyncTaskQueue_StartWithCompletion(this, &OnComplete);
}

bool UAsyncTaskQueue::IsEmpty() const
{
    if (Natives::UAsyncTaskQueue_IsEmpty)
    {
        return Natives::UAsyncTaskQueue_IsEmpty(this);
    }
    // TQueue::IsEmpty: Tail->NextNode is null.
    return Natives::UAsyncTaskQueue_TailOffset > 0
        && !**reinterpret_cast<void** const*>(reinterpret_cast<const uint8_t*>(this) + Natives::UAsyncTaskQueue_TailOffset);
}

bool UAsyncTaskQueue::HasIsEmpty()
{
    return Natives::UAsyncTaskQueue_IsEmpty || Natives::UAsyncTaskQueue_TailOffset > 0;
}

int32_t UAsyncTaskQueue::CurrentTaskOffset()
{
    return Member_CurrentTask.IsAvailable() ? Member_CurrentTask.GetOffsetChecked() : -1;
}
