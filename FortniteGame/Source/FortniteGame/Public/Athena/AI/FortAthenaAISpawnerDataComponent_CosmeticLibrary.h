#pragma once

#include "Containers/Array.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

struct FFortAthenaLoadout;

// The look part of an AI spawner data (13.00+). UFortAthenaAISpawnerDataComponent_CosmeticBase::OnSpawned (13.00
// 0x1C96BA0, intact) asks the component for its loadout (GetLoadout) and emotes (GetDances, appended to the loadout's
// Dances), then has the bot controller take the loadout (0x1A79510: CosmeticLoadoutBC, hero, name, the pawn's loadout);
// a loadout without a character is passed as null, so the bot keeps its empty CosmeticLoadoutBC (a default body).
class UFortAthenaAISpawnerDataComponent_CosmeticBase : public UObject
{
    DefineUnrealClass(UFortAthenaAISpawnerDataComponent_CosmeticBase, FortniteGame)
};

// 13.00's Phoebe player bots' look (BP_AISpawnerData_Phoebe's CosmeticComponent, BP_AISpawnerComp_Library_Phoebe: the
// Basic, Default, Promoted and Shop libraries, phoebe_cosmetic_data's cosmeticlibrary.weight.default, Pheobe_Cosmetic_Emotes
// and Phoebe.Controller.Emotes.MaxCount). 12.61 and older have no such class.
class UFortAthenaAISpawnerDataComponent_CosmeticLibrary : public UFortAthenaAISpawnerDataComponent_CosmeticBase
{
    DefineUnrealClass(UFortAthenaAISpawnerDataComponent_CosmeticLibrary, FortniteGame)

public:
    DefineUProperty(TArray<TAssetPtr<UObject>>, CosmeticLibraries)
    DefineUStructProperty(FScalableFloat, DefaultCosmeticLibraryWeight)
    // A reference: the engine's soft pointer (0x28) is longer than Core's TAssetPtr.
    DefineUProperty(TAssetPtr<UObject>, EmotesDataTable)
    DefineUStructProperty(FScalableFloat, EmotesMaxCount)
    static bool IsAvailable()
    {
        return StaticClass() && UFortAthenaAISpawnerDataComponent_CosmeticBase::StaticClass() && Member_CosmeticLibraries.IsAvailable() && Member_DefaultCosmeticLibraryWeight.IsAvailable()
            && Member_EmotesDataTable.IsAvailable() && Member_EmotesMaxCount.IsAvailable();
    }

    // 21.40's GetLoadout_Implementation (0x153631750) and GetDances_Implementation (0x15362FB70, which also takes the
    // bot controller there): both are empty in every client build, 13.00's vtable slots (GetDances +0x268, GetLoadout
    // +0x270, read from CosmeticBase's execs 0x2C18460 / 0x2C18640) are nullsub_3, so the Phoebe bots had no look and no
    // emotes. Restored as a best guess from the component's own data, the way the bot policy item picks for 11.00-12.61's
    // Phoebe (UFortAthenaMutator_PlayerBotSpawningPolicyData::GetRandomCosmeticLoadout): a library drawn by
    // DefaultCosmeticLibraryWeight at its index, then one weighted row of each of its tables; up to EmotesMaxCount (at
    // level 0) distinct weighted dances of EmotesDataTable.
    void GetLoadout_Implementation(FFortAthenaLoadout& OutCosmeticLoadout);
    void GetDances_Implementation(TArray<UObject*>& Dances);
    // Swaps the two slots in the class's vtable (its Blueprint children share it) where they are the stripped stub.
    static void HookVTables();

private:
    static void GetLoadoutHK(UFortAthenaAISpawnerDataComponent_CosmeticLibrary* This, FFortAthenaLoadout& OutCosmeticLoadout);
    static void GetDancesHK(UFortAthenaAISpawnerDataComponent_CosmeticLibrary* This, TArray<UObject*>& Dances);
};
