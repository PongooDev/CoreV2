#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "StructArray.h"

class AController;
class AFortPlayerPawnAthena;
class AFortPlayerState;
class UWorld;

// 14.10: a marked player and, unreflected before it, their effect's handle.
struct FPlayerMarkerMutatorEffectData
{
    DefineUnrealStruct(FPlayerMarkerMutatorEffectData, FortniteGame)
    DefineUProperty(AFortPlayerState*, MarkedPlayerState)
};

// 14.10+ (Marvel Standoff): once a team has no more than MaxTeamAliveCountForMarker players (3), each of them has
// PlayerMarkerMarkerEffectClass, whose ability (GA_ApplyPMMarker) shows them to the other teams. The build keeps only the
// replication (14.10 0x215CC00).
class AFortAthenaMutator_PlayerMarker : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_PlayerMarker, FortniteGame)

public:
    DefineUStructArrayProperty(FPlayerMarkerMutatorEffectData, PlayerMarkerEffectDataArray)
    DefineUStructProperty(FScalableFloat, MaxTeamAliveCountForMarker)
    DefineUProperty(UClass*, PlayerMarkerMarkerEffectClass)

    static AFortAthenaMutator_PlayerMarker* GetCurrent(UWorld* World);

    // By its place AFortAthenaMutator::HandleInitNewPlayer (14.10 slot 0xD9: 0xE264A0, a jump to the shared empty function;
    // BasicLimitedLives' 0x2109920 in the slot takes the new player's controller), whose caller is gone. Core calls it with
    // each pawn a player or a player bot possesses: it listens to the pawn's death.
    void HandleInitNewPlayer(AController* NewPlayer);
    // Core's: looks at the team again next frame, once a death or a player's leaving has gone through the game mode.
    void UpdateMarkersOfTeamNextTick(uint8_t Team);

private:
    // Core's: the players of the team who are in the match, marked if they are few enough.
    void UpdateMarkersOfTeam(uint8_t Team);
    void MarkPlayer(AFortPlayerState* PlayerState);
    static bool IsInMatch(AController* Controller);

    // OnFortPlayerDied's signature.
    DECLARE_FUNCTION(execCoreOnPawnDied);
};
