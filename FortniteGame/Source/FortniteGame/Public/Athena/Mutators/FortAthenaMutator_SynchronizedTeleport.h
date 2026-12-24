#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "Templates/Function.h"

class AController;
class AFortPlayerStateAthena;
class FText;

// EFortPawnStasisMode (AFortPlayerPawn::StasisMode). NoMovementOrTurning holds a pawn on the ground (it still falls);
// NoMovementOrFalling holds it where it is, in the air too (UFortMovementComp_Character::SetMovementMode refuses while it
// is set).
class EFortPawnStasisMode
{
    DefineUnrealEnum(EFortPawnStasisMode, FortniteGame)
    DefineUEnumValue(None)
    DefineUEnumValue(NoMovementOrFalling)
};

// One player of a group teleport: 21.40's FSynchronizedTeleportPlayer by its members. 12.50's own (0x20 bytes, only
// FortPlayerState reflected, at +0x10) isn't laid out like this, so Core passes its own and leaves the build's
// PendingTeleportPlayers (+0x2D8) alone.
struct FSynchronizedTeleportPlayer
{
    bool bHasTeleported = false;
    FVector TeleportLocation;
    AFortPlayerStateAthena* FortPlayerState = nullptr;
    float TeleportYaw = 0.0f;
};

// A round mode's teleport of its players (12.21+; Knockout's and, 12.50, Operation: Payload's
// Mutator_Uranium_SynchronizedTeleport_C, the mode mutator's TeleportMutator). 12.50 keeps only
// HandlePlayerPawnPossessedPostRespawn (exec 0x27E2610, body 0x1AFB6B0), which takes itself off the controller's delegate,
// finds the player's pending entry and ends there: the teleport and what starts it are compiled out. 21.40 names the
// start BeginGroupTeleport (its FBeginGroupTeleportParams isn't in 12.50) and keeps PendingTeleportPlayers,
// CompleteTeleportPlayers and PlayersInStasis.
class AFortAthenaMutator_SynchronizedTeleport : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SynchronizedTeleport, FortniteGame)

public:
    // The controllers whose pawns the teleport holds until the mode lets them into the round.
    DefineUProperty(TArray<AController*>, PlayersInStasis)
    // How long a group teleport waits for its players before it goes on without them.
    DefineUStructProperty(FScalableFloat, TeleportFailsafeTimeout)
    // 14.00+, true but during a group teleport: a client streams the world in from StreamInDistanceDuringLoadOverride away
    // while it is false (OnRep_TeleportComplete 0x20E3C60).
    DefineOptionalUProperty(bool, bTeleportComplete)

    static bool IsAvailable() { return StaticClass() && Member_PlayersInStasis.IsAvailable(); }

    // 21.40's name. Core's body, a best guess: 12.50 respawns each player and teleports the new pawn as it is possessed
    // (the stripped end of HandlePlayerPawnPossessedPostRespawn); Core moves the pawn the player has, as Knockout's round
    // teleport does (AFortAthenaMutator_Cobalt::TeleportPlayersToStormShields), so nobody loses their inventory to a
    // respawn the build has no grant left for. Each entry's pawn goes to TeleportLocation facing TeleportYaw and is held
    // there (PlayersInStasis); bHasTeleported says which entries had a living pawn. Returns how many were moved.
    int32_t BeginGroupTeleport(TArray<FSynchronizedTeleportPlayer>& Players);
    // The same behind each player's respawn screen (from 13.40, whose RespawnCameraData has a SynchronizedTeleport row):
    // HudReasonText shows while the client streams the place in, and the pawn moves once it is ready, or at once for a bot.
    // The places are on the ground, so a pawn nothing can hold doesn't skydive. OnCompleteForPlayer and OnComplete stand for
    // 21.40's OnGroupTeleportCompleteForPlayer and OnGroupTeleportComplete, which 13.40 doesn't reflect. A best guess.
    void BeginGroupTeleport(const TArray<FSynchronizedTeleportPlayer>& Players, const FText& HudReasonText, TFunction<void(AFortPlayerStateAthena*)> OnCompleteForPlayer,
        TFunction<void()> OnComplete);
    // Core's name: the held pawns are let go, and with bSkydive one in the air skydives from there. Returns how many were
    // let go.
    int32_t ReleasePlayersInStasis(bool bSkydive = true);

private:
    void OnPlayerTeleported(AFortPlayerStateAthena* PlayerState);
    void OnTeleportFailsafeTimeout();
    void CompleteGroupTeleport();
    void EndGroupTeleport();
    void SetTeleportComplete(bool bComplete);
};
