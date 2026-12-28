#pragma once

#include "Player/FortPlayerState.h"
#include "UObject/Stack.h"

// Frostnite's player state (BP_FortPlayerStateZoneEndless).
class AFortPlayerStateEndless : public AFortPlayerStateZone
{
    DefineUnrealClass(AFortPlayerStateEndless, FortniteGame)
    DefineUProperty(int32_t, BluGloActivityScore)
    DefineUFunction(AddBluGloActivityScoreForPlayer)

public:
    // The Burner (EndlessMainGenerator), for the player who puts BluGlo in it, with its own place.
    void AddBluGloActivityScoreForPlayer(const FVector& BurnerLocation);

    DECLARE_FUNCTION(execAddBluGloActivityScoreForPlayer);
    static void HookNatives();
};
