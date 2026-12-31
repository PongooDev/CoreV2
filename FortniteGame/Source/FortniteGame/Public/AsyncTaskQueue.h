#pragma once

#include "Delegates/Delegate.h"
#include "Reflection.h"
#include "UObject/Object.h"
#include "UObject/ScriptDelegates.h"

struct FAsyncTaskResult;

// One step of a UAsyncTaskQueue (6.20's playspaces to 9.41): the owner it runs for and the delegate that starts it.
// 10.00 drops the class; its queue holds the steps' delegates themselves.
class UAsyncTask : public UObject
{
    DefineUnrealClass(UAsyncTask, FortniteGame)
};

// A queue of async steps that run one after another (from 6.20; 7.00 keeps one per island space, AFortVolume::TaskQueue).
// A step is a delegate that starts it and returns the delegate its end broadcasts (an FAsyncTaskResult), or null when it
// is done at once; the queue binds its OnAsyncTaskFinished to that and runs the next step then. Epic's island loads and
// resets are built on it: UFortLevelSaveComponent::BeginRestrictedPlotLoad (7.00 0xF363B0) and
// AFortVolumeManager::ResetVolumeAndLevelRecord (0xDA0E70) add their steps and start the queue.
class UAsyncTaskQueue : public UObject
{
    DefineUnrealClass(UAsyncTaskQueue, FortniteGame)

public:
    // The step running now (null when the queue is idle). Gone in 10.00, which has an unreflected bIsExecuting.
    DefineUProperty(UAsyncTask*, CurrentTask)

    // TDelegate<FOnAsyncTaskFinished*()>: starts a step, and returns the delegate its end broadcasts.
    using FAsyncTaskDelegate = TBaseDelegate<FMulticastScriptDelegate*>;

    // Whether the build's queue was found (Natives::UAsyncTaskQueue_Add and _Start, from 7.00).
    static bool IsAvailable();

    // UAsyncTaskQueue::Add (21.40's name; 7.00 0xBA90E0): a step for Owner (skipped if Owner is gone when its turn
    // comes), at the end of the queue. 10.00's Add (0x10FC210) takes no owner, so Owner is unused there.
    void Add(UObject* Owner, const FAsyncTaskDelegate& Task);
    // The queue's start (7.00 0xBADE10): the next step runs unless one is running already.
    void Start();

    // TDelegate<void(const FAsyncTaskResult&)>: run with the last step's result once the queue is empty.
    using FOnQueueComplete = TBaseDelegate<void, const FAsyncTaskResult&>;
    // Whether the build has the start that takes one (Natives::UAsyncTaskQueue_StartWithCompletion, 10.40+).
    static bool CanStartWithCompletion();
    // That start (10.40 0x110C4A0), as BeginRestrictedPlotLoad starts an island's load: OnComplete added to the
    // queue's completion list, then the start above.
    void Start(FOnQueueComplete&& OnComplete);

    // Whether no step waits (the game's own; a step that is running has left the queue). False where it wasn't found.
    bool IsEmpty() const;
    static bool HasIsEmpty();

    // UAsyncTaskQueue::CurrentTask's offset (-1 without it), for the finder of Start.
    static int32_t CurrentTaskOffset();
};
