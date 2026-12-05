#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"

class AFortGameModeAthena;

// Chapter 2's intro trailer (11.00+; Apollo_WarpAfterMovie's Mutator_WarmupMovie on Playlist_Intro_Apollo_*). All of it is
// the build's own. Its players wait on its WaitingScreen through the warmup; its FortGameModeAthena_ShouldAdjustWarmupTime
// (11.10 CL-9901083 0x1468EB0, slot 0x960) ends the warmup's countdown at once (true, 0 s) when UpdateWarmupPhase
// (0x132C4F0) finds the match's players in, and its Tick then starts the movie and SkipAircraft.
class AFortAthenaMutator_WarmupMovie : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_WarmupMovie, FortniteGame)

public:
    static AFortAthenaMutator_WarmupMovie* GetCurrent(const AFortGameModeAthena* GameMode);
};
