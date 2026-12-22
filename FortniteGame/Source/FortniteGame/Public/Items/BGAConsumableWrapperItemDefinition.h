#pragma once

#include "GameplayEffect.h"
#include "Items/FortItemDefinition.h"
#include "UObject/AssetPtr.h"

class AActor;

// The loot table's stand-in for a building gameplay actor that is picked up in place (Battle Royale's foraged items from
// 4.0: Athena_Foraged_LowGravity is the Hop Rock, CBGA_LowGravity_UsingJump_C): ABGAConsumableSpawner rolls it and
// spawns ConsumableClass, an ABuildingGameplayActorConsumable, in the world.
class UBGAConsumableWrapperItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UBGAConsumableWrapperItemDefinition, FortniteGame)

public:
    DefineUProperty(TAssetSubclassOf<AActor>, ConsumableClass)
    // From 11.x (11.21 has them, 10.40 not); before, the loot row's Count is the number.
    DefineUStructProperty(FScalableFloat, MinNumberConsumablesToSpawn)
    DefineUStructProperty(FScalableFloat, MaxNumberConsumablesToSpawn)

    static bool HasNumberConsumablesToSpawn() { return Member_MinNumberConsumablesToSpawn.IsAvailable() && Member_MaxNumberConsumablesToSpawn.IsAvailable(); }

    // Epic's (21.40 0x14A21C0A0): a random number from Min to Max, each read at level 0. 13.00's fireflies are 1 to 5
    // (AthenaGameData's Default.Foraged.FireFlies.Min and .Max), its apples and mushrooms 1 to 4.
    int32_t GetNumberOfConsumablesToSpawn() const;
};
