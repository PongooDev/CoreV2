#include "pch.h"
#include "Athena/FortSafeZoneIndicatorFuture.h"
#include "GameFramework/PlayerController.h"
#include "Natives.h"
#include "UObject/ObjectKey.h"

void AFortSafeZoneIndicatorFuture::SetWhitelistedPlayer(const APlayerController* PlayerController, bool bWhitelisted)
{
#if WITH_SERVER_CODE
    TArray<FObjectKey>* const WhitelistedPlayers = static_cast<TArray<FObjectKey>*>(Natives::AFortSafeZoneIndicatorFuture_WhitelistedPlayers);
    if (!WhitelistedPlayers || !PlayerController)
    {
        return;
    }
    const FObjectKey Player(PlayerController);
    if (bWhitelisted)
    {
        WhitelistedPlayers->AddUnique(Player);
    }
    else
    {
        WhitelistedPlayers->RemoveSingle(Player);
    }
#endif
}
