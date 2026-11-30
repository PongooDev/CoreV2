#pragma once

#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AFortAIDirector;
class UDataTable;
class UFortAbilitySet;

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
};
