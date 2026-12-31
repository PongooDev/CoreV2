#include "pch.h"
#include "Building/BuildingProp_LockDevice.h"
#include "Building/BuildingWall.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortLockDevice, Log, All);

static void SetLockState(ABuildingProp_LockDevice* LockDevice, ELockState NewLockState);
static void SetDoorOpen(ABuildingProp_LockDevice* LockDevice, bool bOpen, AController* ControllerInstigator);

// 11.00 (CL-9603448) strips the server half: LockObject, UnlockObject, Open and Close (slots 0x1CB-0x1CE of
// ABuildingProp_LockDevice_VFT 0x7FF6FD0CD6C8 in the 13338 IDB) are all the shared empty function, and the exec shared by
// ToggleLockedState / ToggleOpenState / HandleLockableObjectDestruction (0x7FF6FA365FB0, one object parameter) calls it.
// execLockObject is folded with ABuildingTrap::execAddTriggerComponent (0x7FF6FA3724A0: "call [rax+0E58h]"); execUnlockObject
// 0x7FF6FA3731F0, execOpen 0x7FF6FA3728D0 and execClose 0x7FF6FA3720F0 call +0xE60 / +0xE68 / +0xE70.
// OnRep_CurrentLockState (0x7FF6F9A20340) and OnRep_LockableObject (0x7FF6F9A20490) are intact and do the state's work,
// so a server that sets the state calls them itself, as Epic's server code does for its own replicated changes.
// Nothing in 11.00 writes LockableObject: 21.40's FindAndStoreAClosestLockableActor (a UFunction there, none in 11.00)
// is gone with its caller, while EndPlay (0x7FF6F9A12030) still unbinds the door's OnDestroyed and restores its response.
void ABuildingProp_LockDevice::LockObject(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    // OnRep_CurrentLockState reads InteractionCollisionComponent without a check.
    if (!HasInteractionCollision() || CurrentLockState == ELockState::LOCKED)
    {
        return;
    }
    // Core's: ControllerInstigator isn't read. BP_KeyLockDevice passes the channel's instigator, or none from ResetDevice,
    // and checks who may use the device (its CanBeUsedBy / team options) before its channels get here.
    FindAndStoreAClosestLockableActor();
    SetLockState(this, ELockState::LOCKED);
    UE_LOG(LogFortLockDevice, Log, TEXT("ABuildingProp_LockDevice::LockObject: %s locked %s"), *GetName(), LockableObject ? *LockableObject->GetName() : TEXT("no door"));
#endif
}

void ABuildingProp_LockDevice::UnlockObject(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !HasInteractionCollision() || CurrentLockState == ELockState::UNLOCKED)
    {
        return;
    }
    FindAndStoreAClosestLockableActor();
    SetLockState(this, ELockState::UNLOCKED);
    UE_LOG(LogFortLockDevice, Log, TEXT("ABuildingProp_LockDevice::UnlockObject: %s unlocked %s"), *GetName(), LockableObject ? *LockableObject->GetName() : TEXT("no door"));
#endif
}

void ABuildingProp_LockDevice::Open(AController* ControllerInstigator)
{
    SetDoorOpen(this, true, ControllerInstigator);
}

void ABuildingProp_LockDevice::Close(AController* ControllerInstigator)
{
    SetDoorOpen(this, false, ControllerInstigator);
}

void ABuildingProp_LockDevice::ToggleLockedState(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    // BP_KeyLockDevice calls this when its lock and unlock channels are the same one.
    if (CurrentLockState == ELockState::LOCKED)
    {
        UnlockObject(ControllerInstigator);
    }
    else
    {
        LockObject(ControllerInstigator);
    }
#endif
}

void ABuildingProp_LockDevice::ToggleOpenState(AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    // BP_KeyLockDevice calls this when its open and close channels are the same one.
    if (Role != ROLE_Authority)
    {
        return;
    }
    FindAndStoreAClosestLockableActor();
    ABuildingWall* Door = LockableObject ? Cast<ABuildingWall>(reinterpret_cast<UObject*>(LockableObject)) : nullptr;
    if (Door && Door->IsDoor() && Door->bDoorOpen)
    {
        Close(ControllerInstigator);
    }
    else
    {
        Open(ControllerInstigator);
    }
#endif
}

void ABuildingProp_LockDevice::HandleLockableObjectDestruction(AActor* ActorDestroyed)
{
#if WITH_SERVER_CODE
    // Bound to the door's OnDestroyed by FindAndStoreAClosestLockableActor.
    if (Role != ROLE_Authority || !ActorDestroyed || ActorDestroyed != LockableObject)
    {
        return;
    }
    FlushNetDormancy();
    LockableObject = nullptr;
    OnRep_LockableObject();
    // Core's: with its door gone the device unlocks, so its box stops blocking interaction where the door stood
    // (21.40's flow for this isn't exported; it adds bLockableActorDeletedDuringWorldRollback, which 11.00 lacks).
    if (HasInteractionCollision() && CurrentLockState == ELockState::LOCKED)
    {
        SetLockState(this, ELockState::UNLOCKED);
    }
    UE_LOG(LogFortLockDevice, Log, TEXT("ABuildingProp_LockDevice::HandleLockableObjectDestruction: %s lost its door"), *GetName());
#endif
}

AActor* ABuildingProp_LockDevice::FindLockableActor()
{
    Reflection::FParams Params(StaticFunction_FindLockableActor());
    Params.Call(this);
    AActor** Result = Params.Get<AActor*>(L"ReturnValue");
    return Result ? *Result : nullptr;
}

// 21.40's name (a UFunction there). Core's: 11.00 has no caller left, so the device's server functions find the door the
// first time one runs (BP_KeyLockDevice's ResetDevice, as the minigame starts or ends, calls Open or Close first), and again
// after the door is destroyed.
bool ABuildingProp_LockDevice::FindAndStoreAClosestLockableActor()
{
#if WITH_SERVER_CODE
    if (LockableObject)
    {
        return true;
    }
    AActor* Found = FindLockableActor();
    if (!Found)
    {
        return false;
    }
    FlushNetDormancy();
    LockableObject = Found;
    if (UFunction* Handler = FindStaticFunction_HandleLockableObjectDestruction(); Handler && AActor::HasOnDestroyed())
    {
        Found->OnDestroyed.AddUniqueDynamic(reinterpret_cast<UObject*>(this), Handler->GetFName());
    }
    // Fits the box over the door and keeps the door's own interaction response (OriginalTraceInteractionResponse), which
    // the lock state then sets and restores.
    OnRep_LockableObject();
    if (CurrentLockState == ELockState::LOCKED)
    {
        OnRep_CurrentLockState();
    }
    UE_LOG(LogFortLockDevice, Log, TEXT("ABuildingProp_LockDevice::FindAndStoreAClosestLockableActor: %s is on %s"), *GetName(), *Found->GetName());
    return true;
#else
    return false;
#endif
}

void ABuildingProp_LockDevice::OnRep_CurrentLockState()
{
    Reflection::FParams Params(StaticFunction_OnRep_CurrentLockState());
    Params.Call(this);
}

void ABuildingProp_LockDevice::OnRep_LockableObject()
{
    Reflection::FParams Params(StaticFunction_OnRep_LockableObject());
    Params.Call(this);
}

// 11.00-11.31: the one box OnRep_CurrentLockState dereferences unchecked. 11.40 (CL-11039906) has the
// InteractionCollisionComponents array instead, which OnRep_CurrentLockState (0x17E07C0, through 0x17EA350) walks with a
// null check per box, so an empty one doesn't hold the lock back.
bool ABuildingProp_LockDevice::HasInteractionCollision() const
{
    if (Member_InteractionCollisionComponent.IsAvailable())
    {
        return InteractionCollisionComponent != nullptr;
    }
    return Member_InteractionCollisionComponents.IsAvailable();
}

static void SetLockState(ABuildingProp_LockDevice* LockDevice, ELockState NewLockState)
{
    LockDevice->FlushNetDormancy();
    LockDevice->CurrentLockState = NewLockState;
    LockDevice->OnRep_CurrentLockState();
}

// Core's: the door's own open/close (the one its interaction calls) on the device's door, whether locked or not: the lock
// only keeps players' interaction off the door, and ResetDevice opens or closes the door before it sets the lock. The
// door swings away from the instigator's pawn, or to its default side without one.
static void SetDoorOpen(ABuildingProp_LockDevice* LockDevice, bool bOpen, AController* ControllerInstigator)
{
#if WITH_SERVER_CODE
    if (LockDevice->Role != ROLE_Authority)
    {
        return;
    }
    LockDevice->FindAndStoreAClosestLockableActor();
    ABuildingWall* Door = LockDevice->LockableObject ? Cast<ABuildingWall>(reinterpret_cast<UObject*>(LockDevice->LockableObject)) : nullptr;
    if (!Door || !Door->IsDoor() || Door->bDoorOpen == bOpen)
    {
        return;
    }
    AActor* DoorOpener = ControllerInstigator ? reinterpret_cast<AActor*>(ControllerInstigator->GetPawn()) : nullptr;
    if (Door->SetDoorOpen(bOpen, DoorOpener))
    {
        UE_LOG(LogFortLockDevice, Log, TEXT("ABuildingProp_LockDevice::%s: %s %s %s"), bOpen ? TEXT("Open") : TEXT("Close"), *LockDevice->GetName(), bOpen ? TEXT("opened") : TEXT("closed"), *Door->GetName());
    }
#endif
}

static void LockObjectHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator)
{
    This->LockObject(ControllerInstigator);
}

static void UnlockObjectHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator)
{
    This->UnlockObject(ControllerInstigator);
}

static void OpenHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator)
{
    This->Open(ControllerInstigator);
}

static void CloseHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator)
{
    This->Close(ControllerInstigator);
}

DEFINE_FUNCTION(ABuildingProp_LockDevice::execToggleLockedState)
{
    P_GET_OBJECT(AController, Z_Param_ControllerInstigator);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_LockDevice*>(Context)->ToggleLockedState(Z_Param_ControllerInstigator);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_LockDevice::execToggleOpenState)
{
    P_GET_OBJECT(AController, Z_Param_ControllerInstigator);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_LockDevice*>(Context)->ToggleOpenState(Z_Param_ControllerInstigator);
    P_NATIVE_END;
}

DEFINE_FUNCTION(ABuildingProp_LockDevice::execHandleLockableObjectDestruction)
{
    P_GET_OBJECT(AActor, Z_Param_ActorDestroyed);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingProp_LockDevice*>(Context)->HandleLockableObjectDestruction(Z_Param_ActorDestroyed);
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
// An exec whose body is the shared empty function: its last direct call (11.00's 0x7FF6FA365FB0 reads one object
// parameter, then "call nullsub").
static bool ExecCallsStub(UFunction* Function)
{
    if (Finder::ExecHasNoBody(Function))
    {
        return true;
    }
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    const uintptr_t End = Exec ? Finder::FunctionEnd(Exec) : 0;
    if (!Exec || !End || End - Exec > 0x200)
    {
        return false;
    }
    const auto Calls = Finder::DirectCalls(Exec, End);
    return !Calls.empty() && Finder::IsStubFunction(Calls.back().second);
}

// The device's own vtable slot for Function (read from its exec), when it holds the shared empty function.
static bool RestoreSlot(void** VTable, UFunction* Function, void* Hook, const wchar_t* Name)
{
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    if (Index < 0)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: %s slot not found"), Name);
        return false;
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Index])))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: %s (slot 0x%X) is native in this build"), Name, Index);
        return false;
    }
    Hooks::SwapVTable(Name, VTable, Index, Hook);
    UE_LOG(LogFort, Log, TEXT("Finder: %s (slot 0x%X) is stripped, restored"), Name, Index);
    return true;
}

static void RestoreNative(UFunction* Function, FNativeFuncPtr Exec, const wchar_t* Name)
{
    if (!Function)
    {
        return;
    }
    if (!ExecCallsStub(Function))
    {
        UE_LOG(LogFort, Log, TEXT("Finder: %s is native in this build"), Name);
        return;
    }
    Function->SetNativeFunc(Exec);
    UE_LOG(LogFort, Log, TEXT("Hook %s: native"), Name);
}
#endif

void ABuildingProp_LockDevice::HookVTables()
{
#if WITH_SERVER_CODE
    // 11.00 adds the device.
    UClass* Class = StaticClass();
    if (!Class || !FindStaticFunction_LockObject() || !FindStaticFunction_OnRep_CurrentLockState() || !HasInteractionCollisionMember() || !Member_CurrentLockState.IsAvailable())
    {
        return;
    }
    UObject* Default = Class->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if (!VTable)
    {
        UE_LOG(LogFort, Error, TEXT("Finder: ABuildingProp_LockDevice's vtable not found"));
        return;
    }
    RestoreSlot(VTable, FindStaticFunction_LockObject(), reinterpret_cast<void*>(&LockObjectHK), L"ABuildingProp_LockDevice::LockObject");

    // The rest also need the door: LockableObject, FindLockableActor and OnRep_LockableObject (all in 11.00).
    if (!Member_LockableObject.IsAvailable() || !FindStaticFunction_FindLockableActor() || !FindStaticFunction_OnRep_LockableObject())
    {
        UE_LOG(LogFort, Log, TEXT("Finder: ABuildingProp_LockDevice has no LockableObject / FindLockableActor / OnRep_LockableObject, only LockObject is restored"));
        return;
    }
    RestoreSlot(VTable, FindStaticFunction_UnlockObject(), reinterpret_cast<void*>(&UnlockObjectHK), L"ABuildingProp_LockDevice::UnlockObject");
    RestoreSlot(VTable, FindStaticFunction_Open(), reinterpret_cast<void*>(&OpenHK), L"ABuildingProp_LockDevice::Open");
    RestoreSlot(VTable, FindStaticFunction_Close(), reinterpret_cast<void*>(&CloseHK), L"ABuildingProp_LockDevice::Close");
    RestoreNative(FindStaticFunction_ToggleLockedState(), &execToggleLockedState, L"ABuildingProp_LockDevice::ToggleLockedState");
    RestoreNative(FindStaticFunction_ToggleOpenState(), &execToggleOpenState, L"ABuildingProp_LockDevice::ToggleOpenState");
    RestoreNative(FindStaticFunction_HandleLockableObjectDestruction(), &execHandleLockableObjectDestruction, L"ABuildingProp_LockDevice::HandleLockableObjectDestruction");
#endif
}
