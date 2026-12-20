#pragma once

#include "FortGameData.h"

// 10.10 (CL-7955722) splits UFortGameData: Save the World's part is UGameDataSTW (UFortAssetManager::GetGameDataSTW),
// whose members keep their UFortGameData names but the loot tables and the AI director.
class UGameDataSTW : public UObject
{
    DefineUnrealClass(UGameDataSTW, FortniteGame)

public:
    DefineUStructProperty(FQuickBarData, QuickBarDefinitions)
    DefineUStructArrayProperty(FItemDefinitionAndCount, DefaultInventoryList)
    DefineUStructProperty(FConditionalFoundationQuota, ConditionalFoundationQuota)
    DefineUProperty(TArray<TAssetPtr<UFortWorldItemDefinition>>, HarvestingTools)
    DefineUStructProperty(FFortPlayerSpawnPadPlacementData, DefaultPlayerSpawnPadPlacementData)
    DefineUProperty(TAssetSubclassOf<UObject>, SharedMissionListsClass)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, BluGloItemDefinition)
    DefineUProperty(TArray<TAssetPtr<UFortWorldItemDefinition>>, CheatInventoryItems)
    DefineUProperty(TAssetPtr<UFortHomebaseManager>, HomebaseManager)
    DefineUProperty(TAssetPtr<UFortAbilitySet>, GenericPlayerAbilitySet)
    DefineUProperty(TArray<TAssetPtr<UDataTable>>, LootTierDataTablesSTW)
    DefineUProperty(TArray<TAssetPtr<UDataTable>>, LootPackageDataTablesSTW)
    DefineUProperty(TAssetSubclassOf<AFortAIDirector>, AIDirectorSTW)
    // The gift a mission's rewards come in (12.60: SecondaryMissionRewardItemDefinition, a UFortBackpackItemDefinition).
    DefineOptionalUProperty(TAssetPtr<UFortWorldItemDefinition>, MissionRewardPackItemDefinition)

    static bool HasConditionalFoundationQuota() { return Member_ConditionalFoundationQuota.IsAvailable(); }
    static ptrdiff_t ConditionalFoundationQuotaOffset() { return Member_ConditionalFoundationQuota.GetOffsetChecked(); }

    const FQuickBarData& GetQuickBarDefinition(EFortQuickBars InQuickBar) const
    {
        const FQuickBarData& Definitions = QuickBarDefinitions;
        const uint8_t* Definition = reinterpret_cast<const uint8_t*>(&Definitions) + static_cast<size_t>(InQuickBar) * FQuickBarData::StaticStruct()->GetStructureSize();
        return *reinterpret_cast<const FQuickBarData*>(Definition);
    }
};
