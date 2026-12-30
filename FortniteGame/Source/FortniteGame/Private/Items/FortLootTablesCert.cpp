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
#include "FortLootTables1261Data.inl"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLoot, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortLoot)

static constexpr const wchar_t* LootTierDataPath = L"/Game/Items/Datatables/LootTierData_Client.LootTierData_Client";
static constexpr const wchar_t* LootPackagesPath = L"/Game/Items/Datatables/LootPackages_Client.LootPackages_Client";
static constexpr const wchar_t* LootQuotaDataPath = L"/Game/Items/Datatables/LootQuotaData.LootQuotaData";
// Ventures' own tables (13.00 on): UGameDataSTW restricts them to the Stat.Theater.Phoenix tags and keeps the two above
// out of those theaters, so a Venture zone rolls all its loot from these. No client pak has them either.
static constexpr const wchar_t* PhoenixLootTierDataPath = L"/Game/Items/Datatables/PhoenixLootTierData_Client.PhoenixLootTierData_Client";
static constexpr const wchar_t* PhoenixLootPackagesPath = L"/Game/Items/Datatables/PhoenixLootPackages_Client.PhoenixLootPackages_Client";

// Ventures' vending machine (B_Phoenix_VendingMachine's DefaultItemLootTierGroupName), a group newer than Cert. Epic's
// rows aren't in any client build. Epic's Homebase Status Report of 21 July 2020 says "high-rarity weapons", and the community
// wiki prices Legendary ones at the zone's level: Cert's Legendary weapons by type, with WorldHelper.Weapon.SR's 1.75
// firearms to a melee weapon (WorldHelper.Ranged.SR itself also rolls Uncommon shotguns and Epic snipers).
static const FCertLootTierRow PhoenixLootTierRows[] =
{
    { L"Loot_Phoenix_VendingMachine_01", L"Loot_Phoenix_VendingMachine", 1.0f, L"Unlimited", 0, -1, -1, L"", 0, 0, 0, L"WorldPKG.Phoenix.VendingMachine", L"None", 1.0f, { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 }, L"None", false },
};
static const FCertLootPackageRow PhoenixLootPackageRows[] =
{
    { L"WorldPKG.Phoenix.VendingMachine.01", L"WorldPKG.Phoenix.VendingMachine", 0.35f, 1, 0, L"None", L"WorldHelper.Ranged.Assault.SR", L"", L"", -1, -1, false },
    { L"WorldPKG.Phoenix.VendingMachine.02", L"WorldPKG.Phoenix.VendingMachine", 0.35f, 1, 0, L"None", L"WorldHelper.Ranged.Pistol.SR", L"", L"", -1, -1, false },
    { L"WorldPKG.Phoenix.VendingMachine.03", L"WorldPKG.Phoenix.VendingMachine", 0.35f, 1, 0, L"None", L"WorldHelper.Ranged.Shotgun.SR", L"", L"", -1, -1, false },
    { L"WorldPKG.Phoenix.VendingMachine.04", L"WorldPKG.Phoenix.VendingMachine", 0.35f, 1, 0, L"None", L"WorldHelper.Ranged.Sniper.SR", L"", L"", -1, -1, false },
    { L"WorldPKG.Phoenix.VendingMachine.05", L"WorldPKG.Phoenix.VendingMachine", 0.35f, 1, 0, L"None", L"WorldHelper.Ranged.Explosive.SR", L"", L"", -1, -1, false },
    { L"WorldPKG.Phoenix.VendingMachine.06", L"WorldPKG.Phoenix.VendingMachine", 1.0f, 1, 0, L"None", L"WorldHelper.Melee.SR", L"", L"", -1, -1, false },
};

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

// Where the build's game data names the table: 15.30 on, in the Save the World plugin.
static FString GetTablePath(const wchar_t* Path)
{
    FString PluginPath;
    return GetSaveTheWorldPluginPath(Path, PluginPath) ? PluginPath : FString(Path);
}

static UDataTable* CreateTable(const wchar_t* ObjectPath, UScriptStruct* RowStruct)
{
    const FString TablePath = GetTablePath(ObjectPath);
    const FString PackageName = FPackageName::ObjectPathToPackageName(TablePath);
    const FString ObjectName = FPackageName::ObjectPathToObjectName(TablePath);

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

static void AddTierRow(UDataTable* Table, const FCertLootTierRow& Source)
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

static UDataTable* CreateTierTable(const wchar_t* ObjectPath)
{
    UDataTable* Table = CreateTable(ObjectPath, FFortLootTierData::StaticStruct());
    if (!Table)
    {
        return nullptr;
    }
    for (const FCertLootTierRow& Source : CertLootTierRows)
    {
        AddTierRow(Table, Source);
    }
    // 13.00 on: the enemies ask for these (AFortAIDirector::ApplyLootDropDefaults1261), and so do the dungeons, Hit the
    // Road and Frostnite. Ventures' tables take them too.
    if (UGameDataSTW::HasTagRestrictedLootTables())
    {
        for (const FCertLootTierRow& Source : LaterThanCertLootTierRows)
        {
            AddTierRow(Table, Source);
        }
    }
    return Table;
}

static void AddPackageRow(UDataTable* Table, const FCertLootPackageRow& Source)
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

static UDataTable* CreatePackageTable(const wchar_t* ObjectPath)
{
    UDataTable* Table = CreateTable(ObjectPath, FFortLootPackageData::StaticStruct());
    if (!Table)
    {
        return nullptr;
    }
    for (const FCertLootPackageRow& Source : CertLootPackageRows)
    {
        AddPackageRow(Table, Source);
    }
    if (UGameDataSTW::HasTagRestrictedLootTables())
    {
        for (const FCertLootPackageRow& Source : LaterThanCertLootPackageRows)
        {
            AddPackageRow(Table, Source);
        }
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
    return _wcsicmp(*Table.ToStringReference().ToString(), *GetTablePath(Path)) == 0;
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
// ship neither, and its containers still ask for tier groups Cert has. Its enemies' EnemyDrop_ groups are newer: those
// are 12.61's (FortLootTables1261Data.inl). A server-assets pak's own tables load here and are used instead.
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

// Ventures' containers ask for the same tier groups as the other theaters' (the zones' difficulty rows give the same
// loot levels), so Cert's rows fill in for them too, with the vending machine's group.
static void CreateMissingPhoenixTables()
{
    UGameDataSTW* GameDataSTW = Configuration::Get().IsBattleRoyale() ? nullptr : UFortAssetManager::Get().GetGameDataSTW();
    if (!GameDataSTW || !UGameDataSTW::HasTagRestrictedLootTables() || !IsMissing(GameDataSTW->GetTagRestrictedLootTierDataTables(), PhoenixLootTierDataPath)
        || !IsMissing(GameDataSTW->GetTagRestrictedLootPackageDataTables(), PhoenixLootPackagesPath))
    {
        return;
    }
    UDataTable* TierTable = CreateTierTable(PhoenixLootTierDataPath);
    UDataTable* PackageTable = CreatePackageTable(PhoenixLootPackagesPath);
    if (!TierTable || !PackageTable)
    {
        return;
    }
    for (const FCertLootTierRow& Source : PhoenixLootTierRows)
    {
        AddTierRow(TierTable, Source);
    }
    for (const FCertLootPackageRow& Source : PhoenixLootPackageRows)
    {
        AddPackageRow(PackageTable, Source);
    }
    UE_LOG(LogFortLoot, Log, TEXT("Ventures loot tables missing from this build's pak: embedded Cert rows, %s (%d rows), %s (%d rows)"), PhoenixLootTierDataPath, TierTable->GetRowMap().Num(), PhoenixLootPackagesPath,
        PackageTable->GetRowMap().Num());
}

// 15.30 (CL-15341163) has UGameDataSTW in the Save the World plugin ("BuiltInAutoLoad": false), which
// UFortAssetManager::ChangeGameSubMode (0x267DD70, 0x269AD70) loads. Asked before that, GetGameDataSTW gives a new object
// of the class, without a table; ChangeGameSubMode puts the plugin's in its place.
static bool IsGameDataSTWLoaded()
{
    if (UFortGameData::HasLootTierDataTablesMember() || Configuration::Get().IsBattleRoyale() || !UGameDataSTW::HasTagRestrictedLootTables())
    {
        return true;
    }
    UGameDataSTW* const GameDataSTW = UFortAssetManager::Get().GetGameDataSTW();
    if (!GameDataSTW || GameDataSTW->GetTagRestrictedLootTierDataTables().Num() > 0)
    {
        return true;
    }
    static bool bLogged = false;
    UE_CLOG(!bLogged, LogFortLoot, Log, TEXT("Loot tables: %s has none yet, Save the World's plugin isn't loaded"), *GameDataSTW->GetPathName());
    bLogged = true;
    return false;
}

void FortLootTablesCert::CreateMissingTables(UFortGameData* GameData)
{
    static bool bChecked = false;
    if (bChecked || !GameData)
    {
        return;
    }
    if (!IsGameDataSTWLoaded())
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
    UDataTable* TierTable = CreateTierTable(LootTierDataPath);
    UDataTable* PackageTable = CreatePackageTable(LootPackagesPath);
    GameData->SetLootQuotaDataMember(CreateQuotaTable());
    UE_LOG(LogFortLoot, Log, TEXT("Embedded Cert tables: %s (%d rows), %s (%d rows), %s (%d rows)"),
        LootTierDataPath, TierTable ? TierTable->GetRowMap().Num() : 0,
        LootPackagesPath, PackageTable ? PackageTable->GetRowMap().Num() : 0,
        LootQuotaDataPath, GameData->GetLootQuotaDataMember() ? GameData->GetLootQuotaDataMember()->GetRowMap().Num() : 0);
    CreateMissingPhoenixTables();
}
