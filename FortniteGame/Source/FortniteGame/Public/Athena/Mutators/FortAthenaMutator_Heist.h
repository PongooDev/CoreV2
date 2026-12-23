#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"

class AFortGameModeAthena;
class AFortPlayerStateAthena;

// The Getaway (5.40+). The mutator is the build's own: its tick (10.40 CL-9380822 0x12FADB0) spawns the vans, and a van that
// leaves gives its team place 1 (0x12F8B50) while the match goes on, with the team's players still among the alive players.
class AFortAthenaMutator_Heist : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Heist, FortniteGame)

public:
    DefineOptionalUProperty(int32_t, NumDepartedExitCrafts)

    // The match's Getaway mutator, null in any other mode.
    static AFortAthenaMutator_Heist* GetCurrent(const AFortGameModeAthena* GameMode);

    // Core's: whether the player's team has left in a van. Place 1 alone doesn't say so: 10.40's win check (0x11B7B80)
    // can give it to several last teams that are still playing (a runtime option, 0x1214220).
    static bool HasEscaped(const AFortGameModeAthena* GameMode, const AFortPlayerStateAthena* PlayerState);
};
