#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"

class AController;
class UWorld;

// 10.10's limited lives (Playlist_Soaring_50s' Soaring_50s_LivesMutator: DefaultData.Lives 2). The build keeps all of it:
// its answer to the game state's IsRespawningAllowed (13.00 0x1EA0660) is the respawns left in the player's entry, and a
// definite no for one without an entry; its FortGameStateAthena_OnClientPawnLoaded (0x1EA0B70), from the bus on, adds the
// entry with a player's first pawn and takes a respawn off it with each later one.
class AFortAthenaMutator_BasicLimitedLives : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_BasicLimitedLives, FortniteGame)

public:
    static AFortAthenaMutator_BasicLimitedLives* GetCurrent(UWorld* World);

    // From 14.10 on a player's first pawn no longer adds their entry (up to 14.00 it does). It comes from the mutator's
    // BeginPlay, for the player states there are, and from this one (14.10 0x2109920, slot 0xD9; nothing for one who has an
    // entry), whose caller, the game mode's InitNewPlayer loop, isn't in the client build. It reads only the controller's
    // PlayerState, so an AI controller will do.
    void HandleInitNewPlayer(AController* NewPlayer);

    // The game state asks it of each mutator once a client says its pawn has loaded (ServerClientPawnLoaded). A player bot
    // has no client, so Core tells the mutator of a bot's new pawn. It reads only the controller's Pawn and PlayerState
    // (10.40, 12.61, 13.00 and 13.30 alike), so an AI controller will do.
    void FortGameStateAthena_OnClientPawnLoaded(AController* Controller);
};
