#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

#include <cstdint>

// BT_Phoebe's weapon service (11.00+). Its OnBecomeRelevant (CL-9562734 0x1243F90, slot 82) binds its blackboard
// observers and adds a raw handler (0x1246C20, payload: the node memory, whose first 8 bytes are the owner component's
// FWeakObjectPtr) to a multicast delegate on the bot's pawn (PlayerBotPawn + 0x1650), keeping the handle in the node
// memory (+8). Its OnCeaseRelevant (0x1244AF0, slot 83) removes the observers and clears the node memory, but the
// removal from the pawn's delegate is compiled out of the client build: every relevance left a handler pointing at node
// memory that the tree later frees and reuses (RunBehavior subtrees, restarts). The pawn's next weapon targeting change
// broadcast it and read garbage as the weak pointer (CoreV2 #881: EXCEPTION_ACCESS_VIOLATION reading 0x3f895168 in
// FWeakObjectPtr::Get from 0x1246C20, broadcast from the weapon's targeting setter via 0x1242EE0). 11.01 does the removal
// itself, so HookVTables leaves it alone there.
class UFortAthenaBTService_ManageWeapon : public UObject
{
    DefineUnrealClass(UFortAthenaBTService_ManageWeapon, FortniteGame)

public:
    // Restores OnCeaseRelevant's removal of the pawn handler (vtable swap of slot 83 on the class and its children).
    static void HookVTables();

private:
    void OnCeaseRelevant(UObject* OwnerComp, uint8_t* NodeMemory);
    static void OnCeaseRelevantHK(UFortAthenaBTService_ManageWeapon* This, UObject* OwnerComp, uint8_t* NodeMemory);
    static inline void (*OnCeaseRelevantOG)(UFortAthenaBTService_ManageWeapon* This, UObject* OwnerComp, uint8_t* NodeMemory) = nullptr;
    static inline ptrdiff_t PawnDelegateOffset = 0;
};
