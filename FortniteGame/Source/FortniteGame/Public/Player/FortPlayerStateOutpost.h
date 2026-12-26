#pragma once

#include "Player/FortPlayerState.h"

class AFortPlayerStateOutpost : public AFortPlayerState
{
    DefineUnrealClass(AFortPlayerStateOutpost, FortniteGame)
    DefineNativeBitfield(bIsOutpostOwner, AFortPlayerStateOutpost_bIsOutpostOwner, Natives::AFortPlayerStateOutpost_bIsOutpostOwnerMask)

public:
    bool IsOutpostOwner() const { return bIsOutpostOwner; }
};
