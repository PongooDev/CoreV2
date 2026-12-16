#pragma once

#include "Containers/Array.h"
#include "GameFramework/Info.h"

class APlayerState;

class AGameStateBase : public AInfo
{
    DefineUnrealClass(AGameStateBase, Engine)
    DefineUFunction(GetServerWorldTimeSeconds)

public:
    // Every connected player's state.
    DefineUProperty(TArray<APlayerState*>, PlayerArray)

    // The server's world time, which clients sync to; on the server the world's own TimeSeconds. Reached through its
    // UFunction, so a game state that overrides the virtual answers with its own.
    float GetServerWorldTimeSeconds() const;
};
