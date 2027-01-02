#pragma once

#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AFortAIDirector;
class UDataTable;
class UFortAbilitySet;
class UFortItemDefToItemVariantDataMapping;
class UFortItemsForEventMapping;

// 10.10 (CL-7955722) splits UFortGameData: Battle Royale's part is UGameDataBR (UFortAssetManager::GetGameDataBR).
class UGameDataBR : public UObject
{
    DefineUnrealClass(UGameDataBR, FortniteGame)

public:
    DefineUProperty(TArray<TAssetPtr<UDataTable>>, LootTierDataTablesBR)
    DefineUProperty(TArray<TAssetPtr<UDataTable>>, LootPackageDataTablesBR)
    DefineUProperty(TAssetSubclassOf<AFortAIDirector>, AIDirectorBR)
    // UFortGameData::AthenaPlayerAbilitySet before 10.10 (GAS_AthenaPlayer).
    DefineUProperty(TAssetPtr<UFortAbilitySet>, PlayerAbilitySetBR)
    // The XP events stat events earn (AthenaObjectiveStatXPTable, FFortQuestObjectiveStatXPTableRow): 11.00's medals and
    // in-match XP popups.
    DefineUProperty(TAssetPtr<UDataTable>, QuestEventXPTable)

    static bool HasQuestEventXPTable() { return Member_QuestEventXPTable.IsAvailable(); }
    // The island templates a player can make (DT_IslandTemplateDefinitions, FFortRealEstatePlotItemTableRow).
    DefineUProperty(TAssetPtr<UDataTable>, CreativeRealEstatePlotTable)
    static bool HasCreativeRealEstatePlotTable() { return StaticClass() && Member_CreativeRealEstatePlotTable.IsAvailable(); }
    // 10.10+: the calendar events' named loot weights (UFortGameData's on 9.20 to 10.0).
    DefineUProperty(TAssetPtr<UFortItemsForEventMapping>, FortItemsForEventMapping)
    static bool HasFortItemsForEventMapping() { return StaticClass() && Member_FortItemsForEventMapping.IsAvailable(); }
    // 13.20+: which items have variants (14.00's fish).
    DefineUProperty(TAssetPtr<UFortItemDefToItemVariantDataMapping>, ItemDefToItemVariantDataMappingAsset)
    static bool HasItemDefToItemVariantDataMappingAsset() { return StaticClass() && Member_ItemDefToItemVariantDataMappingAsset.IsAvailable(); }
};
