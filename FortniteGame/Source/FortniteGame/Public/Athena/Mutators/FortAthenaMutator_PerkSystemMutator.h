#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "Player/FortControllerComponent_PerkSystem.h"
#include "Reflection.h"

class APlayerController;

// Spy Games' perks (12.00+; Mutator_PerkSystem_Base_C and its playlist children, Operation: Dropzone's
// Mutator_PerkSystem_Respawn_Op_C, Knockout's CobaltPerkSystemMutator). It gives each player controller a
// UFortControllerComponent_PerkSystem (BeginPlay for the controllers there are, HandleInitNewPlayer for the ones that join
// later), unlocks perks for them (UnlockPerk, from SpyRumble's bus phase), takes their pick (OnMutatorItemSelected) and
// grants the tech as their pawn loads (FortGameStateAthena_OnClientPawnLoaded). 12.21 (CL-12353830) keeps these; the
// component's server bodies are stripped (UFortControllerComponent_PerkSystem restores them).
class AFortAthenaMutator_PerkSystemMutator : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_PerkSystemMutator, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, MaxTimeAtPerkScreen)
    DefineUStructProperty(FScalableFloat, MaxTimeToBlockRespawn)
    // The tech everybody has (Infiltration's STID_DefaultPistol), and what each player's component is given of the settings.
    DefineUProperty(TArray<UFortSpyTechItemDefinition*>, DefaultPerks)
    DefineUStructProperty(FPerkMutatorData, MutatorData)
    static ptrdiff_t DefaultPerksOffset() { return Member_DefaultPerks.GetOffsetChecked(); }
    static bool HasPerkSettings() { return StaticClass() && Member_DefaultPerks.IsAvailable() && Member_MutatorData.IsAvailable(); }

    // Core's, for Operation: Infiltration. Its next round waits for OnReleaseTimerFinished's delegate (14.10 0x2161EB0), after
    // MaxTimeAtPerkScreen; OnBlockRespawnTimerFinished (0x21603A0), after MaxTimeToBlockRespawn, clears that timer. 14.10's
    // rows are 30 and 25, so no round ever began. The release ends a block still on, so the block is made to last longer.
    void KeepRespawnsBlockedUntilRelease();

    // 21.40's AFortAthenaMutator::HandleInitNewPlayer: 12.21's (slot 0xD6, 0xFFFF80095F140B40) makes the joined
    // controller's perk component. The game mode's own call of it (InitNewPlayer's mutator loop) isn't in the client
    // build, so Core's AFortGameModeZone::Login, which runs InitNewPlayer, calls it after. Nothing where the slot isn't found.
    void HandleInitNewPlayer(APlayerController* NewPlayer);
    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);

    // The build's own (intact; 12.21 0xFFFF80095F14F890, by its "[AFortAthenaMutator_PerkSystemMutator::UnlockPerk()]"
    // log): NumPerksToUnlock clamped to MinPerksToUnlock..MaxPerksToUnlock, then UnlockPerkForPlayer for every player
    // controller; with bShowPerkSelectScreen and bFirstUnlock it first rolls everyone's perks (0xFFFF80095F1343A0).
    // AFortAthenaMutator_SpyRumble::UnlockPerk (0xFFFF80095F174CD0) passes 1, its bShowSelectScreen and "none unlocked
    // yet". False where not found.
    bool UnlockPerk(int32_t NumPerksToUnlock, bool bShowPerkSelectScreen, bool bFirstUnlock);

    // The mutator's maker of a controller's perk component (12.21 0xFFFF80095F140D70, named by its "PerkSystemComponent"),
    // and its FortGameStateAthena_OnClientPawnLoaded override (12.21 slot 0x14F, 0xFFFF80095F13AEA0: the slot of
    // AFortAthenaMutator_Goose's, named by its log line). 0 where not found.
    static uintptr_t PerkSystemComponentMaker();
    static uintptr_t OnClientPawnLoadedOverride();
    static int32_t HandleInitNewPlayerIndex();
};
