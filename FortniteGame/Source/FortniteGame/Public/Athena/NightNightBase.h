#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// The End's event actor (10.40, CL-9380822; codename NightNight): BP_NightNight_Scripting, placed in
// Athena_POI_Foundations, runs the event from the calendar's NN1 (lead-up), NNL (NightNightSequenceMap) and NN0 (the event).
// Its three natives are new in 10.40 and its exe has none of their bodies: each exec (native table 0x4DEACE0) is the
// shared UNiagaraScript::execOnCompilationComplete (0xB3EBA0, P_FINISH then a jmp to an empty function).
class ANightNightBase : public AActor
{
    DefineUnrealClass(ANightNightBase, FortniteGame)
    DefineUFunction(MakePreparationsForNightNight)
    DefineUFunction(ReturnToNight)

public:
    // RepNotify (OnRep_PrepareClient, whose body 10.40's client has none of either).
    DefineUProperty(bool, bPrepareClient)

    // Called by the Blueprint as NN0 starts (OnEventActive), in StartEvent and in GoToSleep before ReturnToNight.
    void MakePreparationsForNightNight();
    // Called by the Blueprint's EndEvent (a timer 5 s before NightNight_Animation_Master ends) and GoToSleep: the end of
    // the event, after which Epic's players were at the black hole.
    void ReturnToNight();

    DECLARE_FUNCTION(execMakePreparationsForNightNight);
    DECLARE_FUNCTION(execReturnToNight);

    static void HookNatives();
};
