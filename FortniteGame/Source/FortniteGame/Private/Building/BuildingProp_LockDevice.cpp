#include "pch.h"
#include "Building/BuildingProp_LockDevice.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLockDevice, Log, All);

// 11.00 (CL-9603448) strips the server half: LockObject, UnlockObject, Open and Close (slots 0x1CB-0x1CE of
// ABuildingProp_LockDevice_VFT 0x7FF6FD0CD6C8 in the 13338 IDB) are all the shared empty function, and the execs of
// ToggleLockedState / ToggleOpenState / HandleLockableObjectDestruction call it. execLockObject is folded with
// ABuildingTrap::execAddTriggerComponent (0x7FF6FA3724A0: one object parameter, then "call [rax+0E58h]").
// OnRep_CurrentLockState (0x7FF6F9A20340) is intact and does all the state's work, so a server that sets the state calls
// it itself, as Epic's server code does for its own replicated changes.
void ABuildingProp_LockDevice::LockObject(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    // OnRep_CurrentLockState reads InteractionCollisionComponent without a check.
    if (!InteractionCollisionComponent || CurrentLockState == ELockState::LOCKED)
    {
        return;
    }
    // Core's: ControllerInstigator isn't read. BP_KeyLockDevice passes the channel's instigator, or none from ResetDevice,
    // and checks who may use the device (its CanBeUsedBy / team options) before its channels get here.
    FlushNetDormancy();
    CurrentLockState = ELockState::LOCKED;
    OnRep_CurrentLockState();
    UE_LOG(LogFortLockDevice, Log, TEXT("ABuildingProp_LockDevice::LockObject: %s locked its door"), *GetName());
#endif
}

void ABuildingProp_LockDevice::OnRep_CurrentLockState()
{
    Reflection::FParams Params(StaticFunction_OnRep_CurrentLockState());
    Params.Call(this);
}

void ABuildingProp_LockDevice::LockObjectHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator)
{
    This->LockObject(ControllerInstigator);
}

void ABuildingProp_LockDevice::HookVTables()
{
#if WITH_SERVER_CODE
    // 11.00 adds the device.
    UClass* Class = StaticClass();
    UFunction* LockObjectFunction = Class ? FindStaticFunction_LockObject() : nullptr;
    if (!LockObjectFunction || !FindStaticFunction_OnRep_CurrentLockState() || !Member_InteractionCollisionComponent.IsAvailable() || !Member_CurrentLockState.IsAvailable())
    {
        return;
    }
    UObject* Default = Class->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t LockObjectIndex = Finder::ImplementationIndex(LockObjectFunction);
    if (!VTable || LockObjectIndex < 0)
    {
        Log::Error(L"Finder: ABuildingProp_LockDevice::LockObject slot not found");
        return;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[LockObjectIndex])))
    {
        Log::Info(L"Finder: ABuildingProp_LockDevice::LockObject (slot 0x{:X}) is native in this build", LockObjectIndex);
        return;
    }
    Hooks::SwapVTable(L"ABuildingProp_LockDevice::LockObject", VTable, LockObjectIndex, reinterpret_cast<void*>(&LockObjectHK));
    Log::Info(L"Finder: ABuildingProp_LockDevice::LockObject (slot 0x{:X}) is stripped, restored", LockObjectIndex);
#endif
}
