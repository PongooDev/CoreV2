#pragma once

#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class UEnvQuery;

// What a spawning policy mutator spawns (a UDataAsset in the game): how many (NumItemsToSpawn), and where, an EQS query
// over the mutator's base query's results (ItemPlacementQuery, a UFortQueryGenerator_MutatorBaseQueryResults query).
class UFortAthenaMutator_SpawningPolicyData : public UObject
{
    DefineUnrealClass(UFortAthenaMutator_SpawningPolicyData, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, NumItemsToSpawn)
    DefineUProperty(TAssetPtr<UEnvQuery>, ItemPlacementQuery)
    static bool IsAvailable() { return StaticClass() && Member_NumItemsToSpawn.IsAvailable() && Member_ItemPlacementQuery.IsAvailable(); }
};

// AFortAthenaMutator_Bots' policy (8.20+): spawns PlayerBotPawn through the server bot manager's SpawnBot, then has the
// manager configure the bot (10.40 CL-9380822: its spawned-actor override 0x130B8A0 calls 0x12AA150).
class UFortAthenaMutator_PlayerBotSpawningPolicyData : public UFortAthenaMutator_SpawningPolicyData
{
    DefineUnrealClass(UFortAthenaMutator_PlayerBotSpawningPolicyData, FortniteGame)

public:
    DefineUProperty(UClass*, PlayerBotPawn)
    // 11.00+: what the item's bots are configured with (its spawned-actor override, CL-9562734 0x14571E0).
    DefineOptionalUProperty(float, Skill)
    DefineOptionalUProperty(TArray<UObject*>, SkillSets)
    DefineOptionalUProperty(UObject*, StartupInventory)
    static bool IsAvailable() { return UFortAthenaMutator_SpawningPolicyData::IsAvailable() && StaticClass() && Member_PlayerBotPawn.IsAvailable(); }
};
