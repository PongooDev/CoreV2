#pragma once

#include "Items/FortPickup.h"
#include "Reflection.h"

class IFortInventoryOwnerInterface;

// The coins of Wick's Bounty (9.01) and Mando's Bounty (15.30, AFortGameModePickup_Vendetta).
class AFortGameModePickup_Wax : public AFortPickup
{
    DefineUnrealClass(AFortGameModePickup_Wax, FortniteGame)

public:
    // Both replicated.
    DefineUProperty(int32_t, AmountOfTokens)
    DefineBitfieldUProperty(bIsFirstGeneration)
    static bool IsAvailable() { return StaticClass() && Member_AmountOfTokens.IsAvailable() && Member_bIsFirstGeneration.IsAvailable(); }

    // Up to 13.00 the build's own (it calls 0x1F520D0): the coins go to who picked them up. 15.30 has the shared empty function
    // in its slot, so AFortPickup::OnPickupGivenTo calls this one.
    void OnPickupGivenTo(IFortInventoryOwnerInterface* InventoryOwner);
};
