#pragma once

#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class UCustomCharacterPart;
class UGameplayAbility;

// 10.10 (CL-7955722) splits UFortGameData: the cosmetics' part is UGameDataCosmetics
// (UFortAssetManager::GetGameDataCosmetics), whose members keep their UFortGameData names.
class UGameDataCosmetics : public UObject
{
    DefineUnrealClass(UGameDataCosmetics, FortniteGame)

public:
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, EmoteGameplayAbility)
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, SprayGameplayAbility)
    DefineUProperty(TAssetPtr<UCustomCharacterPart>, DefaultBackpackCharacterPart)
};
