#pragma once

#include "Components/ActorComponent.h"
#include "UObject/ScriptDelegates.h"

class AFortMinigame;

// A device's link to its island's game. The game finds its devices' components itself and is intact on the server
// (11.01 CL-9728272): AFortMinigame::HandleMinigameComponentAdded (0x188ECD0) binds the component's handlers to its own
// events, sets CurrentMinigame and has HandleMinigameSet broadcast OnAddedToMinigame; HandleMinigameStateChanged (0x188F5D0)
// broadcasts MinigameStateChangedDelegate.
class UFortMinigameLogicComponent : public UActorComponent
{
    DefineUnrealClass(UFortMinigameLogicComponent, FortniteGame)

public:
    DefineUProperty(FMulticastScriptDelegate, MinigameStateChangedDelegate)
    DefineUProperty(FMulticastScriptDelegate, OnAddedToMinigame)
    DefineUProperty(AFortMinigame*, CurrentMinigame)

    static bool HasMinigameEvents() { return Member_MinigameStateChangedDelegate.IsAvailable() && Member_OnAddedToMinigame.IsAvailable() && Member_CurrentMinigame.IsAvailable(); }
    // OnAddedToMinigame's signature, for a native to bind to it.
    static const UFunction* OnAddedToMinigameSignature();
};
