#pragma once

#include "AI/FortAIDirector.h"

// Battle Royale's director. Its constructor turns on the time sliced UpdateAliveAIs (13.30 0x1AEA100).
class AAthenaAIDirector : public AFortAIDirector
{
    DefineUnrealClass(AAthenaAIDirector, FortniteGame)
};
