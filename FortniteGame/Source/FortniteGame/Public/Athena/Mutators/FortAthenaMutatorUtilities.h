#pragma once

class AFortAthenaMutator;
class AFortPlayerController;
struct FGameplayTag;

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
};
