#pragma once

#include "Building/BuildingSMActor.h"
#include "UObject/Stack.h"

class AActor;
class AController;
class UBoxComponent;

enum class ELockState : uint8_t
{
    INVALID,
    UNLOCKED,
    LOCKED,
};

// Creative's Lock Device (11.00 on, BP_KeyLockDevice): locks, unlocks, opens and closes the door it is placed on
// (LockableObject, an ILockableInterface actor FindLockableActor picks). The Blueprint calls LockObject / UnlockObject /
// Open / Close (BlueprintAuthorityOnly virtuals) and ToggleLockedState / ToggleOpenState from its channels and its
// ResetDevice; the intact OnRep_CurrentLockState applies a state: the device's InteractionCollisionComponent blocks or
// frees the door's interaction, the door's interaction response is set or restored, ILockableInterface::OnLocked /
// OnUnLocked run, OnLockStateChange broadcasts. The intact OnRep_LockableObject fits the box over the door, keeps the
// door's original interaction response and broadcasts OnLockableActorChange; EndPlay unbinds the door's OnDestroyed.
class ABuildingProp_LockDevice : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingProp_LockDevice, FortniteGame)
    DefineUFunction(LockObject)
    DefineUFunction(UnlockObject)
    DefineUFunction(Open)
    DefineUFunction(Close)
    DefineUFunction(ToggleLockedState)
    DefineUFunction(ToggleOpenState)
    DefineUFunction(HandleLockableObjectDestruction)
    DefineUFunction(FindLockableActor)
    DefineUFunction(OnRep_CurrentLockState)
    DefineUFunction(OnRep_LockableObject)

public:
    DefineUProperty(UBoxComponent*, InteractionCollisionComponent)
    // 11.40 (CL-11039906) replaces the one box with an array (SDK +0xB30, where 11.31 had the single component).
    DefineUProperty(TArray<UBoxComponent*>, InteractionCollisionComponents)
    DefineUProperty(AActor*, LockableObject)
    DefineUProperty(ELockState, CurrentLockState)

    void LockObject(AController* ControllerInstigator);
    void UnlockObject(AController* ControllerInstigator);
    void Open(AController* ControllerInstigator);
    void Close(AController* ControllerInstigator);
    void ToggleLockedState(AController* ControllerInstigator);
    void ToggleOpenState(AController* ControllerInstigator);
    void HandleLockableObjectDestruction(AActor* ActorDestroyed);
    AActor* FindLockableActor();
    bool FindAndStoreAClosestLockableActor();
    void OnRep_CurrentLockState();
    void OnRep_LockableObject();

    static void HookVTables();

    DECLARE_FUNCTION(execToggleLockedState);
    DECLARE_FUNCTION(execToggleOpenState);
    DECLARE_FUNCTION(execHandleLockableObjectDestruction);

private:
    static bool HasInteractionCollisionMember() { return Member_InteractionCollisionComponent.IsAvailable() || Member_InteractionCollisionComponents.IsAvailable(); }
    bool HasInteractionCollision() const;
    void SetLockState(ELockState NewLockState);
    void SetDoorOpen(bool bOpen, AController* ControllerInstigator);

    static void LockObjectHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator);
    static void UnlockObjectHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator);
    static void OpenHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator);
    static void CloseHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator);
};
