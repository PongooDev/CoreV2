#include "pch.h"
#include "FortAssetManager.h"
#include "Engine/Engine.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogAssetManager, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAssetManager)

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

UFortAssetManager& UFortAssetManager::Get()
{
    UFortAssetManager* Singleton = Cast<UFortAssetManager>(GEngine->AssetManager);
    if (!Singleton)
    {
        UE_LOG(LogFort, Fatal, TEXT("Invalid Engine class used, must be FortEngine or FortUnrealEdEngine"));
    }
    return *Singleton;
}

// 10.10's getters (Natives::UFortAssetManager_GetGameData...), looked for once the split game data is reflected.
static bool HasGameDataGetters(ptrdiff_t CommonOffset, ptrdiff_t CosmeticsOffset, ptrdiff_t BROffset, ptrdiff_t STWOffset)
{
    static const bool bHas = Finder::ResolveFortAssetManagerGameDataLive(CommonOffset, CosmeticsOffset, BROffset, STWOffset);
    return bHas;
}

UFortGameData* UFortAssetManager::GetGameData()
{
    if (!Member_GameDataCommon.IsAvailable())
    {
        return GameData;
    }
    return HasSplitGameDataGetters() ? Natives::UFortAssetManager_GetGameData(this) : GameDataCommon;
}

UGameDataCosmetics* UFortAssetManager::GetGameDataCosmetics()
{
    if (!Member_GameDataCosmetics.IsAvailable())
    {
        return nullptr;
    }
    return HasSplitGameDataGetters() ? Natives::UFortAssetManager_GetGameDataCosmetics(this) : GameDataCosmetics;
}

UGameDataBR* UFortAssetManager::GetGameDataBR()
{
    if (!Member_GameDataBR.IsAvailable())
    {
        return nullptr;
    }
    return HasSplitGameDataGetters() ? Natives::UFortAssetManager_GetGameDataBR(this) : GameDataBR;
}

UGameDataSTW* UFortAssetManager::GetGameDataSTW()
{
    if (!Member_GameDataSTW.IsAvailable())
    {
        return nullptr;
    }
    return HasSplitGameDataGetters() ? Natives::UFortAssetManager_GetGameDataSTW(this) : GameDataSTW;
}

bool UFortAssetManager::HasSplitGameDataGetters()
{
    return Member_GameDataCommon.IsAvailable() && Member_GameDataCosmetics.IsAvailable() && Member_GameDataBR.IsAvailable() && Member_GameDataSTW.IsAvailable()
        && HasGameDataGetters(Member_GameDataCommon.GetOffsetChecked(), Member_GameDataCosmetics.GetOffsetChecked(), Member_GameDataBR.GetOffsetChecked(), Member_GameDataSTW.GetOffsetChecked());
}

void UFortAssetManager::ChangeGameFeatureState(uint8_t Feature, uint8_t TargetState, bool bUpdateFeature)
{
    Natives::UFortAssetManager_ChangeGameFeatureState(this, Feature, TargetState, bUpdateFeature);
}

void UFortAssetManager::StartInitialLoading()
{
    StartInitialLoadingOG(this);

#if WITH_SERVER_CODE
    const uint8_t DedicatedServer = EFortGameFeature::GetDedicatedServer();
    const uint8_t Loaded = EFortGameFeatureState::GetLoaded();
    ChangeGameFeatureState(DedicatedServer, Loaded, true);
    UE_LOG(LogAssetManager, Log, TEXT("UFortAssetManager::StartInitialLoading: the DedicatedServer feature (%u) is %s (%u)"), DedicatedServer, *EFortGameFeatureState{ Loaded }.ToString(), Loaded);
#endif
}

void UFortAssetManager::StartInitialLoadingHK(UFortAssetManager* This)
{
    bStartedInitialLoading = true;
    This->StartInitialLoading();
}

void UFortAssetManager::FinishInitialLoading()
{
#if WITH_SERVER_CODE
    // StartInitialLoading has the DedicatedServer feature Loaded at once, which makes the phase GameStartupFinished: the
    // build's would return without the engine's part, and the initial scan would never end.
    constexpr uint8_t GameStartupFinished = 4;
    if (reinterpret_cast<const uint8_t*>(this)[StartupPhaseOffset] == GameStartupFinished)
    {
        FinishInitialLoadingSuper(this);
        UE_LOG(LogAssetManager, Log, TEXT("UFortAssetManager::FinishInitialLoading: the initial asset scan is completed on this server"));
        return;
    }
#endif
    FinishInitialLoadingOG(this);
}

void UFortAssetManager::FinishInitialLoadingHK(UFortAssetManager* This)
{
    This->FinishInitialLoading();
}

void UFortAssetManager::StartInitialLoadingMissed()
{
#if WITH_SERVER_CODE
    // Only where the swap went in (8.30+, the game features' finder resolved) and UEngine::Init ran the client's
    // StartInitialLoading before it did.
    if (!StartInitialLoadingOG || bStartedInitialLoading)
    {
        return;
    }
    UFortAssetManager* const AssetManager = GEngine ? Cast<UFortAssetManager>(GEngine->AssetManager) : nullptr;
    if (!AssetManager)
    {
        UE_LOG(LogAssetManager, Error, TEXT("UFortAssetManager: no asset manager, so the DedicatedServer feature can't be readied"));
        return;
    }
    bStartedInitialLoading = true;
    const uint8_t DedicatedServer = EFortGameFeature::GetDedicatedServer();
    const uint8_t Loaded = EFortGameFeatureState::GetLoaded();
    AssetManager->ChangeGameFeatureState(DedicatedServer, Loaded, true);
    UE_LOG(LogAssetManager, Log, TEXT("UFortAssetManager: StartInitialLoading ran before Core's swap; the DedicatedServer feature (%u) is %s (%u) before UEngine::Start"), DedicatedServer, *EFortGameFeatureState{ Loaded }.ToString(), Loaded);
#endif
}

void UFortAssetManager::InitializeItemMaps()
{
#if WITH_SERVER_CODE
    if (!Finder::ResolveFortAssetManagerItemMapsLive())
    {
        return;
    }
    UFortAssetManager& Manager = Get();
    // A TMap's elements less its free ones: its sparse array's Num and NumFreeIndices.
    const auto Num = [&Manager](ptrdiff_t Map)
    {
        const uint8_t* const Data = reinterpret_cast<const uint8_t*>(&Manager) + Map;
        return Map ? *reinterpret_cast<const int32_t*>(Data + 0x8) - *reinterpret_cast<const int32_t*>(Data + 0x34) : -1;
    };
    // A map that has entries was filled at the build's own moment and stays as it is, as does one that can't be read.
    const int32_t Schematics = Num(Natives::UFortAssetManager_ItemToSchematicMap);
    const int32_t Parents = Num(Natives::UFortAssetManager_ItemToConversionParentItemMap);
    if (Schematics == 0)
    {
        Natives::UFortAssetManager_InitializeItemToSchematicMaps(&Manager);
    }
    if (Parents == 0)
    {
        Natives::UFortAssetManager_InitializeItemToParentItemMaps(&Manager);
    }
    UE_LOG(LogAssetManager, Log, TEXT("UFortAssetManager: item to schematic map %d -> %d, item to parent item map %d -> %d"), Schematics,
        Num(Natives::UFortAssetManager_ItemToSchematicMap), Parents, Num(Natives::UFortAssetManager_ItemToConversionParentItemMap));
#endif
}

void UFortAssetManager::Hook()
{
    // 8.30 on (the game features came with it); the class's own StartInitialLoading slot, before UEngine::Init runs it.
    // 1.1-1.9 boot Core before the engine has made any object, and StaticFindObject faults there (#615); those builds
    // have no game features.
    if (!UObjectInitialized())
    {
        return;
    }
    if (!FindObject<UEnum>(nullptr, L"/Script/FortniteGame.EFortGameFeature") || !Finder::ResolveFortAssetManagerGameFeatures())
    {
        return;
    }
    UObject* Default = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Natives::UFortAssetManager_StartInitialLoadingIndex;
    if (!VTable || Index < 0)
    {
        return;
    }
    StartInitialLoadingOG = reinterpret_cast<decltype(StartInitialLoadingOG)>(VTable[Index]);
    Hooks::SwapVTable(L"UFortAssetManager::StartInitialLoading", VTable, Index, reinterpret_cast<void*>(&StartInitialLoadingHK));

    // 16.00 (CL-15685441) on, where crafting's formulas come from a data registry. 15.50 (0x286ED10) stops at the same check,
    // but nothing seen there waits for the scan, so older builds stay as they are.
    if (!Finder::HasColdPieces())
    {
        return;
    }
    // FinishInitialLoading is the next slot (0x12869C0): cmp byte ptr [rcx+7A5h], 3 (GameStartupLoading), then Super's (0x12857C8).
    UClass* const SuperClass = FindObject<UClass>(nullptr, L"/Script/Engine.AssetManager");
    UObject* const SuperDefault = SuperClass ? SuperClass->GetDefaultObject(false) : nullptr;
    const uint8_t* const Code = static_cast<const uint8_t*>(VTable[Index + 1]);
    for (int32_t Byte = 0; Byte < 0x30 && StartupPhaseOffset < 0; ++Byte)
    {
        if (Code[Byte] == 0x80 && Code[Byte + 1] == 0xB9 && Code[Byte + 6] == 3)
        {
            StartupPhaseOffset = *reinterpret_cast<const int32_t*>(Code + Byte + 2);
        }
    }
    if (!SuperDefault || StartupPhaseOffset < 0)
    {
        UE_LOG(LogAssetManager, Error, TEXT("Finder: UFortAssetManager::FinishInitialLoading isn't as expected (slot 0x%X): the initial asset scan never ends, so the data registries stay empty (no crafting)"), Index + 1);
        return;
    }
    FinishInitialLoadingOG = reinterpret_cast<decltype(FinishInitialLoadingOG)>(VTable[Index + 1]);
    FinishInitialLoadingSuper = reinterpret_cast<decltype(FinishInitialLoadingSuper)>((*reinterpret_cast<void***>(SuperDefault))[Index + 1]);
    Hooks::SwapVTable(L"UFortAssetManager::FinishInitialLoading", VTable, Index + 1, reinterpret_cast<void*>(&FinishInitialLoadingHK));
}
