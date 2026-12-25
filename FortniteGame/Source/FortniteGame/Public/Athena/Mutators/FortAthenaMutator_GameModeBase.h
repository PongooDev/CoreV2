#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"

// The base of the modes with rules of their own (Team Rumble's TDM, Knockout, Payload, Joy Ride, Marvel Takeover).
// From 14.20 its FortGameModeAthena_ShouldPauseWarmupTime (0x2189D80, slot 0x169; 18 classes share it) holds the warmup until
// bMutatorInitialized (21.40's name; unreflected, 14.20 +0x36C) is set. No code of the client build sets it: 21.40 has
// OnAllAdditionalPlaylistLevelsVisible, SetupMutatorDependencies and InitMutator as empty functions. 13.00 to 14.10 have
// neither the override nor the member, so nothing is done there.
class AFortAthenaMutator_GameModeBase : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GameModeBase, FortniteGame)

public:
    static void HookVTables();

protected:
    void OnAllAdditionalPlaylistLevelsVisible();

private:
    static void OnAllAdditionalPlaylistLevelsVisibleHK(AFortAthenaMutator_GameModeBase* This);
};
