#pragma once

#include "FortGameState.h"

// Epic's derives from AFortGameStatePvE, which Core doesn't declare; nothing here reads that class's members.
class AFortGameStateOutpost : public AFortGameStateZone
{
    DefineUnrealClass(AFortGameStateOutpost, FortniteGame)
    DefineBitfieldUProperty(bOutpostStatusAllowsMissionStart)

public:
    // Replicated from 10.x (absent in 9.30, present in 10.40); the Storm Shield console's expansion and mission
    // buttons read it through DoesOutpostStatusAllowMissionStart.
    static bool HasOutpostStatusAllowsMissionStart() { return StaticClass() && Member_bOutpostStatusAllowsMissionStart.IsAvailable(); }
};
