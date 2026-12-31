#pragma once

class AFortAthenaMutator;
class AFortPlayerController;
class AFortPlayerState;
struct FGameplayTag;
struct FVector;

// 21.40's UFortAthenaMutatorUtilities. No supported build reflects the class, so it is a plain one here.
class UFortAthenaMutatorUtilities
{
public:
    // Gives PC the accolade of AccoladeTag: the XP table's ComplexCustom row with that target tag (13.00's
    // Splash_CobaltRoundWin asks for Athena.LTM.CobaltRespawn.RoundWin). The body is stripped (21.40 0x149237A50 is
    // empty; 12.61's Knockout still calls the shared empty function with these arguments, 0x1A9A18A). It sends what
    // Operation: Infiltration's intact round end sends for its own tags (12.61 0x1AFFF80):
    // SendComplexCustomStatEvent with the mutator as the target object, the tag as the target tag and a count of 1.
    static void GrantAccoladeToPlayer(AFortAthenaMutator* GrantingMutator, const FGameplayTag& AccoladeTag, AFortPlayerController* PC);

    // The build's own (14.20 0x21F0AC0): Location at least HeightAboveGround over the ground under it, up to the playlist's
    // MaxRespawnHeight. Nothing until it has been resolved, by what it logs.
    static void AdjustRespawnLocationForGroundHeight(FVector& Location, float HeightAboveGround, const AFortAthenaMutator* Mutator);
    static bool ResolveAdjustRespawnLocationForGroundHeight();

    // The build's own (21.40 0x1492186E0, 15.20 0x22E4B80, 13.00 0x1F334D0): what the player's mutators answer for it now, on
    // the living pawn: the ability sets (a class's or team's Movement Multiplier), cosmetics, gravity, sliding and voice. The
    // build calls it as a player controller's state becomes or leaves Playing (a respawn), as a player comes onto an island
    // with mutators, and after a delayed team change. True when it was called.
    static bool ApplyMutatorsToPlayer(AFortPlayerState* PlayerState);
    static bool ResolveApplyMutatorsToPlayer();
};
