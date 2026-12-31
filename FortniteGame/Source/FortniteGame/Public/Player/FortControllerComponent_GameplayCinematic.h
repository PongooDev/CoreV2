#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// The intro and outro films a live event plays over the game (16.00; 15.50's UFortControllerComponent_GameplayIntro), on the
// player's controller, made by the event's mutator.
class UFortControllerComponent_GameplayCinematic : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_GameplayCinematic, FortniteGame)
    DefineUFunction(SetReadyForGameplay)

public:
    // Replicated: OnRep_bIsReadyForGameplay lets the player's intro (GameplayIntroHost) go on into the game.
    DefineUProperty(bool, bIsReadyForGameplay)

    // The event's Blueprint calls it on the server once the player's controller is there. No build has the body (16.00
    // CL-15685441's exec 0x3997D18 only steps the parameter, 50 other functions share it; 21.40's 0x145F702D0 is empty).
    void SetReadyForGameplay(bool bInIsReadyForGameplay);

    static void HookNatives();

private:
    DECLARE_FUNCTION(execSetReadyForGameplay);
};
