#pragma once

#include "Building/BuildingSMActor.h"

class AActor;
class AController;
class AFortPawn;
class UObject;

// A wall piece; one with a door (DoorMesh) opens and closes. Its state replicates: bDoorOpen (the door's swing,
// OnRep_bDoorOpen) and bDoorCollisionDisabled (players walk through it, OnRep_bDoorCollisionDisabled).
class ABuildingWall : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingWall, FortniteGame)

public:
    DefineUProperty(UObject*, DoorMesh)
    // The door's own mesh component: what a player's interaction trace hits (FInteractionType's InteractComponent).
    DefineUProperty(UObject*, DoorComponent)
    DefineBitfieldUProperty(bDoorOpen)
    DefineBitfieldUProperty(bDoorCollisionDisabled)
    // 11.20 on: the EDoorOpenStyle the door last moved with (Open, SlamOpen, SmashOpen, Close).
    DefineUProperty(uint8_t, DoorOpenStyle)
    static bool HasDoor() { return Member_DoorMesh.IsAvailable() && Member_DoorComponent.IsAvailable() && Member_bDoorOpen.IsAvailable() && Member_bDoorCollisionDisabled.IsAvailable(); }

    bool IsDoor() const;
    // The wall's IFortInteractInterface::ServerOnAttemptInteract, as AFortPlayerController::ServerAttemptInteract calls it
    // for a player's interact on the door: an IT_Simple interaction by RequestingPawn on the door component. The game's
    // own door code then opens it (3.1 0xA87F30: the swing away from the pawn, its collision and nav link, the timers)
    // or closes an open one. False when the wall refused it or the build's interface slot wasn't found.
    bool ServerOnAttemptInteract(AFortPawn* RequestingPawn);
    // From 11.00: the door's own open/close (Natives::ABuildingWall_SetDoorOpen), as the wall's interaction calls it,
    // with no interaction checks. DoorOpener is who the door swings away from (none: its default side). False when
    // the build's function wasn't found.
    bool SetDoorOpen(bool bOpen, AActor* DoorOpener);

    // IOpenableInterface, as UFortKismetLibrary::OpenActor / CloseActor call it (the Season 12 locks' UnlockOpenDoor and
    // LockCloseDoor on their AttachedLockActor). Stripped (12.00 CL-11556442: the wall's interface vtable has the shared
    // empty function in both slots), restored by HookVTables.
    void Open_Implementation(AController* ControllerInstigator);
    void Close_Implementation(AController* ControllerInstigator);

    static void HookVTables();

private:
    // The IOpenableInterface subobject's offset in the wall (12.00: +0xAB8), read from the default object.
    static inline ptrdiff_t OpenableInterfaceOffset = 0;

    static void Open_ImplementationHK(void* OpenableInterface, AController* ControllerInstigator);
    static void Close_ImplementationHK(void* OpenableInterface, AController* ControllerInstigator);
};
