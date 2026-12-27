#pragma once

#include "Abilities/GameplayAbility.h"
#include "FortAthenaMutator_Phosphorus.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"

class AActor;

struct FPhosphorusWipeoutKnockBackData
{
    DefineUnrealStruct(FPhosphorusWipeoutKnockBackData, PhosphorusWipeoutRuntime)
    DefineUProperty(AActor*, Pawn)
    DefineUProperty(float, KnockBackMultiplier)
    static bool IsAvailable() { return StaticStruct() && Member_Pawn.IsAvailable() && Member_KnockBackMultiplier.IsAvailable(); }
};

class AFortAthenaMutator_PhosphorusWipeout : public AFortAthenaMutator_Phosphorus
{
    DefineUnrealClass(AFortAthenaMutator_PhosphorusWipeout, PhosphorusWipeoutRuntime)
    // Replicated: how far each player flies, over their heads and in the HUD.
    DefineUStructArrayProperty(FPhosphorusWipeoutKnockBackData, AllPlayersKnockBackData)

public:
    static bool IsAvailable() { return StaticClass() && Member_AllPlayersKnockBackData.IsAvailable() && FPhosphorusWipeoutKnockBackData::IsAvailable(); }
    // Core's name.
    void SaveKnockBackData(AActor* Pawn, float KnockBackMultiplier);
};

// The native class of the ability that knocks a player back (GA_PhosphorusWipeout_HandlePlayerKnockback).
class UGA_Wipeout_PlayerKnockBackNative : public UGameplayAbility
{
    DefineUnrealClass(UGA_Wipeout_PlayerKnockBackNative, PhosphorusWipeoutRuntime)
    DefineUFunction(SaveKnockBackData)

public:
    static void HookNatives();

private:
    DECLARE_FUNCTION(execSaveKnockBackData);
};
