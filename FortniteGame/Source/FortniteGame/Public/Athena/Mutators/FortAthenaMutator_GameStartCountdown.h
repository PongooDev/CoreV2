#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "TimerManager.h"
#include "UObject/ScriptDelegates.h"

// A mode's own "3, 2, 1" before it starts (13.40's Joy Ride, Mutator_Nitrogen_Countdown_C). The build keeps the client's half:
// OnRep_CountdownTimerRunning (0x204B470) broadcasts OnGameStartCountdownBegin with the duration and the first number, or
// OnGameStartCountdownEnd. What starts and ends the countdown is stripped.
class AFortAthenaMutator_GameStartCountdown : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GameStartCountdown, FortniteGame)
    DefineUFunction(OnRep_CountdownTimerRunning)

public:
    DefineUProperty(FMulticastScriptDelegate, OnGameStartCountdownEnd)
    DefineUStructProperty(FScalableFloat, CountdownDuration)
    DefineUProperty(bool, bCountdownTimerRunning)

    static bool IsAvailable();
    // Best guesses at the names of the stripped two: the countdown begins, and CountdownDuration later ends.
    void StartCountdown();
    void OnCountdownTimerEnd();

private:
    // 21.40's name; unreflected, the eight bytes between the end delegate and CountdownDuration (13.40 +0x290).
    FTimerHandle& GetCountdownTimerHandle() const;
};
