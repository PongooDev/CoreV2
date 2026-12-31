#pragma once

#include "GameplayTagContainer.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaMutator_SpecialEvent;

// A live event's part of a player's controller (from 15.00), made by its mutator (InitializeSpecialEventComponentForPlayer).
class UFortControllerComponent_SpecialEvent : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_SpecialEvent, FortniteGame)
    DefineUFunction(ServerHandleSpecialClientEvent)

public:
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_SpecialEvent>, SpecialEventMutator)

    // What a player's client reached in the event (SendSpecialClientEvent), for the event's Blueprint on the server: 16.00's
    // Zero Crisis Finale moves the player on by it. Whole in 15.50 (CL-15526472 0x2525AD0), empty in 16.00 (CL-15685441,
    // slot 0x91). The tag is a const reference in both (15.50 0x2525AF2 keeps its address, 16.00's exec 0x4D15230 passes one).
    void ServerHandleSpecialClientEvent_Implementation(const FGameplayTag& EventTag, int32_t Count);

    static void HookVTables();

private:
    static void ServerHandleSpecialClientEvent_ImplementationHK(UFortControllerComponent_SpecialEvent* This, const FGameplayTag& EventTag, int32_t Count);
};
