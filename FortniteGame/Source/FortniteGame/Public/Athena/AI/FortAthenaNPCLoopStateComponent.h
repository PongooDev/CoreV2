#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

// On an NPC's pawn (from 15.00).
class UFortAthenaNPCLoopStateComponent : public UActorComponent
{
    DefineUnrealClass(UFortAthenaNPCLoopStateComponent, FortniteGame)

public:
    DefineBitfieldUProperty(bSpawnOutsideTheLoop)
    static bool HasSpawnOutsideTheLoop() { return StaticClass() && Member_bSpawnOutsideTheLoop.IsAvailable(); }
};
