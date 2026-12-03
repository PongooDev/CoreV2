#pragma once

#include "Building/BuildingSMActor.h"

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
// Open / Close (BlueprintAuthorityOnly virtuals) from its channels and its ResetDevice; the intact OnRep_CurrentLockState
// applies a state: the device's InteractionCollisionComponent blocks or frees the door's interaction, the door's
// interaction response is set or restored, ILockableInterface::OnLocked / OnUnLocked run, OnLockStateChange broadcasts.
class ABuildingProp_LockDevice : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingProp_LockDevice, FortniteGame)
    DefineUFunction(LockObject)
    DefineUFunction(OnRep_CurrentLockState)

public:
    DefineUProperty(UBoxComponent*, InteractionCollisionComponent)
    DefineUProperty(ELockState, CurrentLockState)

    void LockObject(AController* ControllerInstigator);
    void OnRep_CurrentLockState();

    static void HookVTables();

private:
    static void LockObjectHK(ABuildingProp_LockDevice* This, AController* ControllerInstigator);
};
