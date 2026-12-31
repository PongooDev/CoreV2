#include "pch.h"
#include "UObject/Class.h"
#include "Finder.h"
#include "Hooks.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMisc.h"
#include "ObjectLayout.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"

DEFINE_LOG_CATEGORY_STATIC(LogScriptCore, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogScriptCore)

void UObject::ProcessEvent(UFunction* Function, void* Parms)
{
    if (!Function)
    {
        UE_LOG(LogScriptCore, Error, TEXT("ProcessEvent on %s with no function"), *GetName());
        return;
    }

    if (Natives::ProcessEventIndex < 0 && !Finder::ResolveProcessEvent())
    {
        return;
    }

    using FProcessEvent = void (*)(UObject*, UFunction*, void*);
    void** VTable = *reinterpret_cast<void***>(this);
    reinterpret_cast<FProcessEvent>(VTable[Natives::ProcessEventIndex])(this, Function, Parms);
}

UFunction* UObject::FindFunction(FName InName) const
{
    return GetClass()->FindFunctionByName(InName);
}

UFunction* UObject::FindFunctionChecked(FName InName) const
{
    UFunction* Result = FindFunction(InName);
    if (!Result)
    {
        // Epic's is UE_LOG(LogScriptCore, Fatal, ...); Core's fatal path (Log::Fatal: written, then the process ends) is kept,
        // as an engine Fatal would go through the build's own crash handling instead.
        Log::Fatal(L"Failed to find function {} in {}", *InName.ToString(), *GetFullName());
    }

    return Result;
}

UObject* UObject::GetArchetypeFromRequiredInfo(UClass* Class, UObject* Outer, FName Name, EObjectFlags ObjectFlags)
{
    return Natives::UObject_GetArchetypeFromRequiredInfo(Class, Outer, Name, static_cast<int32_t>(ObjectFlags), false);
}

UWorld* UObject::GetWorld() const
{
    if (Natives::UObject_GetWorldIndex < 0 && !Finder::ResolveObjectGetWorld())
    {
        return nullptr;
    }
    return CallVirtual<UWorld*>(this, Natives::UObject_GetWorldIndex);
}

bool UObject::NeedsLoadForClient() const
{
    return CallVirtual<bool>(this, Natives::UObject_NeedsLoadForClientIndex);
}

bool UObject::NeedsLoadForServer() const
{
    return CallVirtual<bool>(this, Natives::UObject_NeedsLoadForServerIndex);
}

bool UObject::CanCreateInCurrentContext(UObject* Template)
{
    check(Template);

    if (IsRunningDedicatedServer())
    {
        return Template->NeedsLoadForServer();
    }

    if (IsRunningClientOnly())
    {
        return Template->NeedsLoadForClient();
    }

    if (IsRunningGame())
    {
        return Template->NeedsLoadForClient() || Template->NeedsLoadForServer();
    }

    return true;
}

void UObject::Hook()
{
    if (uint8_t* InlinedCall = Sites::SpawnActorCanCreateInCurrentContextCall)
    {
        // The virtual call passes the template in rcx, this function's own argument.
        Hooks::RedirectCall(L"UObject::CanCreateInCurrentContext (inlined into UWorld::SpawnActor)", InlinedCall, reinterpret_cast<void*>(&CanCreateInCurrentContext));
        return;
    }
    Hooks::Detour(L"UObject::CanCreateInCurrentContext", reinterpret_cast<void*>(Natives::UObject_CanCreateInCurrentContext), &CanCreateInCurrentContext, nullptr);
}
