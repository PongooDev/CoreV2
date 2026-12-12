#pragma once

#include "Components/ActorComponent.h"

// The base of a Creative device's item store from 12.10 (CL-11883027): UFortMinigameItemListComponent (the Item
// Granter's list) and UFortMinigameSpawnerComponent (the Item Spawner's and the vending machine's ToSpawnList). The
// customize menu's clear button, AFortPlayerController::ServerClearItemList_Implementation (12.21 0x225BB70, intact),
// calls its virtual ClearAllItems (21.40 slot 144), which every client build strips in each subclass.
class UFortMinigameItemContainerComponent : public UActorComponent
{
    DefineUnrealClass(UFortMinigameItemContainerComponent, FortniteGame)

public:
    // ClearAllItems' vtable slot, read where UFortMinigameItemListComponent::ClearItems' exec reaches it through a
    // virtual call thunk (12.10 0x1F1A610, 12.21 0x1F740E0: mov rax, [rcx]; jmp qword ptr [rax+3E8h]); -1 before 12.10.
    static int32_t ClearAllItemsIndex();
};
