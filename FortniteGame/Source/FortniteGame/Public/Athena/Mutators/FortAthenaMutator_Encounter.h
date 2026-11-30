#pragma once

#include "GameFramework/Info.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AActor;
class ABuildingRift;
class AController;
class UFortAIEncounterInfo;

// A mutator that runs one AI director encounter for the match (10.10's Retail Row Rift Zone: Mutator_PinkDeimosEncounter_C,
// from the game mode's PinkOatmealDeimosEncounterModifier). Its BeginPlay (10.20 0x132CDB0, intact) starts the encounter
// "Encounter_Mutator" on AFortAIDirector::GetCurrent and binds HandleAISpawned to the encounter's OnEncounterEnemySpawned
// and HandleRiftDying to its OnBuildingRiftBlockedShouldDie. Core declares no AFortAthenaMutator, so this derives from its
// AInfo.
class AFortAthenaMutator_Encounter : public AInfo
{
    DefineUnrealClass(AFortAthenaMutator_Encounter, FortniteGame)
    DefineUFunction(HandleRiftDying)

public:
    // A rift of the encounter ran out of health. Its blueprint has bDelayDeath (BP_DeimosRift_C), so
    // ABuildingRift::ShouldDie_Implementation (10.20 0x142FCC0) keeps it alive, sets its cosmetic state to ShouldDie
    // and broadcasts OnBuildingRiftBlockedShouldDieDelegate, which the encounter passes on to this. The mutator is what
    // kills the rift: ABuildingActor::Die, which runs HandleOutOfHealth (OnDeathServer, the rift's GE_Destroyed) without
    // asking ShouldDie again.
    void HandleRiftDying(UFortAIEncounterInfo* Encounter, ABuildingRift* Rift, AController* Controller, AActor* DamageActor);
    DECLARE_FUNCTION(execHandleRiftDying);

    static void HookNatives();
};
