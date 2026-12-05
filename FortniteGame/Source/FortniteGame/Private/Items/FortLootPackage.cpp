#include "pch.h"
#include "Items/FortLootPackage.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Abilities/FortPlayerAttrSet.h"
#include "Building/BuildingSMActor.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortGameModeZone.h"
#include "FortWorldManager.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/UnrealType.h"

#include <cmath>
#include <format>
#include <string>
#include <vector>

DEFINE_LOG_CATEGORY_STATIC(LogFortLoot, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogFortLootQuota, Log, All);

namespace
{
    float RollFrom(FFortBuildingRandomList* RandomList)
    {
        return RandomList ? RandomList->Next() : FMath::FRand();
    }

    UFortGameData* GetGameData()
    {
        return UFortAssetManager::Get().GetGameData();
    }

    bool PackageRowMatches(const FFortLootPackageData& Row, FName LootPackageName, int32_t LootPackageCategory, const FGameplayTagContainer& ContextTags, int32_t WorldLevel)
    {
        if (Row.LootPackageID != LootPackageName || (LootPackageCategory != -1 && Row.LootPackageCategory != LootPackageCategory))
        {
            return false;
        }
        const FName RequiredTag = Row.RequiredTag;
        if (!RequiredTag.IsNone() && !ContextTags.HasTag(FGameplayTag{ RequiredTag }))
        {
            return false;
        }
        if (WorldLevel >= 0)
        {
            if (Row.MaxWorldLevel >= 0 && WorldLevel > Row.MaxWorldLevel)
            {
                return false;
            }
            if (Row.MinWorldLevel >= 0 && WorldLevel < Row.MinWorldLevel)
            {
                return false;
            }
        }
        return true;
    }

    const FGameplayAttribute& PlayerAttribute(const wchar_t* Name, FGameplayAttribute& Cached)
    {
        if (!Cached.IsValid() && UFortPlayerAttrSet::StaticClass())
        {
            Cached = FGameplayAttribute(UFortPlayerAttrSet::StaticClass()->FindPropertyByName(FName(Name)));
        }
        return Cached;
    }

    // DoubleItemLootChance and DoubleLootRollChance, evaluated on the looter with the given source tags.
    bool RollBonusChance(UAbilitySystemComponent* AbilitySystemComponent, const FGameplayAttribute& Attribute, const FGameplayTagContainer& SourceTags)
    {
        bool bSuccess = false;
        const float Chance = UAbilitySystemBlueprintLibrary::EvaluateAttributeValueWithTags(AbilitySystemComponent, Attribute, SourceTags, FGameplayTagContainer(), bSuccess);
        if (!bSuccess)
        {
            return false;
        }
        const float Roll = FMath::FRand();
        return Chance > 0.0f && Chance >= Roll;
    }
}

void FFortLootQuotaData::GetLootQuotasForCategory(const FName& QuotaCategory, FFortTileLootData& OutLootData, int32_t WorldLevel)
{
    UFortGameData* GameData = GetGameData();
    UDataTable* LootQuotaData = GameData ? GameData->GetLootQuotaData() : nullptr;
    if (!LootQuotaData || QuotaCategory.IsNone())
    {
        return;
    }

    for (auto& Pair : LootQuotaData->GetRowMap())
    {
        const FFortLootQuotaData* Row = reinterpret_cast<const FFortLootQuotaData*>(Pair.Value);
        if (!Row || QuotaCategory != Row->QuotaCategory)
        {
            continue;
        }
        const int32_t MinWorldLevel = Row->MinWorldLevel;
        const int32_t MaxWorldLevel = Row->MaxWorldLevel;
        if ((MinWorldLevel != -1 && WorldLevel < MinWorldLevel) || (MaxWorldLevel != -1 && WorldLevel > MaxWorldLevel))
        {
            continue;
        }

        const uint8_t QuotaLevel = Row->QuotaLevel;
        if (QuotaLevel >= ELootQuotaLevel::GetNumLevels())
        {
            continue;
        }
        FFortLootQuotaData& Quota = OutLootData.GetLootQuota(QuotaLevel);
        if (!Quota.QuotaCategory.IsNone())
        {
            UE_LOG(LogFortLootQuota, Warning, TEXT("Loot quota table contains multiple entries for category %s, quota level %d, and world level %d."), *QuotaCategory.ToString(), QuotaLevel, WorldLevel);
        }
        Quota.QuotaCategory = Row->QuotaCategory;
        Quota.QuotaLevel = Row->QuotaLevel;
        Quota.Min = Row->Min;
        Quota.Max = Row->Max;
        Quota.Quota = Row->Quota;
        Quota.MinWorldLevel = MinWorldLevel;
        Quota.MaxWorldLevel = MaxWorldLevel;
    }
}

int32_t UFortLootLevel::GetItemLevel(const void* LootLevelData, int32_t WorldLevel)
{
    // Once: 5.0 has no callable native (Finder::ResolveLootLive), and the loot rolls ask for every item.
    static bool bResolveTried = false;
    if (!Natives::UFortLootLevel_GetItemLevel && !bResolveTried)
    {
        bResolveTried = true;
        Finder::ResolveLootLive();
    }
    return Natives::UFortLootLevel_GetItemLevel ? Natives::UFortLootLevel_GetItemLevel(LootLevelData, WorldLevel) : 0;
}

int32_t UFortLootTier::FindLootTierFromKey(FName LootTierKey)
{
    UFortGameData* GameData = GetGameData();
    const FFortLootTierData* TierData = GameData ? GameData->FindLootTierDataRow(LootTierKey, L"UFortLootTier::FindLootTierFromKey") : nullptr;
    return TierData ? static_cast<int32_t>(TierData->LootTier) : -1;
}

void UFortLootTier::GetLootTierRows(std::vector<FFortLootTierRow>& OutRows, float& OutTotalWeight, FName TierGroupName, int32_t WorldLevel, int32_t LootTier, const FGameplayTagContainer& ContextTags, uint8_t QuotaLevel)
{
    OutTotalWeight = 0.0f;
    UFortGameData* GameData = GetGameData();
    if (!GameData)
    {
        return;
    }

    const uint8_t NumQuotaLevels = ELootQuotaLevel::GetNumLevels();
    const auto Matches = [&](const FFortLootTierData& Row)
    {
        if (Row.TierGroup != TierGroupName)
        {
            return false;
        }
        if (LootTier != -1 && LootTier != Row.LootTier)
        {
            return false;
        }
        if (QuotaLevel < NumQuotaLevels && QuotaLevel != Row.QuotaLevel)
        {
            return false;
        }
        if (FFortLootTierData::HasRequiredGameplayTag())
        {
            const FGameplayTag& RequiredTag = Row.RequiredGameplayTag;
            if (RequiredTag.IsValid() && !ContextTags.HasTag(RequiredTag))
            {
                return false;
            }
        }
        else if (FFortLootTierData::HasRequiredGameplayTags() && !ContextTags.HasAll(Row.RequiredGameplayTags))
        {
            return false;
        }
        if (WorldLevel >= 0)
        {
            if (Row.MaxWorldLevel >= 0 && WorldLevel > Row.MaxWorldLevel)
            {
                return false;
            }
            if (Row.MinWorldLevel >= 0 && WorldLevel < Row.MinWorldLevel)
            {
                return false;
            }
        }
        return true;
    };

    for (UDataTable* Table : GameData->GetLootTierDataTables())
    {
        UScriptStruct* RowStruct = Table->RowStruct;
        if (!RowStruct || !RowStruct->IsChildOf(FFortLootTierData::StaticStruct()))
        {
            continue;
        }
        for (auto& Pair : Table->GetRowMap())
        {
            FFortLootTierData* Row = reinterpret_cast<FFortLootTierData*>(Pair.Value);
            if (Row && Matches(*Row))
            {
                OutRows.push_back({ Pair.Key, Row });
                OutTotalWeight += Row->Weight;
            }
        }
    }
}

bool UFortLootTier::PickLootTierFromRows(FName& OutLootTierKey, int32_t& OutLootTier, float TotalWeight, const std::vector<FFortLootTierRow>& Rows, FFortBuildingRandomList* RandomList)
{
    if (std::fabs(TotalWeight) <= 0.00000001f)
    {
        return false;
    }

    float Roll = RollFrom(RandomList) * TotalWeight;
    for (const FFortLootTierRow& Row : Rows)
    {
        const float Weight = Row.LootTierData->Weight;
        if (Roll <= Weight)
        {
            OutLootTier = Row.LootTierData->LootTier;
            OutLootTierKey = Row.LootTierKey;
            return true;
        }
        Roll -= Weight;
    }
    return false;
}

bool UFortLootTier::PickLootTierForQuotaLevel(FName& OutLootTierKey, int32_t& OutLootTier, const std::vector<FFortLootTierRow>& Rows, uint8_t QuotaLevel, FFortBuildingRandomList* RandomList)
{
    std::vector<FFortLootTierRow> QuotaRows;
    float TotalWeight = 0.0f;
    for (const FFortLootTierRow& Row : Rows)
    {
        if (Row.LootTierData && Row.LootTierData->QuotaLevel == QuotaLevel)
        {
            QuotaRows.push_back(Row);
            TotalWeight += Row.LootTierData->Weight;
        }
    }
    return PickLootTierFromRows(OutLootTierKey, OutLootTier, TotalWeight, QuotaRows, RandomList);
}

bool UFortLootTier::ShouldDropLoot(FName LootTierKey, const wchar_t* ContextString)
{
    if (LootTierKey.IsNone())
    {
        return false;
    }
    UFortGameData* GameData = GetGameData();
    const FFortLootTierData* TierData = GameData ? GameData->FindLootTierDataRow(LootTierKey, ContextString) : nullptr;
    if (!TierData)
    {
        return false;
    }
    const float Roll = FMath::FRand();
    const float NumLootPackageDrops = TierData->NumLootPackageDrops;
    return NumLootPackageDrops > 0.0f && Roll <= NumLootPackageDrops;
}

bool UFortLootTier::GetLootPackageCategoryCounts(const FFortLootTierData& TierData, int32_t NumLootDrops, std::vector<std::pair<int32_t, int32_t>>& OutCategoryCounts, FFortBuildingRandomList* RandomList)
{
    OutCategoryCounts.clear();
    const TArray<int32_t>& Weights = TierData.LootPackageCategoryWeightArray;
    const TArray<int32_t>& Mins = TierData.LootPackageCategoryMinArray;
    const TArray<int32_t>& Maxs = TierData.LootPackageCategoryMaxArray;
    if (Mins.Num() != Weights.Num() || Mins.Num() != Maxs.Num())
    {
        return false;
    }

    const auto FindCount = [&OutCategoryCounts](int32_t Category) -> int32_t*
    {
        for (auto& [Key, Count] : OutCategoryCounts)
        {
            if (Key == Category)
            {
                return &Count;
            }
        }
        return nullptr;
    };

    int32_t NumDropped = 0;
    for (int32_t Category = 0; Category < Mins.Num(); ++Category)
    {
        if (Mins[Category] > 0)
        {
            OutCategoryCounts.emplace_back(Category, Mins[Category]);
            NumDropped += Mins[Category];
        }
    }
    if (NumDropped > NumLootDrops)
    {
        UE_LOG(LogFortLoot, Warning, TEXT("Requested %i loot drops but minimum drops is %i for loot package %s"), NumLootDrops, NumDropped, *TierData.LootPackage.ToString());
    }

    std::vector<std::pair<int32_t, int32_t>> CategoryWeights;
    int32_t TotalWeight = 0;
    for (int32_t Category = 0; Category < Weights.Num(); ++Category)
    {
        const int32_t Weight = Weights[Category];
        if (Weight <= 0)
        {
            continue;
        }
        const int32_t Max = Maxs[Category];
        const int32_t* Count = FindCount(Category);
        if (Max < 0 || (Count ? *Count : 0) < Max)
        {
            TotalWeight += Weight;
            CategoryWeights.emplace_back(Category, Weight);
        }
    }

    if (NumDropped < NumLootDrops)
    {
        while (TotalWeight > 0)
        {
            int32_t Pick = FMath::RoundToInt(static_cast<float>(TotalWeight) * RollFrom(RandomList));
            size_t Selected = 0;
            while (Selected + 1 < CategoryWeights.size() && Pick > CategoryWeights[Selected].second)
            {
                Pick -= CategoryWeights[Selected].second;
                ++Selected;
            }

            const int32_t Category = CategoryWeights[Selected].first;
            const int32_t Max = Maxs[Category];
            int32_t* Count = FindCount(Category);
            if (!Count)
            {
                OutCategoryCounts.emplace_back(Category, 0);
                Count = &OutCategoryCounts.back().second;
            }
            ++*Count;
            ++NumDropped;

            if (Max >= 0)
            {
                if (*Count > Max)
                {
                    UE_LOG(LogFortLoot, Warning, TEXT("We have dropped %i items of category %i but the max is %i for tier group %s at tier %i."), *Count, Category, Max, *TierData.TierGroup.ToString(), static_cast<int32_t>(TierData.LootTier));
                }
                if (*Count >= Max)
                {
                    TotalWeight -= CategoryWeights[Selected].second;
                    CategoryWeights.erase(CategoryWeights.begin() + Selected);
                }
            }

            if (NumDropped >= NumLootDrops)
            {
                return true;
            }
        }
        if (NumDropped < NumLootDrops)
        {
            UE_LOG(LogFortLoot, Warning, TEXT("Requested %i loot drops but maximum drops is %i for loot package %s"), NumLootDrops, NumDropped, *TierData.LootPackage.ToString());
        }
    }
    return true;
}

FName FChosenQuotaInfo::GetLootTierKey() const
{
    static const int32_t Offset = []
    {
        const UScriptStruct* Struct = StaticStruct();
        const UProperty* Key = Struct ? Struct->FindPropertyByName(FName(L"LootTierKey", FNAME_Find)) : nullptr;
        return Key ? Key->GetOffset_ForInternal() : 8;
    }();
    FName Key;
    memcpy(&Key, reinterpret_cast<const uint8_t*>(this) + Offset, sizeof(int32_t) * 2);
    return Key;
}

bool UFortLootPackage::PickLootDrops(TStructArray<FFortItemEntry>& OutLootToDrop, int32_t WorldLevel, FName LootTierKey, UAbilitySystemComponent* AbilitySystemComponent, const FGameplayTagContainer& ContextTags, bool bAllowBonusDrops, bool bPreview, const TMap<FName, float>* NamedWeightsMap, FFortBuildingRandomList* RandomList)
{
    if (LootTierKey.IsNone())
    {
        return false;
    }

    UFortGameData* GameData = GetGameData();
    const FFortLootTierData* TierData = GameData ? GameData->FindLootTierDataRow(LootTierKey, L"UFortLootPackage::PickLootDrops") : nullptr;
    if (!TierData || !GameData->HasLootPackageDataTables())
    {
        return false;
    }

    // The zone's own weights for a pick that brings none.
    if (!NamedWeightsMap && FFortLootPackageData::HasNamedWeightMult() && Natives::GWorld && *Natives::GWorld)
    {
        const AFortGameModeZone* const GameMode = Cast<AFortGameModeZone>(reinterpret_cast<UObject*>((*Natives::GWorld)->GetAuthGameMode()));
        NamedWeightsMap = GameMode ? GameMode->GetZoneLootNamedWeights() : nullptr;
    }

    const int32_t NumBefore = OutLootToDrop.Num();
    const FName LootPackage = bPreview ? static_cast<FName>(TierData->LootPreviewPackage) : static_cast<FName>(TierData->LootPackage);
    const float NumLootPackageDrops = TierData->NumLootPackageDrops;
    UE_LOG(LogFortLoot, Verbose, TEXT("Selecting %f drops from %s"), NumLootPackageDrops, *LootPackage.ToString());
    if (!LootPackage.IsNone() && NumLootPackageDrops > 0.0f)
    {
        int32_t NumLootDrops = 1;
        if (!bPreview && NumLootPackageDrops >= 1.0f)
        {
            NumLootDrops = FMath::FloorToInt(NumLootPackageDrops);
            const float Fraction = NumLootPackageDrops - static_cast<float>(NumLootDrops);
            if (Fraction > 0.00001f)
            {
                NumLootDrops += Fraction >= RollFrom(RandomList) ? 1 : 0;
            }
        }
        UE_LOG(LogFortLoot, Verbose, TEXT("Actual number of loot drops is: %i"), NumLootDrops);

        std::vector<std::pair<int32_t, int32_t>> CategoryCounts;
        if (bPreview)
        {
            CategoryCounts.emplace_back(0, 1);
        }
        else
        {
            UFortLootTier::GetLootPackageCategoryCounts(*TierData, NumLootDrops, CategoryCounts, RandomList);
        }

        const bool bAllowBonus = !bPreview && bAllowBonusDrops && TierData->bAllowBonusLootDrops;
        for (const auto& [Category, Count] : CategoryCounts)
        {
            UE_LOG(LogFortLoot, Verbose, TEXT("Dropping %i loot packages from drop category %i"), Count, Category);
            for (int32_t Drop = 0; Drop < Count; ++Drop)
            {
                PickLootDropsFromLootPackage(OutLootToDrop, LootPackage, WorldLevel, Category, AbilitySystemComponent, ContextTags, bAllowBonus, NamedWeightsMap, RandomList);
            }
        }
    }

    const bool bDroppedAny = OutLootToDrop.Num() > NumBefore;

    // Stack drops of items that don't allow multiple stacks.
    for (int32_t Index = 0; Index < OutLootToDrop.Num(); ++Index)
    {
        FFortItemEntry& Entry = OutLootToDrop[Index];
        UFortItemDefinition* ItemDefinition = Entry.ItemDefinition;
        if (!ItemDefinition || ItemDefinition->bAllowMultipleStacks)
        {
            continue;
        }
        for (int32_t Other = Index + 1; Other < OutLootToDrop.Num(); ++Other)
        {
            FFortItemEntry& OtherEntry = OutLootToDrop[Other];
            if (static_cast<UFortItemDefinition*>(OtherEntry.ItemDefinition) != ItemDefinition)
            {
                continue;
            }
            const int32_t NewCount = FMath::Max(Entry.Count + OtherEntry.Count, 0);
            if (NewCount != Entry.Count)
            {
                Entry.Count = NewCount;
                Entry.bIsDirty = true;
            }
            OutLootToDrop.RemoveAt(Other--);
        }
    }
    return bDroppedAny;
}

void UFortLootPackage::PickLootDropsFromLootPackage(TStructArray<FFortItemEntry>& OutLootToDrop, FName LootPackageName, int32_t WorldLevel, int32_t LootPackageCategory, UAbilitySystemComponent* AbilitySystemComponent, const FGameplayTagContainer& ContextTags, bool bAllowBonusDrops, const TMap<FName, float>* NamedWeightsMap, FFortBuildingRandomList* RandomList)
{
    UFortGameData* GameData = GetGameData();
    if (!GameData)
    {
        return;
    }

    // A row's weight, or the picker's named weight for its NamedWeightMult when there is one. The named weight is the
    // row's weight, not a factor on it: 8.51's Unvaulting rows (the Drum Gun's in WorldList.AthenaLoot.Weapon.AssaultAuto,
    // NamedWeightMult GW.DrumGun) have Weight 0 and get AthenaGameData's GW.DrumGun (0.85) once it is unvaulted, and
    // Frostnite's supply drops' TrapPatrolWard 0 takes its rows out either way.
    const bool bNamedWeights = NamedWeightsMap && NamedWeightsMap->Num() > 0 && FFortLootPackageData::HasNamedWeightMult();
    // The named weight takes the row out when it isn't above 0 (the dungeons' -10000 for ingredients).
    const auto RowWeight = [NamedWeightsMap, bNamedWeights](FFortLootPackageData& Row, bool* bOutTakenOut = nullptr)
    {
        const float Weight = Row.Weight;
        if (!bNamedWeights)
        {
            return Weight;
        }
        const FName NamedWeightMult = Row.NamedWeightMult;
        if (NamedWeightMult.IsNone())
        {
            return Weight;
        }
        // A Blueprint's map of a name or two (Frostnite's supply drops: TrapPatrolWard 0), looked through as it is.
        for (const auto& Pair : *NamedWeightsMap)
        {
            if (Pair.Key == NamedWeightMult)
            {
                if (bOutTakenOut)
                {
                    *bOutTakenOut = Pair.Value <= 0.0f;
                }
                return FMath::Max(Pair.Value, 0.0f);
            }
        }
        return Weight;
    };

    std::vector<FFortLootPackageData*> Rows;
    float TotalWeight = 0.0f;
    bool bAnyTakenOut = false;
    for (UDataTable* Table : GameData->GetLootPackageDataTables())
    {
        UScriptStruct* RowStruct = Table->RowStruct;
        if (!RowStruct || !RowStruct->IsChildOf(FFortLootPackageData::StaticStruct()))
        {
            continue;
        }
        for (auto& Pair : Table->GetRowMap())
        {
            FFortLootPackageData* Row = reinterpret_cast<FFortLootPackageData*>(Pair.Value);
            if (Row && PackageRowMatches(*Row, LootPackageName, LootPackageCategory, ContextTags, WorldLevel))
            {
                bool bTakenOut = false;
                const float Weight = RowWeight(*Row, &bTakenOut);
                bAnyTakenOut |= bTakenOut;
                if (!bTakenOut)
                {
                    Rows.push_back(Row);
                    TotalWeight += Weight;
                }
            }
        }
    }

    // With every row taken out the package gives nothing.
    if (TotalWeight == 0.0f && !bAnyTakenOut)
    {
        std::wstring Message = std::format(L"Loot Package {} has no valid weights with the following data:\nLootPackageCategory: {}\nWorldLevel: {}\nTags: ", LootPackageName.ToStdString(), LootPackageCategory, WorldLevel);
        const TArray<FGameplayTag>& Tags = ContextTags.GameplayTags;
        for (const FGameplayTag& Tag : Tags)
        {
            Message += Tag.TagName.ToStdString() + L" ";
        }
        UE_LOG(LogFortLoot, Warning, TEXT("%s"), Message.c_str());
    }

    float Roll = RollFrom(RandomList) * TotalWeight;
    FFortLootPackageData* Selected = nullptr;
    for (FFortLootPackageData* Row : Rows)
    {
        const float Weight = RowWeight(*Row);
        if (Roll <= Weight)
        {
            Selected = Row;
            break;
        }
        Roll -= Weight;
    }

    if (Selected)
    {
        UE_LOG(LogFortLoot, Verbose, TEXT("PickLootDropsFromLootPackage selected package %s"), *Selected->LootPackageID.ToString());

        const FString& LootPackageCall = Selected->LootPackageCall;
        if (LootPackageCall.Len() > 0)
        {
            const int32_t Count = Selected->Count;
            const FName CalledPackage(*LootPackageCall);
            for (int32_t Call = 0; Call < Count; ++Call)
            {
                PickLootDropsFromLootPackage(OutLootToDrop, CalledPackage, WorldLevel, -1, AbilitySystemComponent, ContextTags, false, NamedWeightsMap, RandomList);
            }
        }
        else if (Selected->ItemDefinition.ToStringReference().IsNull())
        {
            UE_LOG(LogFortLoot, Warning, TEXT("Loot Package %s does not contain a LootPackageCall or ItemDefinition."), *Selected->LootPackageID.ToString());
        }
        else if (UFortItemDefinition* ItemDefinition = Selected->ItemDefinition.LoadSynchronous())
        {
            int32_t CountMultiplier = 1;
            if (Selected->bAllowBonusDrops && AbilitySystemComponent)
            {
                static FGameplayAttribute DoubleItemLootChance;
                FGameplayTagContainer SourceTags;
                SourceTags.AppendTags(ItemDefinition->GameplayTags);
                SourceTags.AppendTags(ContextTags);
                AbilitySystemComponent->GetOwnedGameplayTags(SourceTags);
                if (RollBonusChance(AbilitySystemComponent, PlayerAttribute(L"DoubleItemLootChance", DoubleItemLootChance), SourceTags))
                {
                    CountMultiplier = 2;
                }
            }

            int32_t ItemLevel = 0;
            if (UFortWorldItemDefinition* WorldItemDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition))
            {
                ItemLevel = UFortLootLevel::GetItemLevel(WorldItemDefinition->GetLootLevelData(), WorldLevel);
            }
            UE_LOG(LogFortLoot, Verbose, TEXT("Dropping %s (Count: %i, CountMultiplier: %i, ItemLevel: %i"), *ItemDefinition->GetName(), static_cast<int32_t>(Selected->Count), CountMultiplier, ItemLevel);

            int32_t Remaining = Selected->Count * CountMultiplier;
            const int32_t MaxStackSize = FMath::Max(static_cast<int32_t>(ItemDefinition->MaxStackSize), 1);
            while (Remaining > 0)
            {
                const int32_t StackCount = FMath::Min(Remaining, MaxStackSize);
                FFortItemEntry& Entry = OutLootToDrop.AddDefaulted();
                UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
                EntryStruct->DestroyStruct(&Entry);
                FFortItemEntry::Construct(&Entry, ItemDefinition, StackCount, FMath::Max(ItemLevel, 0));
                Remaining -= StackCount;
            }
        }
        else
        {
            UE_LOG(LogFortLoot, Warning, TEXT("Failed to load loot package %s."), *Selected->LootPackageID.ToString());
        }
    }

    if (bAllowBonusDrops && AbilitySystemComponent)
    {
        static FGameplayAttribute DoubleLootRollChance;
        FGameplayTagContainer SourceTags;
        AbilitySystemComponent->GetOwnedGameplayTags(SourceTags);
        SourceTags.AppendTags(ContextTags);
        if (RollBonusChance(AbilitySystemComponent, PlayerAttribute(L"DoubleLootRollChance", DoubleLootRollChance), SourceTags))
        {
            PickLootDropsFromLootPackage(OutLootToDrop, LootPackageName, WorldLevel, LootPackageCategory, AbilitySystemComponent, ContextTags, false, NamedWeightsMap, RandomList);
        }
    }
}
