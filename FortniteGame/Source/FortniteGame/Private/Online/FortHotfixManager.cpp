#include "pch.h"
#include "Online/FortHotfixManager.h"
#include "FortContentEncryptionManager.h"
#include "Containers/UnrealString.h"
#include "Engine/DataTable.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortLootPackage.h"
#include "Log.h"
#include "Misc/Base64.h"
#include "Misc/CString.h"
#include "Natives.h"
#include "Packed.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "Templates/UnrealTemplate.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogHotfixManager, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogHotfixManager)

// A dedicated server never runs the client's login step that downloads the keychain (QueryKeychain ->
// FMcpKeychainHelper::Refresh -> OnNewDataEncryptionKeyAdded -> MergeInKeyChain), so its keys for the encrypted cosmetic
// paks come from its Game hotfix instead. After a hotfix, UFortHotfixManager's handler (8.00 0x12BB020) reads the game ini's
// [HotfixedEncryptionKeys] Keys ("<guid>,<base64 key>"), hashes the keychain it built and merges it, then reloads the
// NetDrivers' DDoS settings. The client exe keeps the reading and parsing but not the step that puts each key in the
// keychain (5.21, 8.00 and 8.20 all go straight from FBase64::Decode to freeing the key), so a server merged an empty
// keychain and never mounted pakchunk1000+ (PongooDev/CoreV2#547). The redirect restores that step where the game hashes.

// 5.21 (CL-4288479): the first build whose cosmetics ship in keychain-encrypted paks.
static constexpr uint32_t FirstKeychainChangelist = 4288479;
static constexpr int32_t AESKeySize = 32;

// "<guid>,<base64 key>", optionally as "(<guid>,<base64 key>)", the way the handler splits and trims it.
static bool ParseHotfixedKey(const FString& Entry, FGuid& OutGuid, TArray<uint8_t>& OutBytes)
{
    FString GuidString;
    FString KeyString;
    if (!Entry.Split(L",", &GuidString, &KeyString))
    {
        return false;
    }
    GuidString.RemoveFromStart(L"(");
    KeyString.RemoveFromEnd(L")");
    GuidString = GuidString.TrimStartAndEnd();
    KeyString = KeyString.TrimStartAndEnd();
    return FGuid::Parse(GuidString, OutGuid) && FBase64::GetDecodedDataSize(KeyString) == AESKeySize && FBase64::Decode(KeyString, OutBytes);
}

// FortniteGame.FortKeyChain's reflected size tells the two layouts apart (0x18 array, 0x58 map).
static bool KeyChainHoldsArray()
{
    static const bool bArray = []
    {
        UObject* Found = StaticFindObject(nullptr, nullptr, L"/Script/FortniteGame.FortKeyChain", false);
        const bool bStruct = Found && Found->GetClass()->HasAnyCastFlag(CASTCLASS_UScriptStruct);
        return !bStruct || static_cast<UStruct*>(Found)->GetPropertiesSize() == sizeof(FFortKeyChain);
    }();
    return bArray;
}

#if WITH_SERVER_CODE
// The loot weights of an event whose build's table nobody could read (10.31's and 10.40's Batman items, PongooDev/CoreV2#1209).
// Epic's hotfix names a row ("+DataTable=<table>;RowUpdate;<row>;Weight;<value>", UOnlineHotfixManager::HotfixRowUpdate, 10.40
// 0x8F41E0), and the rows' numbers differ between builds, so a guessed one is refused ("The data table row %s was not found.")
// or raises another item. Core-Backend sends [HotfixedLootWeights] Weights=<table>;<loot package>;<item>;<weight> instead, and the
// row is found by its item in the build's own table. <item> is part of the item definition's name, without underscores.
// It runs with the keys, after the hotfix and before the match's floor loot is rolled. A playlist with loot tables of its own keeps
// them, as with a RowUpdate of the default table.
static void ApplyHotfixedLootWeights()
{
    TArray<FString> Entries;
    Natives::FConfigCacheIni_GetArray(*Natives::GConfig, L"HotfixedLootWeights", L"Weights", Entries, *Natives::GGameIni);
    for (const FString& Entry : Entries)
    {
        FString TablePath, PackageName, ItemName, Weight, Rest, Tail;
        if (!Entry.Split(L";", &TablePath, &Rest) || !Rest.Split(L";", &PackageName, &Tail) || !Tail.Split(L";", &ItemName, &Weight) || ItemName.IsEmpty())
        {
            UE_LOG(LogHotfixManager, Warning, TEXT("Hotfixed loot weights: \"%s\" isn't \"<table>;<loot package>;<item>;<weight>\", skipped"), *Entry);
            continue;
        }
        UDataTable* const Table = LoadObject<UDataTable>(nullptr, *TablePath);
        UScriptStruct* const RowStruct = Table ? static_cast<UScriptStruct*>(Table->RowStruct) : nullptr;
        if (!RowStruct || !RowStruct->IsChildOf(FFortLootPackageData::StaticStruct()))
        {
            UE_LOG(LogHotfixManager, Warning, TEXT("Hotfixed loot weights: %s isn't a loot package table of this build"), *TablePath);
            continue;
        }
        // The new weights stay only while the table does (the engine keeps the tables it patched loaded too).
        if (!Table->IsRooted())
        {
            Table->AddToRoot();
        }
        const FName Package(*PackageName);
        const float NewWeight = FCString::Atof(*Weight);
        int32_t PackageRows = 0;
        int32_t Changed = 0;
        FString OtherRows;
        for (auto& Pair : Table->GetRowMap())
        {
            FFortLootPackageData* const Row = reinterpret_cast<FFortLootPackageData*>(Pair.Value);
            const bool bInPackage = static_cast<FName>(Row->LootPackageID) == Package;
            PackageRows += bInPackage ? 1 : 0;
            const FString ItemPath = Row->ItemDefinition.ToStringReference().ToString();
            FString AssetName;
            if (!ItemPath.Split(L".", nullptr, &AssetName, ESearchCase::IgnoreCase, ESearchDir::FromEnd) || !AssetName.Replace(L"_", L"").Contains(ItemName))
            {
                continue;
            }
            if (!bInPackage)
            {
                OtherRows += OtherRows.IsEmpty() ? L"" : L", ";
                OtherRows += Pair.Key.ToString();
                continue;
            }
            const float OldWeight = Row->Weight;
            Row->Weight = NewWeight;
            ++Changed;
            UE_LOG(LogHotfixManager, Log, TEXT("Hotfixed loot weights: %s (%s) from %.3f to %.3f"), *Pair.Key.ToString(), *AssetName, OldWeight, NewWeight);
        }
        if (Changed == 0)
        {
            UE_LOG(LogHotfixManager, Warning, TEXT("Hotfixed loot weights: none of %s's %d rows gives %s; the table's other rows that do: %s"), *PackageName, PackageRows, *ItemName,
                OtherRows.IsEmpty() ? L"none" : *OtherRows);
        }
    }
}
#endif

void UFortHotfixManager::Hook()
{
#if WITH_SERVER_CODE
    if (Packed::Changelist() < FirstKeychainChangelist || !Finder::ResolveHotfixedEncryptionKeys())
    {
        return;
    }
    Hooks::RedirectCall(L"UFortHotfixManager [HotfixedEncryptionKeys] keychain", Sites::FortHotfixManagerKeyChainHashCall, reinterpret_cast<void*>(&UpdateKeyChainHashHK));
#endif
}

void UFortHotfixManager::UpdateKeyChainHashHK(void* KeyChain)
{
#if WITH_SERVER_CODE
    TArray<FString> Entries;
    Natives::FConfigCacheIni_GetArray(*Natives::GConfig, L"HotfixedEncryptionKeys", L"Keys", Entries, *Natives::GGameIni);
    int32_t Added = 0;
    for (const FString& Entry : Entries)
    {
        FGuid Guid;
        TArray<uint8_t> Bytes;
        if (!ParseHotfixedKey(Entry, Guid, Bytes))
        {
            UE_LOG(LogHotfixManager, Warning, TEXT("Hotfixed encryption keys: an entry isn't \"<guid>,<base64 key>\", skipped"));
            continue;
        }
        if (KeyChainHoldsArray())
        {
            TArray<FFortEncryptionKey>& Keys = static_cast<FFortKeyChain*>(KeyChain)->Keys;
            FFortEncryptionKey& NewKey = Keys[Keys.Emplace()];
            NewKey.Guid = Guid;
            NewKey.Bytes = MoveTemp(Bytes);
        }
        else
        {
            static_cast<FFortKeyChainByGuid*>(KeyChain)->Keys.Add(Guid, FFortEncryptionKeyBytes{ MoveTemp(Bytes) });
        }
        ++Added;
    }
    if (Entries.Num() > 0)
    {
        UE_LOG(LogHotfixManager, Log, TEXT("Hotfixed encryption keys: %d of %d added to the keychain"), Added, Entries.Num());
    }
    ApplyHotfixedLootWeights();
#endif
    Natives::FFortKeyChain_UpdateHash(KeyChain);
}
