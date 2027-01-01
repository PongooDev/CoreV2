#pragma once

#include "Athena/FortPlayerControllerAthena.h"
#include "Containers/Array.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"
#include "UObject/PrimaryAssetId.h"

class APawn;
class UFortItemDefinition;
struct FScalableFloat;

// The items a player bot starts with (11.00+; BP_PhoebeSpawningItemData's: WID_Harvest_Pickaxe_Athena_C_T01).
class UFortAthenaAIBotInventoryItems : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotInventoryItems, FortniteGame)

public:
    // UFortItemDefinition* up to 13.00; the build's reflection says what the elements are.
    DefineUProperty(FScriptArray, Items)
};

// A player bot's look (11.00+): the loadout the bot manager's configure step copies into the bot controller's
// CosmeticLoadoutBC (CL-9562734 0x108F030), whose character gives the bot its hero and whose loadout goes on the pawn.
class UFortAthenaAIBotCharacterCustomization : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotCharacterCustomization, FortniteGame)

public:
    DefineUStructProperty(FFortAthenaLoadout, CustomizationLoadout)
};

// One weighted cosmetic of a Phoebe cosmetic library's tables (Phoebe_Cosmetic_Characters_Basic and its siblings).
struct FFortBotCosmeticItemDataTableRow
{
    DefineUnrealStruct(FFortBotCosmeticItemDataTableRow, FortniteGame)
    DefineUProperty(FPrimaryAssetId, PrimaryAssetId)
    DefineUProperty(float, Weight)
};

// One weighted predefined set of a cosmetic library's PredefineSetsDataTable (12.00+; MANG_Cosmetic_Sets_Default: a
// henchman outfit per faction, SetTag Athena.Faction.Ego / .Alter / .Default.POI.*). A None id leaves its slot alone.
struct FFortBotCosmeticItemSetDataTableRow
{
    DefineUnrealStruct(FFortBotCosmeticItemSetDataTableRow, FortniteGame)
    DefineUProperty(FPrimaryAssetId, CharacterAssetId)
    DefineUProperty(FPrimaryAssetId, GliderAssetId)
    DefineUProperty(FPrimaryAssetId, SkyDiveContrailAssetId)
    DefineUProperty(FPrimaryAssetId, BackpackAssetId)
    DefineUProperty(FPrimaryAssetId, PickaxeAssetId)
    DefineUProperty(float, Weight)
    DefineUProperty(FGameplayTag, SetTag)
};

// What a SpawnBot caller adds to the BotData for one bot (12.00+ SpawnBot's InRuntimeBotData; BP_MANG_Spawner sets
// PredefinedCosmeticSetTag to its SpawnerFactionTag).
struct FFortAthenaAIBotRunTimeCustomizationData
{
    DefineUnrealStruct(FFortAthenaAIBotRunTimeCustomizationData, FortniteGame)
    DefineUProperty(FGameplayTag, PredefinedCosmeticSetTag)
};

// A set of weighted cosmetic tables, one per loadout slot (Phoebe_CosmeticLibraryBasic, _Default, _Promoted).
class UFortAthenaAIBotCosmeticLibraryData : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotCosmeticLibraryData, FortniteGame)

public:
    // 12.00+: whole looks picked by tag (FFortBotCosmeticItemSetDataTableRow); the henchmen's library has only these.
    DefineUProperty(TAssetPtr<UObject>, PredefineSetsDataTable)
    DefineUProperty(TAssetPtr<UObject>, CharactersDataTable)
    DefineUProperty(TAssetPtr<UObject>, GlidersDataTable)
    DefineUProperty(TAssetPtr<UObject>, SkyDiveContrailsDataTable)
    DefineUProperty(TAssetPtr<UObject>, BackpacksDataTable)
    DefineUProperty(TAssetPtr<UObject>, PickaxesDataTable)

    // Core's: one weighted row of each table into OutLoadout's slot (character, pickaxe, glider, contrail, backpack), as
    // the bot policy item's pick does for Phoebe. False when no character or pickaxe was picked.
    bool PickRandomCosmeticLoadout(FFortAthenaLoadout& OutLoadout) const;

    // Core's (best guess; Epic's name isn't in the 21.40 PDB): one row of PredefineSetsDataTable whose SetTag is SetTag
    // or one of its parents, drawn by Weight, into OutLoadout's slots. False when no row matched or its character
    // didn't load.
    bool PickPredefinedCosmeticSet(const FGameplayTag& SetTag, FFortAthenaLoadout& OutLoadout) const;
};

// Core's, shared by the Phoebe cosmetic picks (defined in FortAthenaMutator_SpawningPolicyData.cpp): a library of
// Libraries drawn by LibraryWeight at its index, loaded (null when none has weight or it doesn't load); and up to Count
// distinct rows of a FFortBotCosmeticItemDataTableRow table, each drawn by its Weight from the rows not yet drawn, loaded
// (OutWeightedRows: the table's rows with weight, -1 when the table didn't load). A table the build doesn't ship is read
// from Core's baked copy (FortAthenaAIBotCosmeticTableData), skipping rows whose item doesn't load.
UFortAthenaAIBotCosmeticLibraryData* PickWeightedCosmeticLibrary(const TArray<TAssetPtr<UObject>>& Libraries, const FScalableFloat& LibraryWeight);
TArray<UObject*> PickWeightedCosmetics(const TAssetPtr<UObject>& TableAsset, int32_t Count, int32_t& OutWeightedRows);
// For the log: the table's path and where its rows come from (the build's table with its row count, Core's baked copy,
// or neither).
FString DescribeCosmeticTable(const TAssetPtr<UObject>& TableAsset);

// The cosmetic libraries a bot policy item picks from (Phoebe_CosmeticSettings), weighted by the item's
// CosmeticLibraryWeight at each library's index.
class UFortAthenaAIBotCosmeticData : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotCosmeticData, FortniteGame)

public:
    DefineUProperty(TArray<TAssetPtr<UObject>>, CosmeticLibraries)
};

// A player bot's setup (a UDataAsset, 11.00+): the pawn and what of the bot controller's defaults it overrides.
// UFortServerBotManagerAthena::SpawnBot (11.00 CL-9562734 0x13CDD20) spawns PawnClass and passes each overridden field to
// the bot's configuration, the one the spawning policy's items give their bots (Skill, SkillSets, StartupInventory).
class UFortAthenaAIBotCustomizationData : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotCustomizationData, FortniteGame)

public:
    DefineUProperty(UClass*, PawnClass)
    DefineBitfieldUProperty(bOverrideSkillLevel)
    DefineBitfieldUProperty(bOverrideSkillSets)
    DefineBitfieldUProperty(bOverrideStartupInventory)
    DefineUProperty(float, SkillLevel)
    DefineUProperty(TArray<UObject*>, SkillSets)
    // 11.30 (CL-10708866) on, in SkillSets' place: skill set classes (TArray<TSubclassOf<UFortAthenaAIBotSkillSet>>).
    DefineUProperty(TArray<UClass*>, SkillSetOverrideClasses)
    static bool HasSkillSetOverrideClasses() { return Member_SkillSetOverrideClasses.IsAvailable(); }
    DefineUProperty(UObject*, StartupInventory)
    // The look SpawnBot's configure step gives the bot (a UFortAthenaAIBotCharacterCustomization), when overridden.
    DefineBitfieldUProperty(bOverrideCharacterCustomization)
    DefineUProperty(UObject*, CharacterCustomization)
    static bool HasCharacterCustomization() { return Member_bOverrideCharacterCustomization.IsAvailable() && Member_CharacterCustomization.IsAvailable(); }
    // 11.31+ (EBotDataOverrideCosmeticMode: SpecificLoadout 0, CosmeticLibrary 1): where an overridden look comes from,
    // CharacterCustomization's loadout or a pick from CosmeticCustomizationLibrary (a UFortAthenaAIBotCosmeticLibraryData;
    // BD_FrenchYedoc_JW, the Battle Lab Bot Grenade's, uses the library). The library is read by reference: the engine's
    // soft pointer (0x28) is longer than Core's TAssetPtr.
    DefineUProperty(uint8_t, OverrideCosmeticMode)
    DefineUProperty(TAssetPtr<UObject>, CosmeticCustomizationLibrary)
    static bool HasCosmeticLibrary() { return Member_OverrideCosmeticMode.IsAvailable() && Member_CosmeticCustomizationLibrary.IsAvailable(); }

    // Restored (best guess at Epic's name; the 21.40 PDB has none): the stripped call in UFortServerBotManagerAthena::SpawnBot
    // (11.31 0x162C838, 11.50 0x16EB4F4; Finder::SpawnBotCosmeticLoadoutCall) that fills the bot's loadout from this
    // BotData when bOverrideCharacterCustomization is set, before the configure step gets it.
    // 12.00+ passes SpawnBot's InRuntimeBotData: in library mode its PredefinedCosmeticSetTag picks the library's
    // predefined set (the henchmen's faction outfit). Null before 12.00. UFortServerBotManagerAthena::SpawnAI (12.61; Finder::
    // SpawnAICosmeticLoadoutCall) makes the same call for an AISpawnerData's BotData.
    void GetOverrideCosmeticLoadout(APawn* BotPawn, FFortAthenaLoadout& OutLoadout, const FFortAthenaAIBotRunTimeCustomizationData* RuntimeBotData) const;
    static void HookSpawnBotCall();

private:
    // The 4th argument: SpawnBot's InRuntimeBotData from 12.00 (its r9 = the exec's local struct); 11.31-11.50 pass a
    // leftover register there, so it is read only where the build reflects FFortAthenaAIBotRunTimeCustomizationData.
    static void GetOverrideCosmeticLoadoutCall(const UFortAthenaAIBotCustomizationData* This, APawn* BotPawn, FFortAthenaLoadout* OutLoadout, const void* RuntimeBotData);
    // 16.00, where that call is inlined away: runs in front of SpawnBot's configure step (Finder::SpawnBotConfigureCall), which is
    // given the same loadout, still empty.
    static void SpawnBotConfigureCall(UObject* BotManager, APawn* BotPawn, void* BehaviorTree, FFortAthenaLoadout* Loadout, void* A5, void* A6, void* A7, void* A8, void* A9, void* A10, void* A11,
        void* A12, void* A13, void* A14, const void* RuntimeBotData, const UFortAthenaAIBotCustomizationData* BotData);
    // SpawnAI's 4th argument is FGameplayTag::EmptyTag (12.61 0xFFFF8009A1343D30), not a runtime data struct: no set tag.
    static void GetOverrideCosmeticLoadoutSpawnAICall(const UFortAthenaAIBotCustomizationData* This, APawn* BotPawn, FFortAthenaLoadout* OutLoadout, const void* EmptyTag);

public:
    static bool IsAvailable()
    {
        return StaticClass() && Member_PawnClass.IsAvailable() && Member_bOverrideSkillLevel.IsAvailable() && Member_bOverrideSkillSets.IsAvailable()
            && Member_bOverrideStartupInventory.IsAvailable() && Member_SkillLevel.IsAvailable() && (Member_SkillSets.IsAvailable() || Member_SkillSetOverrideClasses.IsAvailable()) && Member_StartupInventory.IsAvailable();
    }
};
