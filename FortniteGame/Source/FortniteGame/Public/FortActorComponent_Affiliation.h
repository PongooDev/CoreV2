#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

// A pawn's teams and factions, which the perception system's senses ask who is hostile to whom (15.00 and later).
class UFortActorComponent_Affiliation : public UActorComponent
{
    DefineUnrealClass(UFortActorComponent_Affiliation, FortniteGame)

public:
    // The component of InPawn; null before the class.
    static UFortActorComponent_Affiliation* FindFortAffiliationComponent(APawn* InPawn);

    // 21.40 0x148DAE9E0's caller: UpdatePerception on the next tick, when the owner's possession is over.
    void RequestPerceptionUpdate();

private:
    // 21.40 0x148DAE9E0, 16.00 0x425F2F4: the AI controller's perception looks again at whom it may sense. A player's
    // pawn has no perception of its own and is registered as a stimuli source again there; the build's own calls do that.
    void UpdatePerception();
};
