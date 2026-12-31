#pragma once

#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

class AFortGameModeAthena;

// 15.50's Lazar & Fresh's Super Knockback (Builder_Mutator_SkinChangeOnWin_C): who wins wears the mode's outfit. The build keeps
// the data alone: the class overrides nothing but its destructor.
class AFortAthenaMutator_SkinChangeOnWin : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SkinChangeOnWin, FortniteGame)

public:
    // The one mutator there is sets its Character only.
    DefineUStructProperty(FFortAthenaLoadout, CosmeticLoadoutToApplyOnWin)
    DefineUProperty(FGameplayTag, GameplayCueTagToApplyOnWin)
    static bool IsAvailable() { return StaticClass() && Member_CosmeticLoadoutToApplyOnWin.IsAvailable() && Member_GameplayCueTagToApplyOnWin.IsAvailable(); }

    // Stripped, and so is its call: a virtual of AFortAthenaMutator's (21.40's PDB: slot 0xFD) that nothing in the build calls
    // (15.50 CL-15526472: slot 0xEB, the empty 0xBA7EF0). Epic's game mode called it as the end game phase started.
    void FortGameModeAthena_ServerEndGamePhaseHasStarted();

    // The call, for the match's mutators, from Core's end of the same phase change (AFortGameModeAthena's GamePhaseChanged).
    static void ServerEndGamePhaseHasStarted(AFortGameModeAthena* GameMode);
};
