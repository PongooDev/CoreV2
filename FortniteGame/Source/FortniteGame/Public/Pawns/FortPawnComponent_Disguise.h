#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

class AFortPawn;

// A character who passes for another until it is revealed (16.30: BP_AISC_Affiliation_Tandem_BrawnySmasher). The build's own.
class UFortPawnComponent_Disguise : public UActorComponent
{
    DefineUnrealClass(UFortPawnComponent_Disguise, FortniteGame)
    DefineUFunction(CanBeRevealed)
    DefineUFunction(RevealDisguise)

public:
    // Core's name. Null without one.
    static UFortPawnComponent_Disguise* Get(const AFortPawn* Pawn);
    bool CanBeRevealed() const;
    void RevealDisguise();
};
