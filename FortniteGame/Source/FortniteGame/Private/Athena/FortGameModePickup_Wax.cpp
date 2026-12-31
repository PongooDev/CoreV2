#include "pch.h"
#include "Athena/FortGameModePickup_Wax.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "GameFramework/Controller.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Logging/LogMacros.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogWaxPickup, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogWaxPickup)

void AFortGameModePickup_Wax::OnPickupGivenTo(IFortInventoryOwnerInterface* InventoryOwner)
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Wax* const Mutator = AFortAthenaMutator_Wax::IsPlayerSetupStripped() ? AFortAthenaMutator_Wax::GetCurrent(GetWorld()) : nullptr;
    AController* const Controller = Mutator && InventoryOwner ? Cast<AController>(InventoryOwner->_getUObject()) : nullptr;
    AFortPlayerStateAthena* const PlayerState = Controller ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState))) : nullptr;
    // 13.00's counts them for the player's quests too (NumTokensCollectedStatTrackingTags), which Mando's Bounty leaves empty.
    if (PlayerState && Mutator->FindPlayerData(PlayerState))
    {
        Mutator->SetTokensForPlayer(PlayerState, Mutator->GetTokensForPlayer(PlayerState) + static_cast<int32_t>(AmountOfTokens));
        UE_LOG(LogWaxPickup, Log, TEXT("%s picked up %d, and has %d"), *Controller->GetName(), static_cast<int32_t>(AmountOfTokens), Mutator->GetTokensForPlayer(PlayerState));
    }
#endif
}
