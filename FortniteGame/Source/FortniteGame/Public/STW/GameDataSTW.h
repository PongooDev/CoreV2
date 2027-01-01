#pragma once

#include "FortGameData.h"

// 13.00 (CL-13649278): a loot table and the game mode's tags it is for (0x70 bytes: the soft pointer, then the query).
struct FTagRestrictedTable
{
    DefineUnrealStruct(FTagRestrictedTable, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UDataTable>, SoftTablePtr)
    DefineUProperty(FGameplayTagQuery, TagQuery)
};

// 10.10 (CL-7955722) splits UFortGameData: Save the World's part is UGameDataSTW (UFortAssetManager::GetGameDataSTW),
// whose members keep their UFortGameData names but the loot tables and the AI director.
class UGameDataSTW : public UObject
{
    DefineUnrealClass(UGameDataSTW, FortniteGame)

public:
    // Save the World's perk tables, UFortGameData's before the split (FAlterationSlotsLoadout, FAlterationSlotDefinition,
    // FAlterationGroup and FAlterationNamedExclusions rows).
    DefineUProperty(TAssetPtr<UDataTable>, AlterationSlotsLoadouts)
    DefineUProperty(TAssetPtr<UDataTable>, AlterationSlotDefinitions)
    DefineUProperty(TAssetPtr<UDataTable>, AlterationGroups)
    DefineUProperty(TAssetPtr<UDataTable>, AlterationNamedExclusions)
    static bool HasAlterationTables()
    {
        return StaticClass() && Member_AlterationSlotsLoadouts.IsAvailable() && Member_AlterationSlotDefinitions.IsAvailable() && Member_AlterationGroups.IsAvailable() && Member_AlterationNamedExclusions.IsAvailable();
    }
    DefineUStructProperty(FQuickBarData, QuickBarDefinitions)
    DefineUStructArrayProperty(FItemDefinitionAndCount, DefaultInventoryList)
    DefineUStructProperty(FConditionalFoundationQuota, ConditionalFoundationQuota)
    // By how many players are scored, one to five.
    DefineOptionalUProperty(float, GroupScoreRates)
    float GetGroupScoreRate(int32_t NumPlayers) const
    {
        constexpr int32_t NumRates = 5;
        return NumPlayers > 0 && NumPlayers <= NumRates && Member_GroupScoreRates.IsAvailable() ? (&Reflection::AccessMember<float>(this, Member_GroupScoreRates))[NumPlayers - 1] : 1.0f;
    }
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

private:
    // 13.00 keeps FTagRestrictedTables in the two loot table arrays, where 10.10 to 12.61 have soft pointers.
    static inline Reflection::FMemberInfo Member_LootTierDataTablesSTWTagged{ &StaticReflectionOwner, TEXT("LootTierDataTablesSTW"), 0, Reflection::EMemberKind::StructArray, &FTagRestrictedTable::StaticReflectionOwner };
    static inline Reflection::FMemberInfo Member_LootPackageDataTablesSTWTagged{ &StaticReflectionOwner, TEXT("LootPackageDataTablesSTW"), 0, Reflection::EMemberKind::StructArray, &FTagRestrictedTable::StaticReflectionOwner };

public:
    static bool HasTagRestrictedLootTables() { return Member_LootTierDataTablesSTWTagged.IsAvailable() && Member_LootPackageDataTablesSTWTagged.IsAvailable(); }
    TStructArray<FTagRestrictedTable>& GetTagRestrictedLootTierDataTables() const { return Reflection::AccessMember<TStructArray<FTagRestrictedTable>>(this, Member_LootTierDataTablesSTWTagged); }
    TStructArray<FTagRestrictedTable>& GetTagRestrictedLootPackageDataTables() const { return Reflection::AccessMember<TStructArray<FTagRestrictedTable>>(this, Member_LootPackageDataTablesSTWTagged); }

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
