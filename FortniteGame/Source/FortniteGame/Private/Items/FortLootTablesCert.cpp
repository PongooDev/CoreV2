#include "pch.h"
#include "Items/FortLootTablesCert.h"
#include "Configuration.h"
#include "Engine/DataTable.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Log.h"
#include "Misc/CString.h"
#include "Misc/PackageName.h"
#include "STW/GameDataSTW.h"
#include "UObject/UObjectGlobals.h"

namespace
{
    struct FCertLootTierRow
    {
        const wchar_t* Name;
        const wchar_t* TierGroup;
        float Weight;
        const wchar_t* QuotaLevel;
        int32_t LootTier;
        int32_t MinWorldLevel;
        int32_t MaxWorldLevel;
        const wchar_t* StreakBreakerCurrency;
        int32_t StreakBreakerPointsMin;
        int32_t StreakBreakerPointsMax;
        int32_t StreakBreakerPointsSpend;
        const wchar_t* LootPackage;
        const wchar_t* LootPreviewPackage;
        float NumLootPackageDrops;
        int32_t LootPackageCategoryWeightArray[11];
        int32_t LootPackageCategoryMinArray[11];
        int32_t LootPackageCategoryMaxArray[11];
        const wchar_t* RequiredGameplayTag;
        bool bAllowBonusLootDrops;
    };

    struct FCertLootPackageRow
    {
        const wchar_t* Name;
        const wchar_t* LootPackageID;
        float Weight;
        int32_t Count;
        int32_t LootPackageCategory;
        const wchar_t* RequiredTag;
        const wchar_t* LootPackageCall;
        const wchar_t* ItemDefinition;
        const wchar_t* PersistentLevel;
        int32_t MinWorldLevel;
        int32_t MaxWorldLevel;
        bool bAllowBonusDrops;
    };

    struct FCertLootQuotaRow
    {
        const wchar_t* Name;
        const wchar_t* QuotaCategory;
        const wchar_t* QuotaLevel;
        int32_t Min;
        int32_t Max;
        float Quota;
        int32_t MinWorldLevel;
        int32_t MaxWorldLevel;
    };
}

#include "FortLootTablesCertData.inl"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLoot, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLoot)

static constexpr const wchar_t* LootTierDataPath = L"/Game/Items/Datatables/LootTierData_Client.LootTierData_Client";
static constexpr const wchar_t* LootPackagesPath = L"/Game/Items/Datatables/LootPackages_Client.LootPackages_Client";
static constexpr const wchar_t* LootQuotaDataPath = L"/Game/Items/Datatables/LootQuotaData.LootQuotaData";

static FName NameOf(const wchar_t* Text)
{
    return FCString::Strcmp(Text, L"None") == 0 ? FName() : FName(Text);
}

static TArray<int32_t> ArrayOf(const int32_t (&Values)[11])
{
    TArray<int32_t> Array;
    for (int32_t Value : Values)
    {
        Array.Add(Value);
    }
    return Array;
}

static ELootQuotaLevel QuotaLevelOf(const wchar_t* Name)
{
    return ELootQuotaLevel{ ELootQuotaLevel::StaticEnumInfo().FindValue(Name) };
}

static UDataTable* CreateTable(const wchar_t* ObjectPath, UScriptStruct* RowStruct)
{
    const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
    const FString ObjectName = FPackageName::ObjectPathToObjectName(ObjectPath);

    UClass* PackageClass = FindObject<UClass>(nullptr, L"/Script/CoreUObject.Package");
    UObject* Package = StaticFindObject(PackageClass, nullptr, *PackageName);
    if (!Package && PackageClass)
    {
        Package = StaticConstructObject_Internal(PackageClass, nullptr, FName(*PackageName), RF_Public, EInternalObjectFlags::RootSet);
    }
    if (!Package || !RowStruct)
    {
        UE_LOG(LogFortLoot, Error, TEXT("FortLootTablesCert: could not create %s"), ObjectPath);
        return nullptr;
    }

    UDataTable* Table = static_cast<UDataTable*>(StaticConstructObject_Internal(UDataTable::StaticClass(), Package, FName(*ObjectName), static_cast<EObjectFlags>(RF_Public | RF_Standalone), EInternalObjectFlags::RootSet));
    if (Table)
    {
        Table->RowStruct = RowStruct;
    }
    return Table;
}

static UDataTable* CreateTierTable()
{
    UDataTable* Table = CreateTable(LootTierDataPath, FFortLootTierData::StaticStruct());
    if (!Table)
    {
        return nullptr;
    }
    for (const FCertLootTierRow& Source : CertLootTierRows)
    {
        FFortLootTierData* Row = reinterpret_cast<FFortLootTierData*>(Table->AddRow(FName(Source.Name)));
        Row->TierGroup = NameOf(Source.TierGroup);
        Row->Weight = Source.Weight;
        Row->QuotaLevel = QuotaLevelOf(Source.QuotaLevel);
        Row->LootTier = Source.LootTier;
        Row->MinWorldLevel = Source.MinWorldLevel;
        Row->MaxWorldLevel = Source.MaxWorldLevel;
        Row->StreakBreakerCurrency = FString(Source.StreakBreakerCurrency);
        Row->StreakBreakerPointsMin = Source.StreakBreakerPointsMin;
        Row->StreakBreakerPointsMax = Source.StreakBreakerPointsMax;
        Row->StreakBreakerPointsSpend = Source.StreakBreakerPointsSpend;
        Row->LootPackage = NameOf(Source.LootPackage);
        Row->LootPreviewPackage = NameOf(Source.LootPreviewPackage);
        Row->NumLootPackageDrops = Source.NumLootPackageDrops;
        Row->LootPackageCategoryWeightArray = ArrayOf(Source.LootPackageCategoryWeightArray);
        Row->LootPackageCategoryMinArray = ArrayOf(Source.LootPackageCategoryMinArray);
        Row->LootPackageCategoryMaxArray = ArrayOf(Source.LootPackageCategoryMaxArray);
        if (FFortLootTierData::HasRequiredGameplayTag())
        {
            Row->RequiredGameplayTag = FGameplayTag{ NameOf(Source.RequiredGameplayTag) };
        }
        else if (FFortLootTierData::HasRequiredGameplayTags())
        {
            // 4.4's container (a BR-only install has no Save the World tables, so these rows fill in for them).
            Row->RequiredGameplayTags.AddTag(FGameplayTag{ NameOf(Source.RequiredGameplayTag) });
        }
        Row->bAllowBonusLootDrops = Source.bAllowBonusLootDrops;
    }
    return Table;
}

static UDataTable* CreatePackageTable()
{
    UDataTable* Table = CreateTable(LootPackagesPath, FFortLootPackageData::StaticStruct());
    if (!Table)
    {
        return nullptr;
    }
    for (const FCertLootPackageRow& Source : CertLootPackageRows)
    {
        FFortLootPackageData* Row = reinterpret_cast<FFortLootPackageData*>(Table->AddRow(FName(Source.Name)));
        Row->LootPackageID = NameOf(Source.LootPackageID);
        Row->Weight = Source.Weight;
        Row->Count = Source.Count;
        Row->LootPackageCategory = Source.LootPackageCategory;
        Row->RequiredTag = NameOf(Source.RequiredTag);
        Row->LootPackageCall = FString(Source.LootPackageCall);
        Row->ItemDefinition.SetPath(FString(Source.ItemDefinition));
        Row->PersistentLevel = FString(Source.PersistentLevel);
        Row->MinWorldLevel = Source.MinWorldLevel;
        Row->MaxWorldLevel = Source.MaxWorldLevel;
        Row->bAllowBonusDrops = Source.bAllowBonusDrops;
    }
    return Table;
}

static UDataTable* CreateQuotaTable()
{
    UDataTable* Table = CreateTable(LootQuotaDataPath, FFortLootQuotaData::StaticStruct());
    if (!Table)
    {
        return nullptr;
    }
    for (const FCertLootQuotaRow& Source : CertLootQuotaRows)
    {
        FFortLootQuotaData* Row = reinterpret_cast<FFortLootQuotaData*>(Table->AddRow(FName(Source.Name)));
        Row->QuotaCategory = NameOf(Source.QuotaCategory);
        Row->QuotaLevel = QuotaLevelOf(Source.QuotaLevel);
        Row->Min = Source.Min;
        Row->Max = Source.Max;
        Row->Quota = Source.Quota;
        Row->MinWorldLevel = Source.MinWorldLevel;
        Row->MaxWorldLevel = Source.MaxWorldLevel;
    }
    return Table;
}

static bool IsNamed(const TAssetPtr<UDataTable>& Table, const wchar_t* Path)
{
    return _wcsicmp(*Table.ToStringReference().ToString(), Path) == 0;
}

// True when the game data names the table and it does not load (1.2's pak ships neither of Cert's two tables).
static bool IsMissing(TArray<TAssetPtr<UDataTable>>& Tables, const wchar_t* Path)
{
    for (int32_t Index = 0; Index < Tables.Num(); ++Index)
    {
        TAssetPtr<UDataTable>& Table = SoftElementAt(Tables, Index);
        if (IsNamed(Table, Path))
        {
            return !Table.LoadSynchronous();
        }
    }
    return false;
}

static bool IsMissing(TStructArray<FTagRestrictedTable>& Tables, const wchar_t* Path)
{
    for (int32_t Index = 0; Index < Tables.Num(); ++Index)
    {
        TAssetPtr<UDataTable>& Table = Tables[Index].SoftTablePtr;
        if (IsNamed(Table, Path))
        {
            return !Table.LoadSynchronous();
        }
    }
    return false;
}

// Whether neither of Save the World's two tables loads. From 10.10 UGameDataSTW names them; 13.00's (CL-13649278) paks
// ship neither, and its containers still ask for tier groups Cert has. Its enemies' EnemyDrop_ groups are newer: they
// drop nothing until a server-assets pak brings the build's own tables, which then load here and are used instead.
static bool AreDefaultTablesMissing(UFortGameData* GameData)
{
    if (UFortGameData::HasLootTierDataTablesMember())
    {
        return IsMissing(GameData->LootTierDataTables, LootTierDataPath) && IsMissing(GameData->LootPackageDataTables, LootPackagesPath);
    }
    UGameDataSTW* GameDataSTW = Configuration::Get().IsBattleRoyale() ? nullptr : UFortAssetManager::Get().GetGameDataSTW();
    if (!GameDataSTW)
    {
        return false;
    }
    if (UGameDataSTW::HasTagRestrictedLootTables())
    {
        return IsMissing(GameDataSTW->GetTagRestrictedLootTierDataTables(), LootTierDataPath) && IsMissing(GameDataSTW->GetTagRestrictedLootPackageDataTables(), LootPackagesPath);
    }
    return IsMissing(GameDataSTW->GetMember_LootTierDataTablesSTW(), LootTierDataPath) && IsMissing(GameDataSTW->GetMember_LootPackageDataTablesSTW(), LootPackagesPath);
}

void FortLootTablesCert::CreateMissingTables(UFortGameData* GameData)
{
    static bool bChecked = false;
    if (bChecked || !GameData)
    {
        return;
    }
    bChecked = true;

    // All three must be missing: on Cert the real assets load and the embedded rows are never read.
    if (GameData->GetLootQuotaDataMember() || !AreDefaultTablesMissing(GameData))
    {
        return;
    }

    UE_LOG(LogFortLoot, Log, TEXT("Loot tables missing from this build's pak: using the embedded Cert tables (3532353)"));
    UDataTable* TierTable = CreateTierTable();
    UDataTable* PackageTable = CreatePackageTable();
    GameData->SetLootQuotaDataMember(CreateQuotaTable());
    UE_LOG(LogFortLoot, Log, TEXT("Embedded Cert tables: %s (%d rows), %s (%d rows), %s (%d rows)"),
        LootTierDataPath, TierTable ? TierTable->GetRowMap().Num() : 0,
        LootPackagesPath, PackageTable ? PackageTable->GetRowMap().Num() : 0,
        LootQuotaDataPath, GameData->GetLootQuotaDataMember() ? GameData->GetLootQuotaDataMember()->GetRowMap().Num() : 0);
}
