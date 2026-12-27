#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

class AFortPawn;
class AFortPlayerState;

// A pawn that can take others into its service, or be taken (a hired character of 15.00).
class UFortPawnComponent_Convert : public UActorComponent
{
    DefineUnrealClass(UFortPawnComponent_Convert, FortniteGame)

public:
    DefineUProperty(AFortPlayerState*, ConverterPlayerState)

    // Core's name. Null without one.
    static UFortPawnComponent_Convert* Get(const AFortPawn* Pawn);
    // Takes the pawn into this one's service. True once it is.
    bool ConvertPawn(AFortPawn* Pawn);
};
