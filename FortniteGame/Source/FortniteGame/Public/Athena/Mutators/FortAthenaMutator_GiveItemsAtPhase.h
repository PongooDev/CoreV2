#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Athena/Mutators/FortAthenaMutator_GiveItemsAtGamePhaseStep.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// 7.40's name of AFortAthenaMutator_GiveItemsAtGamePhaseStep, and its only give-items mutator (8.51 has that class and
// AFortAthenaMutator_GiveItemsAtGamePhase instead; 6.00 has none): every player gets ItemsToGive when the game state's GamePhaseStep
// reaches PhaseToGiveItems.
//
// BeginPlay is intact (7.40 CL-5046157 0xDF2050): on the authority, while the game state's step is below PhaseToGiveItems,
// it binds OnGamePhaseStepChanged to the game state's GamePhaseStepChanged. The UFunction's native is stripped: its exec
// (0x1668300) steps over the step and calls the shared empty function (0x2B5120).
class AFortAthenaMutator_GiveItemsAtPhase : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GiveItemsAtPhase, FortniteGame)
    DefineUFunction(OnGamePhaseStepChanged)

public:
    DefineUProperty(uint8_t, PhaseToGiveItems)
    DefineUStructArrayProperty(FItemsToGive, ItemsToGive)
    static bool HasItemsToGive() { return Member_PhaseToGiveItems.IsAvailable() && Member_ItemsToGive.IsAvailable() && FItemsToGive::StaticStruct(); }

    void OnGamePhaseStepChanged(uint8_t GamePhaseStep);

    DECLARE_FUNCTION(execOnGamePhaseStepChanged);

    // Restores OnGamePhaseStepChanged's native where the build stripped it. Nothing on builds without the class.
    static void HookNatives();
    // Whether HookNatives restored OnGamePhaseStepChanged.
    static bool AreNativesRestored() { return bNativesRestored; }

private:
    static inline bool bNativesRestored = false;
};
