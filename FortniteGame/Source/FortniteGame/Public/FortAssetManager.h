#pragma once

#include "Engine/AssetManager.h"

class UFortGameData;
class UGameDataBR;
class UGameDataCosmetics;
class UGameDataSTW;

// 8.30 (CL-5793395): the parts of the game (EFortGameFeature) the asset manager has ready.
class EFortGameFeature
{
    DefineUnrealEnum(EFortGameFeature, FortniteGame)
    DefineUEnumValue(DedicatedServer)
    DefineUEnumValue(Frontend)
};

class EFortGameFeatureState
{
    DefineUnrealEnum(EFortGameFeatureState, FortniteGame)
    DefineUEnumValue(Loaded)
};

class UFortAssetManager : public UAssetManager
{
    DefineUnrealClass(UFortAssetManager, FortniteGame)

public:
    DefineUProperty(UFortGameData*, GameData)
    // 10.10 (CL-7955722) splits the game data in four, each loaded the first time its getter asks for it.
    DefineUProperty(UFortGameData*, GameDataCommon)
    DefineUProperty(UGameDataCosmetics*, GameDataCosmetics)
    DefineUProperty(UGameDataBR*, GameDataBR)
    DefineUProperty(UGameDataSTW*, GameDataSTW)

    static UFortAssetManager& Get();
    UFortGameData* GetGameData();
    // Null before 10.10, whose UFortGameData still holds these parts.
    UGameDataCosmetics* GetGameDataCosmetics();
    UGameDataBR* GetGameDataBR();
    UGameDataSTW* GetGameDataSTW();

    // 8.30: UFortGameInstance::StartGameInstance (0x121B470) moves a dedicated server to the DedicatedServer feature,
    // which its check (0x11F8640) refuses until the asset manager has that feature available. The client build's
    // StartInitialLoading (0x11A4B30) readies only the Frontend (its server branch is compiled out), so the server
    // never browsed to its map: Core's StartInitialLoading readies DedicatedServer on the server.
    void StartInitialLoading();
    // The end of UEngine::Init: UAssetManager's ends the initial asset scan (PostInitialAssetScan broadcasts
    // OnCompletedInitialScan), which the data registries wait for. The build's own goes on only in the GameStartupLoading
    // phase, and its server branch is compiled out.
    void FinishInitialLoading();
    // The build's setter of a feature's state in FeatureInfos (8.30 0x11871F0, 21.40 0x149CC6320), which broadcasts it.
    // bUpdateFeature: the features that wait for it are updated too.
    void ChangeGameFeatureState(uint8_t Feature, uint8_t TargetState, bool bUpdateFeature);
    // The part of PreloadSubgameStartupAssets that 21.40 (0x149CEB900, from ChangeGameSubMode) has and 13.20 lacks: the item
    // to schematic and item to parent item maps filled again once the sub game's items are in.
    static void InitializeItemMaps();
    static void Hook();
    // A packed server whose Core started after the engine was created (#991: 8.50 on a slow PC): UEngine::Init ran the
    // client's StartInitialLoading before Hook's swap, so the DedicatedServer feature is readied before UEngine::Start
    // (Packed::RunBeforeEngineStart's callback), where UFortGameInstance::StartGameInstance moves to it.
    static void StartInitialLoadingMissed();

private:
    static bool HasSplitGameDataGetters();
    static inline void (*StartInitialLoadingOG)(UFortAssetManager* This) = nullptr;
    static void StartInitialLoadingHK(UFortAssetManager* This);
    static inline void (*FinishInitialLoadingOG)(UFortAssetManager* This) = nullptr;
    static inline void (*FinishInitialLoadingSuper)(UFortAssetManager* This) = nullptr;
    // StartupPhase (EFortStartupPhase, not reflected), as the build's FinishInitialLoading reads it.
    static inline int32_t StartupPhaseOffset = -1;
    static void FinishInitialLoadingHK(UFortAssetManager* This);
    static inline bool bStartedInitialLoading = false;
};
