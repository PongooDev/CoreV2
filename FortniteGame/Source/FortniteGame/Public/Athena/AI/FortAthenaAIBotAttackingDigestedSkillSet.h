#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

// What a bot's skill makes of AI_skill_phoebe_bot_attacking (14.10: Digest 0x1EA2490), which its MeleeAttack evaluator goes by
// (0x1EE70D0): a target further than MaxDistanceToEngageMeleeSq, or with a ranged weapon in hand while
// bOnlyEngageMeleeAgainstThreatThatHasNoRangeWeapon, is left alone.
class UFortAthenaAIBotAttackingDigestedSkillSet : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotAttackingDigestedSkillSet, FortniteGame)

public:
    DefineUProperty(float, MaxDistanceToEngageMeleeSq)
    DefineUProperty(bool, bOnlyEngageMeleeAgainstThreatThatHasNoRangeWeapon)
    static bool IsAvailable() { return StaticClass() && Member_MaxDistanceToEngageMeleeSq.IsAvailable() && Member_bOnlyEngageMeleeAgainstThreatThatHasNoRangeWeapon.IsAvailable(); }
};
