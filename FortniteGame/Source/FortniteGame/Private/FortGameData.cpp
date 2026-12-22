#include "pch.h"
#include "FortGameData.h"
#include "Athena/GameDataBR.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Configuration.h"
#include "FortAssetManager.h"
#include "STW/GameDataSTW.h"
#include "Curves/CurveBase.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "FortGameMode.h"
#include "GameFramework/GameModeBase.h"
#include "Items/FortLootPackage.h"
#include "Items/FortLootTablesCert.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLoot, Log, All);

static void AddLoadedTable(TArray<UDataTable*>& Loaded, TAssetPtr<UDataTable>& Table)
{
    if (UDataTable* DataTable = Table.LoadSynchronous())
    {
        // The game data names its tables by soft references only, so nothing kept a loaded table: the next
        // garbage collection purged it and the next roll loaded it again from the pak. The rows a playlist's
        // tables put in AthenaLootTierData_Client and AthenaLootPackages_Client (AFortGameModeAthena::
        // ApplyPlaylistDataTables) went with it, and an LTM's chests gave the default loot from then on (#218).
        if (!DataTable->IsRooted())
        {
            DataTable->AddToRoot();
        }
        Loaded.Add(DataTable);
    }
}

static TArray<UDataTable*> LoadTables(TArray<TAssetPtr<UDataTable>>& Tables)
{
    TArray<UDataTable*> Loaded;
    for (int32_t Index = 0; Index < Tables.Num(); ++Index)
    {
        AddLoadedTable(Loaded, SoftElementAt(Tables, Index));
    }
    return Loaded;
}

// 13.00's tables, each for the game modes whose tags match its query (0x291B390, which the PvE game mode's getters
// 0x2922170 and 0x2921F50 call with the game mode's own tags). Reached with no game mode to ask, so with no tags: the
// tables of every theater but the Phoenix ones, whose own query asks for a Stat.Theater.Phoenix tag.
static TArray<UDataTable*> LoadTables(TStructArray<FTagRestrictedTable>& Tables)
{
    TArray<UDataTable*> Loaded;
    for (int32_t Index = 0; Index < Tables.Num(); ++Index)
    {
        const FGameplayTagQuery& TagQuery = Tables[Index].TagQuery;
        if (TagQuery.IsEmpty() || UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(FGameplayTagContainer(), TagQuery))
        {
            AddLoadedTable(Loaded, Tables[Index].SoftTablePtr);
        }
    }
    return Loaded;
}

// From 5.21 the loot rolls take their tables from the server world's game mode (AFortGameMode::GetLootTierDataTables
// and GetLootPackageDataTables), whose Battle Royale override gives the match's playlist's own: 5.21's
// ApplyPlaylistDataTables no longer copies them over the default ones. Read from the game data, every playlist's
// chests, floor loot, supply drops, llamas and vending machines rolled the default tables: Playground's Spike supply
// drops (AthenaSupplyDrop_Squad, Loot_AthenaBlingDrop_Squad, weight 0 there and 1 in Playground's) opened onto
// nothing (#414). Null before 5.21, with no game mode yet (a level's loading), or outside the server's world.
static AFortGameMode* LootTablesGameMode()
{
    if (!AFortGameMode::HasLootDataTables() || !Natives::GWorld)
    {
        return nullptr;
    }
    UWorld* World = GWorld;
    return World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
}

// 10.10 (CL-7955722) moves the default tables to UGameDataBR (LootTierDataTablesBR, LootPackageDataTablesBR) and
// UGameDataSTW (...STW); a server hosts one sub game. False before 10.10.
static bool LoadSplitDefaultTables(TArray<UDataTable*>& OutTables, bool bPackages)
{
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    if (Configuration::Get().IsBattleRoyale())
    {
        UGameDataBR* GameDataBR = AssetManager.GetGameDataBR();
        if (!GameDataBR)
        {
            return false;
        }
        OutTables = LoadTables(bPackages ? GameDataBR->GetMember_LootPackageDataTablesBR() : GameDataBR->GetMember_LootTierDataTablesBR());
        return true;
    }
    UGameDataSTW* GameDataSTW = AssetManager.GetGameDataSTW();
    if (!GameDataSTW)
    {
        return false;
    }
    if (UGameDataSTW::HasTagRestrictedLootTables())
    {
        OutTables = LoadTables(bPackages ? GameDataSTW->GetTagRestrictedLootPackageDataTables() : GameDataSTW->GetTagRestrictedLootTierDataTables());
        return true;
    }
    OutTables = LoadTables(bPackages ? GameDataSTW->GetMember_LootPackageDataTablesSTW() : GameDataSTW->GetMember_LootTierDataTablesSTW());
    return true;
}

// The tables the game mode gave, kept loaded as LoadTables keeps the game data's (a playlist's are soft references too).
static TArray<UDataTable*> KeepLoaded(const TArray<UDataTable*>& Tables)
{
    TArray<UDataTable*> Loaded;
    for (int32_t Index = 0; Index < Tables.Num(); ++Index)
    {
        if (UDataTable* DataTable = Tables[Index])
        {
            if (!DataTable->IsRooted())
            {
                DataTable->AddToRoot();
            }
            Loaded.Add(DataTable);
        }
    }
    return Loaded;
}

TArray<UDataTable*> UFortGameData::GetLootTierDataTables()
{
    FortLootTablesCert::CreateMissingTables(this);
    if (AFortGameMode* GameMode = LootTablesGameMode())
    {
        TArray<UDataTable*> Tables;
        GameMode->GetLootTierDataTables(Tables);
        if (Tables.Num() > 0)
        {
            return KeepLoaded(Tables);
        }
    }
    if (TArray<UDataTable*> Tables; LoadSplitDefaultTables(Tables, false))
    {
        return Tables;
    }
    return LoadTables(LootTierDataTables);
}

TArray<UDataTable*> UFortGameData::GetLootPackageDataTables()
{
    FortLootTablesCert::CreateMissingTables(this);
    if (AFortGameMode* GameMode = LootTablesGameMode())
    {
        TArray<UDataTable*> Tables;
        GameMode->GetLootPackageDataTables(Tables);
        if (Tables.Num() > 0)
        {
            return KeepLoaded(Tables);
        }
    }
    if (TArray<UDataTable*> Tables; LoadSplitDefaultTables(Tables, true))
    {
        return Tables;
    }
    return LoadTables(LootPackageDataTables);
}

bool UFortGameData::HasLootTierDataTables()
{
    return GetLootTierDataTables().Num() > 0;
}

bool UFortGameData::HasLootPackageDataTables()
{
    return GetLootPackageDataTables().Num() > 0;
}

UDataTable* UFortGameData::GetLootQuotaData()
{
    FortLootTablesCert::CreateMissingTables(this);
    // The PC cook empties LootQuotaData's reference on every build from 1.10 on, so a server-assets pak that carries the
    // server's table (Core-ServerAssets' list) is only found by its path. Tried once, after the Cert fallback, which
    // stands down when the game data already has a quota table.
    static bool bTriedServerAssets = false;
    if (!GetLootQuotaDataMember() && !bTriedServerAssets)
    {
        bTriedServerAssets = true;
        if (UDataTable* Table = LoadObject<UDataTable>(nullptr, L"/Game/Items/Datatables/LootQuotaData.LootQuotaData"))
        {
            Table->AddToRoot();
            SetLootQuotaDataMember(Table);
            UE_LOG(LogFortLoot, Log, TEXT("Loot quotas: the server's LootQuotaData from the installed server assets (%d rows)"), Table->GetRowMap().Num());
        }
    }
    return GetLootQuotaDataMember();
}

UDataTable* UFortGameData::GetLootQuotaDataMember() const
{
    if (Member_LootQuotaDataPath.IsAvailable())
    {
        return Reflection::AccessMember<TAssetPtr<UDataTable>>(this, Member_LootQuotaDataPath).LoadSynchronous();
    }
    return Member_LootQuotaData.IsAvailable() ? static_cast<UDataTable*>(LootQuotaData) : nullptr;
}

void UFortGameData::SetLootQuotaDataMember(UDataTable* Table)
{
    if (Member_LootQuotaDataPath.IsAvailable())
    {
        Reflection::AccessMember<TAssetPtr<UDataTable>>(this, Member_LootQuotaDataPath).SetPath(Table ? Table->GetPathName() : FString());
        return;
    }
    LootQuotaData = Table;
}

UCurveVector* UFortGameData::GetPickupSplineCurve() const
{
    if (Member_PickupSplineCurvePath.IsAvailable())
    {
        return Reflection::AccessMember<TAssetPtr<UCurveVector>>(this, Member_PickupSplineCurvePath).LoadSynchronous();
    }
    return Member_PickupSplineCurve.IsAvailable() ? static_cast<UCurveVector*>(PickupSplineCurve) : nullptr;
}

UFortWorldItemDefinition* UFortGameData::GetItemDefinitionMember(Reflection::FMemberInfo& SoftMember, Reflection::FMemberInfo& ObjectMember) const
{
    if (SoftMember.IsAvailable())
    {
        return Reflection::AccessMember<TAssetPtr<UFortWorldItemDefinition>>(this, SoftMember).LoadSynchronous();
    }
    return ObjectMember.IsAvailable() ? Reflection::AccessMember<UFortWorldItemDefinition*>(this, ObjectMember) : nullptr;
}

FFortLootTierData* UFortGameData::FindLootTierDataRow(FName LootTierKey, const wchar_t* ContextString)
{
    for (UDataTable* Table : GetLootTierDataTables())
    {
        if (FFortLootTierData* Row = Table->FindRow<FFortLootTierData>(LootTierKey, ContextString, false))
        {
            return Row;
        }
    }

    UE_LOG(LogFortLoot, Warning, TEXT("UFortGameData::FindLootTierDataRow : TierGroupName %s with context %s not found!"), *LootTierKey.ToString(), ContextString);
    return nullptr;
}

UClass* UFortGameData::GetSharedMissionListsClass() const
{
    if (Member_SharedMissionListsClassPath.IsAvailable())
    {
        return Reflection::AccessMember<TAssetSubclassOf<UObject>>(this, Member_SharedMissionListsClassPath).LoadSynchronous();
    }
    return Member_SharedMissionListsClass.IsAvailable() ? static_cast<UClass*>(SharedMissionListsClass) : nullptr;
}
