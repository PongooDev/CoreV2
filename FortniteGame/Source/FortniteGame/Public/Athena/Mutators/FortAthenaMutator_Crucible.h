#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"

class EFortCrucibleControlType
{
    DefineUnrealEnum(EFortCrucibleControlType, FortniteGame)
    DefineUEnumValue(Gamepad)
    DefineUEnumValue(KBM)
    DefineUEnumValue(Touch)
};

// 10.40's The Combine (Playlist_Crucible_Solo on Athena_Crucible). The leaderboard and the run's stats are per control
// type (the crucible_time*_<gamepad|keyboardmouse|touch> names, 11.00 0x141DD40). GetCurrentControlState (11.00
// 0x141C620) returns the replicated CurrentControlType with authority, and on a client once it has replicated (before
// that, the client works it out from its player state's Platform); the participant's best times are looked up by it
// (stat index + 6 * control type). FortGameModeAthena_OnPostLogin (intact, 11.00 0x14197A0) keeps the player's
// controller and sets DetermineControlTypeTimerHandle, a 0.5 s looping timer, to DetermineControlType, whose body is
// stripped (the timer runs the shared empty function): CurrentControlType stayed Gamepad for every player (CoreV2 #850).
class AFortAthenaMutator_Crucible : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Crucible, FortniteGame)

public:
    DefineUProperty(EFortCrucibleControlType, CurrentControlType)
    DefineUProperty(float, LatestServerTime)

    // Puts DetermineControlType into the timer FortGameModeAthena_OnPostLogin binds (10.40+). Logged once at boot.
    static void HookNatives();

private:
    // The registered player's control type from their player state's Platform, into CurrentControlType.
    void DetermineControlType();
    static void DetermineControlTypeHK(AFortAthenaMutator_Crucible* This);

    // The controller FortGameModeAthena_OnPostLogin keeps (an unreflected TWeakObjectPtr; 10.40/11.00 +0x318).
    static inline ptrdiff_t PlayerControllerOffset = 0;
};
