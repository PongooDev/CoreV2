#include "pch.h"
#include "OnlineSubsystemImpl.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Misc/ScopeLock.h"

static FCriticalSection HookVTablesCritical;
static bool bHookVTablesTried = false;

void FOnlineSubsystemImpl::Hook()
{
    Hooks::Detour(L"FOnlineSubsystemImpl::IsDedicated", reinterpret_cast<void*>(Natives::FOnlineSubsystemImpl_IsDedicated), &IsDedicatedHK, nullptr);
}

void FOnlineSubsystemImpl::HookVTables()
{
    const std::vector<void**> Slots = Finder::ReadOnlySlotsHolding(reinterpret_cast<uintptr_t>(Natives::FOnlineSubsystemImpl_IsDedicated));
    if (Slots.empty())
    {
        Log::Error(L"FOnlineSubsystemImpl::IsDedicated is in no vtable, the online subsystem starts as a client's");
        return;
    }
    bRecordSubsystems = true;
    for (void** Slot : Slots)
    {
        Hooks::SwapVTable(L"FOnlineSubsystemImpl::IsDedicated", Slot, 0, reinterpret_cast<void*>(&IsDedicatedHK));
    }
}

bool FOnlineSubsystemImpl::HookVTablesOnce()
{
    FScopeLock Lock(&HookVTablesCritical);
    if (bHookVTablesTried)
    {
        return false;
    }
    bHookVTablesTried = true;
    if (!Finder::ResolveOnlineSubsystemIsDedicated())
    {
        return false;
    }
    HookVTables();
    return true;
}

bool FOnlineSubsystemImpl::RunBeforeFirstDedicatedCheck()
{
    if (void (*Callback)() = BeforeFirstDedicatedCheck.Exchange(nullptr))
    {
        Callback();
        return true;
    }
    return false;
}

void FOnlineSubsystemImpl::Remember(const FOnlineSubsystemImpl* Subsystem)
{
    for (TAtomic<const FOnlineSubsystemImpl*>& Slot : Subsystems)
    {
        const FOnlineSubsystemImpl* Expected = nullptr;
        if (Slot.Load() == Subsystem || Slot.CompareExchange(Expected, Subsystem) || Expected == Subsystem)
        {
            return;
        }
    }
}

bool FOnlineSubsystemImpl::IsDedicatedHK(const FOnlineSubsystemImpl* This)
{
    if (void (*Callback)() = BeforeFirstDedicatedCheck.Exchange(nullptr))
    {
        Callback();
    }
    if (bRecordSubsystems)
    {
        Remember(This);
    }
    return This->IsDedicated();
}
