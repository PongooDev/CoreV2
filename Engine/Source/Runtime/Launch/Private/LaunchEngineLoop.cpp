#include "pch.h"
#include "LaunchEngineLoop.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Natives.h"
#include "Packed.h"

// The packed builds' hooks after PreInit (HookAfterPreInit*, ServerAtStart). HookIdleMode also runs from
// FEngineLoop::Hook, before the engine exists on 1.1 to 1.9, so it writes Core's log directly.
DEFINE_LOG_CATEGORY_STATIC(LogInit, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogInit)

// bEngineUp: PreInit has run, so the console manager and its variables exist (a packed build's late hooks).
static void HookIdleMode(bool bEngineUp)
{
    if (uint8_t* IdleCheck = Sites::ShouldUseIdleModeCheck)
    {
        uint8_t NotWindowed[7] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90 };
        *reinterpret_cast<int32_t*>(NotWindowed + 1) = static_cast<int32_t>(Sites::ShouldUseIdleModeFalse - (IdleCheck + 5));
        Hooks::WriteBytes(L"FEngineLoop::ShouldUseIdleMode SupportsWindowedMode", IdleCheck, NotWindowed);
    }
    else if (Sites::ShouldUseIdleModeInlinedBranch)
    {
        // 5.0 (UE 4.21) inlines ShouldUseIdleMode into FEngineLoop::Tick, where bIdleMode needs
        // CVarIdleWhenNotForeground.GetValueOnGameThread() to be non-zero, so the variable is turned off through the
        // console manager instead of patching the engine's branch.
        IConsoleVariable* IdleWhenNotForeground = bEngineUp ? IConsoleManager::Get().FindConsoleVariable(L"t.IdleWhenNotForeground") : nullptr;
        if (!IdleWhenNotForeground)
        {
            Log::Error(L"FEngineLoop: t.IdleWhenNotForeground {}, the server may idle without focus", bEngineUp ? L"is not registered" : L"can't be set before PreInit");
            return;
        }
        IdleWhenNotForeground->Set(0, ECVF_SetByCode);
        Log::Info(L"FEngineLoop: t.IdleWhenNotForeground set to {} (ShouldUseIdleMode is inlined into Tick)", IdleWhenNotForeground->GetInt());
    }
}

// The build's Config/Windows/WindowsEngine.ini sets p.IterationsPerTimeSlice = 0 (best guess: Epic's Linux servers didn't
// read this ini). Chaos then can't refresh the tree the scene queries use: FPBDRigidsEvolutionBase's acceleration structure
// task (13.20 0x3EBE350, 13.00 0x3DFFB20) counts a tree it has just made as still in progress, but without time slices that
// tree is complete at once, so the next step makes it again and ComputeIntermediateSpatialAcceleration (13.20 0x3EB8880)
// never swaps it in. Everything spawned since stays in the old tree's dirty list, which every sweep walks (6,400 entries, a
// quarter of the game thread, in a 13.20 match).
static void RestoreServerTimeSlice()
{
    IConsoleVariable* IterationsPerTimeSlice = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"p.IterationsPerTimeSlice") : nullptr;
    if (!IterationsPerTimeSlice || IterationsPerTimeSlice->GetInt() != 0)
    {
        return;
    }

    // 13.00's and 13.20's own default (0x839AFDC, 0x851145C). It can't be read back once the ini has replaced it.
    constexpr int32_t DefaultIterationsPerTimeSlice = 4000;
    IterationsPerTimeSlice->Set(DefaultIterationsPerTimeSlice, ECVF_SetByCode);
    UE_LOG(LogInit, Log, TEXT("FEngineLoop: p.IterationsPerTimeSlice set to %d (the Windows ini's 0 stops the physics tree's refresh)"), IterationsPerTimeSlice->GetInt());
}

// The build's DefaultScalability.ini turns the animation budget on (a.Budget.Enabled, 0 in the engine) in its quality
// levels, which a client applies and Epic's dedicated servers didn't (best guess: scalability is a client's setting).
// AFortGameStateAthena then enables the world's allocator without a net mode test (13.20 0x1DF9F80, 13.30 0x1E678A0), and a
// mesh registered with it (13.30 0xDEC7E0) is under external tick rate control: USkeletalMeshComponent::TickPose does
// nothing until the allocator asks for it. On 13.30 the players' meshes are registered, and their pose is ticked only by
// their client's moves (bOnlyAllowAutonomousTickPose), so no montage of theirs ever moved on the server. Set before any
// world, by code, so the scalability groups applied later don't change it back.
static void DisableServerAnimationBudget()
{
    IConsoleVariable* AnimationBudget = Natives::IConsoleManager_Singleton ? IConsoleManager::Get().FindConsoleVariable(L"a.Budget.Enabled") : nullptr;
    if (!AnimationBudget)
    {
        return;
    }

    AnimationBudget->Set(0, ECVF_SetByCode);
    UE_LOG(LogInit, Log, TEXT("FEngineLoop: a.Budget.Enabled set to %d (a client's scalability setting)"), AnimationBudget->GetInt());
}

// UGameplayCueManager::ShouldSuppressGameplayCues (15.20 0xA8EE50) keeps a dedicated server from playing cues itself
// (IsDedicatedServerForGameplayCue, IsRunningDedicatedServer: false in a client build, so Core's servers play them). 15.20's sand
// tunnelling cue (GCNL_SurfaceChange_Sand_Burrowed_C, native tick 0x1D45640) reads its audio component without a test, which a server
// doesn't have, and the server crashed as a bot tunnelled. The manager's own switch for the same early out; what is sent to the clients
// doesn't ask it. Older builds play them too, without a crash known.
static void DisableServerGameplayCues()
{
    constexpr uint32_t FirstChangelistWithoutTest = 15070882;
    IConsoleVariable* DisableGameplayCues = Packed::Changelist() >= FirstChangelistWithoutTest && Natives::IConsoleManager_Singleton
        ? IConsoleManager::Get().FindConsoleVariable(L"AbilitySystem.DisableGameplayCues") : nullptr;
    if (!DisableGameplayCues)
    {
        return;
    }

    DisableGameplayCues->Set(1, ECVF_SetByCode);
    UE_LOG(LogInit, Log, TEXT("FEngineLoop: AbilitySystem.DisableGameplayCues set to %d (a dedicated server plays none itself)"), DisableGameplayCues->GetInt());
}

// 15.20's DefaultEngine.ini lost 15.10's "p.UseAsyncInterpolation = 0", so its own default runs: 1 (0x8FA9EA0; 15.21 0x8FAE820).
// Chaos steps on its own time (p.DefaultAsyncDt, 0.03333 in both inis) and with it the game reads each body between two steps, late.
// The boat's floats push by the speed the game reads (UFortVehiclePontoonsComponent, BuoyancyDamp2 with its square), so they
// pushed on after it had stopped sinking: MeatballVehicle_L_C jumped 300 to 400 out of every lake for good, without a driver too,
// and a driven body stood still for three ticks after each of the driver's states. A driver's client simulates the boat itself: the
// backend's DefaultEngine.ini gives it the same value.
static void DisableServerPhysicsInterpolation()
{
    constexpr uint32_t FirstChangelistWithoutLine = 15070882;
    IConsoleVariable* UseAsyncInterpolation = Packed::Changelist() >= FirstChangelistWithoutLine && Natives::IConsoleManager_Singleton
        ? IConsoleManager::Get().FindConsoleVariable(L"p.UseAsyncInterpolation") : nullptr;
    if (!UseAsyncInterpolation || UseAsyncInterpolation->GetInt() == 0)
    {
        return;
    }

    UseAsyncInterpolation->Set(0, ECVF_SetByCode);
    UE_LOG(LogInit, Log, TEXT("FEngineLoop: p.UseAsyncInterpolation set to %d, as 15.10's ini has it (a boat bounces on the water with it)"), UseAsyncInterpolation->GetInt());
}

// From UE 4.26 (13.00) the navigation system keeps the task of its asynchronous path searches (14.00 TriggerAsyncQueries
// 0x5194A50) and the game thread waits for it at the end of every world tick (PostponeAsyncQueries 0x5189F80, on
// FWorldDelegates::OnWorldPostActorTick). The task goes to the Background threads by default, which Windows runs at -2
// (TranslateThreadPriority 0x33B6AA0; Normal task threads -1, High 0, the game thread +1). In a server process of the normal
// priority class both are below every other program's threads, so on a busy PC the task gets no time and the game thread
// stands still with it (14.00, 8 busy threads on 8 processors: 26 of 40 s, up to 6 s at a time, and none with High). High
// shares with the other programs and stays below the game thread. Core Launcher starts servers above normal, where even
// Background holds. Epic's server had processors of its own. 12.61 and older don't wait.
static void RaiseServerPathfindingPriority()
{
    constexpr uint32_t FirstChangelistThatWaits = 13649278;
    if (Packed::Changelist() < FirstChangelistThatWaits || !Natives::IConsoleManager_Singleton || !Natives::GetGlobalLogSingleton)
    {
        return;
    }

    // A command (FAutoConsoleTaskPriority), not a variable, so an ini can't have set it; one typed or given with -ExecCmds
    // runs later and wins. Its words are Normal, High and Background.
    IConsoleObject* const Priority = IConsoleManager::Get().FindConsoleObject(L"TaskGraph.TaskPriorities.NavTriggerAsyncQueries");
    IConsoleCommand* const Command = Priority ? Priority->AsCommand() : nullptr;
    if (!Command)
    {
        UE_LOG(LogInit, Warning, TEXT("FEngineLoop: TaskGraph.TaskPriorities.NavTriggerAsyncQueries not found, the server may stand still while bots look for their way on a busy PC"));
        return;
    }
    const bool bSet = Command->Execute(TArray<FString>{ FString(L"High") }, nullptr, *GLog);
    UE_LOG(LogInit, Log, TEXT("FEngineLoop: TaskGraph.TaskPriorities.NavTriggerAsyncQueries %s High (Background starves on a busy PC, and the game thread waits for it)"), bSet ? TEXT("set to") : TEXT("refused"));
}

void FEngineLoop::Hook()
{
    uint8_t* RegularClient = Sites::PreInitRegularClient;
    if (!RegularClient)
    {
        return;
    }

    const uint8_t IsServer[] = { 0xC6, 0x05, RegularClient[6], RegularClient[7], RegularClient[8], RegularClient[9], 0x01 };
    const uint8_t IsClient[] = { 0xC6, 0x05, RegularClient[13], RegularClient[14], RegularClient[15], RegularClient[16], 0x00 };
    Hooks::WriteBytes(L"FEngineLoop::PreInit GIsServer", RegularClient + 3, IsServer);
    Hooks::WriteBytes(L"FEngineLoop::PreInit GIsClient", RegularClient + 10, IsClient);

    for (uint8_t* Check : Sites::PreInitDedicatedServerChecks)
    {
        Hooks::SkipBranch(L"FEngineLoop::PreInit IsRunningDedicatedServer", Check);
    }

    HookIdleMode(false);
}

void FEngineLoop::HookAfterPreInit()
{
    if (!Natives::GIsServer || !Natives::GIsClient)
    {
        UE_LOG(LogInit, Error, TEXT("FEngineLoop: GIsServer or GIsClient not found, the engine stays a client"));
    }
    else
    {
        *Natives::GIsServer = true;
        *Natives::GIsClient = false;
        UE_LOG(LogInit, Log, TEXT("FEngineLoop: GIsServer on, GIsClient off (after PreInit)"));
    }

    HookIdleMode(true);
    RestoreServerTimeSlice();
    DisableServerAnimationBudget();
    DisableServerGameplayCues();
    DisableServerPhysicsInterpolation();
    RaiseServerPathfindingPriority();
}

void FEngineLoop::HookAfterPreInitUntilStart()
{
    if (!Natives::GIsServer || !Natives::GIsClient)
    {
        UE_LOG(LogInit, Error, TEXT("FEngineLoop: GIsServer or GIsClient not found, the engine stays a client"));
    }
    else
    {
        *Natives::GIsClient = false;
        UE_LOG(LogInit, Log, TEXT("FEngineLoop: GIsClient off (after PreInit), GIsServer on once the engine starts"));
    }

    HookIdleMode(true);
    RestoreServerTimeSlice();
    DisableServerAnimationBudget();
    DisableServerGameplayCues();
    DisableServerPhysicsInterpolation();
    RaiseServerPathfindingPriority();
}

void FEngineLoop::ServerAtStart()
{
    if (Natives::GIsServer)
    {
        *Natives::GIsServer = true;
        UE_LOG(LogInit, Log, TEXT("FEngineLoop: GIsServer on (engine start)"));
    }
}
