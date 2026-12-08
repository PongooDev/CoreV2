#pragma once

#include "Containers/Array.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class UAthenaCharacterItemDefinition;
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
    // The default outfits a player without one is given (12.00: CID_556-563 RebirthDefault, DisplayName "Recruit").
    DefineUProperty(TArray<UAthenaCharacterItemDefinition*>, RandomCharacters)
    static bool HasRandomCharacters() { return StaticClass() && Member_RandomCharacters.IsAvailable(); }
};
