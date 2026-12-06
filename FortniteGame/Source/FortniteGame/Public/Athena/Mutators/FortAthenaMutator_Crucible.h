#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"

class AFortGameModeAthena;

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
    DefineUFunction(RegisterParticipant)

    // Puts DetermineControlType into the timer FortGameModeAthena_OnPostLogin binds (10.40+). Logged once at boot.
    static void HookNatives();

    // The course's bots (AthenaCrucibleSpawner: UFortServerBotManagerAthena::SpawnBot with BD_Crucible, whose BT_Crucible
    // walks the spawner's PathPoints with BTTask_Crucible_Move and MoveTo) run their tree only once the bot manager's
    // bCanActivateBotsBrain is set: the configure step's tree start (10.40 0xFB3610, 11.00 CL-9603448 0x10A9790) skips
    // it while the bot's CachedBotManager (cached in its BeginPlay) has the flag off. Both builds keep no write of the
    // flag but the constructor's (Epic's UAthenaAIServicePlayerBots::CheckForBotBrainActivation, armed on its
    // CheckBotReadyTimerHandle, is gone), so the bots stood where they spawned. Core's restore of it runs from Phoebe's
    // warmup and the aircraft, which The Combine skips (bSkipWarmup, bSkipAircraft): its brains go on as its safe zones
    // start, from the game phase change, before the spawners' first SpawnNow.
    static void ActivateCourseBotBrains(AFortGameModeAthena* GameMode);

    // Whether the world is The Combine's: its playlist's modifiers placed this mutator. Core's name (21.40 names none).
    static bool IsInWorld(const UObject* WorldContextObject);

private:
    // Registers the joined player as the run's participant, then their control type from their player state's Platform,
    // into CurrentControlType.
    void DetermineControlType();
    static void DetermineControlTypeHK(AFortAthenaMutator_Crucible* This);

    // The controller FortGameModeAthena_OnPostLogin keeps (an unreflected TWeakObjectPtr; 10.40/11.00 +0x318).
    static inline ptrdiff_t PlayerControllerOffset = 0;
};
