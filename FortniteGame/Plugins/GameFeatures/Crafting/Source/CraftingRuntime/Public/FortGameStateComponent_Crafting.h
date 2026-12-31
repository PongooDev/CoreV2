#pragma once

#include "Components/ActorComponent.h"
#include "FortGameModeZone.h"
#include "Reflection.h"
#include "StructArray.h"

class AFortGameStateAthena;

struct FCraftingFormula
{
    DefineUnrealStruct(FCraftingFormula, CraftingRuntime)
    DefineBitfieldUProperty(bEnabled)
    DefineUProperty(FName, ResultLootTierKey)
};

struct FCraftingResult
{
    DefineUnrealStruct(FCraftingResult, CraftingRuntime)
    DefineUProperty(FName, ResultLootTierKey)
    DefineUStructArrayProperty(FItemAndCount, Results)
};

// 16.00: the match's formulas and what each gives, on the game state (the Crafting game feature's).
class UFortGameStateComponent_Crafting : public UActorComponent
{
    DefineUnrealClass(UFortGameStateComponent_Crafting, CraftingRuntime)
    DefineUFunction(OnRep_CraftingResultsList)

public:
    // Replicated: the client's crafting tab shows its results.
    DefineUStructArrayProperty(FCraftingResult, CraftingResultsList)

    static bool IsAvailable();
    static UFortGameStateComponent_Crafting* FindFor(const AFortGameStateAthena* GameState);

    // The match's playlist and its loot tables are in.
    void OnPlaylistDataReady(AFortGameStateAthena* GameState);

    static void HookVTables();

private:
    void UpdateCraftingResultsList();

    static void BeginPlayHK(UFortGameStateComponent_Crafting* This);
    static inline void (*BeginPlayOG)(UFortGameStateComponent_Crafting* This) = nullptr;
};
