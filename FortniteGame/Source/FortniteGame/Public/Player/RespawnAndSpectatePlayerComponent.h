#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

class AController;
class AFortAthenaMutator_RespawnAndSpectateSelect;

struct ERespawnAndSpectatePlayerRespawningState
{
    DefineUnrealEnum(ERespawnAndSpectatePlayerRespawningState, FortniteGame)
    DefineUEnumValue(None)
    DefineUEnumValue(WaitingOnTimer)
    DefineUEnumValue(WaitingOnPlayerSelection)
    DefineUEnumValue(WaitingOnClientReady)
    DefineUEnumValue(Respawning)
    DefineUEnumValue(RespawnFinishing)
};

// A player's part of AFortAthenaMutator_RespawnAndSpectateSelect, on their controller (14.20 0xE0 bytes).
class URespawnAndSpectatePlayerComponent : public UActorComponent
{
    DefineUnrealClass(URespawnAndSpectatePlayerComponent, FortniteGame)

public:
    // The server's time the server chooses at.
    DefineUProperty(float, RespawnFailSafeTime)
    DefineUProperty(AFortAthenaMutator_RespawnAndSpectateSelect*, ManagingMutator)
    DefineUProperty(uint8_t, RespawningState)
    // Counts the fades of the client's screen: odd is faded in (each new odd value opens the respawn screen), even is out.
    DefineUProperty(int32_t, ReplicateClientScreenFade_FadeIn)

    static bool IsAvailable();
    static URespawnAndSpectatePlayerComponent* FindFor(AController* Controller);

    // Unreflected, the class's first two members (14.20 0xB0 and 0xB4, -1 for none): SelectRespawnOption (0x21C3520) writes both,
    // FortGameModeAthena_OverrideSpectationTarget (0x21B1BD0) reads the second.
    int32_t& GetRespawnTargetId() const;
    int32_t& GetSpectateTargetId() const;
};
