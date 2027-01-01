#pragma once

#include "Abilities/GameplayAbility.h"
#include "Reflection.h"
#include "UObject/Stack.h"

// The native class of the ability that knocks a player back (GA_HandlePlayerKnockback), 15.x's UGA_Wipeout_PlayerKnockBackNative.
class UFortGameplayAbility_KnockbackMutator : public UGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility_KnockbackMutator, KnockbackRuntime)
    DefineUFunction(GetCachedMutator)
    DefineUFunction(SaveKnockbackData)

public:
    static void HookNatives();

private:
    DECLARE_FUNCTION(execSaveKnockbackData);
};
