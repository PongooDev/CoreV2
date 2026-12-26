#pragma once

#include "GameFramework/Info.h"

class APlayerController;

// From 14.40 (CL-14550713): carries the storm circle after the next to the players who may see it (a Storm Scout Sniper Rifle
// in hand). UFortReplicationGraphNode_AlwaysRelevant_ForConnection (0x2A39F60) adds it for a viewer whose controller is in
// WhitelistedPlayers; nothing else routes it.
class AFortSafeZoneIndicatorFuture : public AInfo
{
    DefineUnrealClass(AFortSafeZoneIndicatorFuture, FortniteGame)

public:
    DefineUProperty(FVector, NextNextCenter)
    DefineUProperty(float, NextNextRadius)
    static bool HasNextNextCircle() { return StaticClass() && Member_NextNextCenter.IsAvailable() && Member_NextNextRadius.IsAvailable(); }

    static void SetWhitelistedPlayer(const APlayerController* PlayerController, bool bWhitelisted);
};
