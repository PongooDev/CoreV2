#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Engine/NetSerialization.h"
#include "Reflection.h"
#include "StructArray.h"

class AActor;

struct FKnockbackMutatorData : public FFastArraySerializerItem
{
    DefineUnrealStruct(FKnockbackMutatorData, KnockbackRuntime)
    DefineUProperty(AActor*, Pawn)
    DefineUProperty(float, KnockbackMultiplier)

    static bool IsAvailable() { return StaticStruct() && Member_Pawn.IsAvailable() && Member_KnockbackMultiplier.IsAvailable(); }
};

struct FKnockbackMutatorDataArray : public FFastArraySerializer
{
    DefineUnrealStruct(FKnockbackMutatorDataArray, KnockbackRuntime)
    DefineUStructArrayProperty(FKnockbackMutatorData, Entries)

    static bool IsAvailable() { return Member_Entries.IsAvailable(); }
};

// 16.10 took the knockback out of Shockwave (AFortAthenaMutator_PhosphorusWipeout) into a plugin of its own. What the build
// keeps: how far a hit's number counts, its colours and breaking through structures. What it doesn't: storing the
// multipliers.
class AFortAthenaMutator_Knockback : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Knockback, KnockbackRuntime)
    DefineUProperty(bool, bStorePlayerKnockbackData)
    // PreReplication (16.10 0x3AA28E8) sends the array only if both are set.
    DefineUStructProperty(FKnockbackMutatorDataArray, AllPlayersKnockbackData)

public:
    static bool IsAvailable()
    {
        return StaticClass() && Member_bStorePlayerKnockbackData.IsAvailable() && Member_AllPlayersKnockbackData.IsAvailable() && FKnockbackMutatorDataArray::IsAvailable()
            && FKnockbackMutatorData::IsAvailable();
    }
    // Core's name.
    void SaveKnockbackData(AActor* Pawn, float KnockbackMultiplier);
};
