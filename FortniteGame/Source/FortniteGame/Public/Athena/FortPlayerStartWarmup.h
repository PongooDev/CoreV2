#pragma once

#include "GameFramework/PlayerStart.h"

class AFortPlayerStartWarmup : public APlayerStart
{
    DefineUnrealClass(AFortPlayerStartWarmup, FortniteGame)

public:
    // How many players this start was given to. Unreflected, the class's first own member (15.21 0x250, right behind
    // APlayerStart's); AFortPlayerControllerAthena::SetWarmupPlayerStart counts it.
    int32_t GetPlayerClaimedCount() const;
};
