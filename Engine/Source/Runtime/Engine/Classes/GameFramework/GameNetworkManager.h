#pragma once

#include "GameFramework/Actor.h"

class AGameNetworkManager : public AActor
{
    DefineUnrealClass(AGameNetworkManager, Engine)

public:
    // Config, read from the class default (13.00 APlayerController::TickActor, client moves this late are simulated for it).
    DefineOptionalUProperty(float, MAXCLIENTUPDATEINTERVAL)

    bool IsInLowBandwidthMode();
};
