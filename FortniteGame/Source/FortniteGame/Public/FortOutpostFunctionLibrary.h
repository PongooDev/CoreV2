#pragma once

#include "Containers/Array.h"
#include "UObject/Object.h"

class AFortPlayerControllerOutpost;
class UFortItem;
class UFortWorldItem;

class EOutpostBuildings
{
    DefineUnrealEnum(EOutpostBuildings, FortniteGame)
    DefineUEnumValue(StormShield)
    DefineUEnumValue(CraftingTable)
    DefineUEnumValue(Fabricator)
    DefineUEnumValue(HarvestingOptimizer)
    DefineUEnumValue(StorageVault)
    DefineUEnumValue(POST)
};

class UFortOutpostFunctionLibrary : public UObject
{
    DefineUnrealClass(UFortOutpostFunctionLibrary, FortniteGame)
    DefineUFunction(GetStorageVaultCapacity)
    DefineUFunction(GetStorageVaultNumItems)
    DefineUFunction(FabricatorCanDisintegrateItem)
    DefineUFunction(GetGooRequiredToFabricateItem)
    DefineUFunction(GetFabricatorStoredGooAmount)
    DefineUFunction(GetFabricatorRecipes)
    DefineUFunction(GetOutpostBuildingItemDefinition)

public:
    // 2.4.2 dropped the storage vault's and the fabricator's Blueprint functions from this library (#223). The storage
    // vault ones are restored as 2.4 has them: the capacity is the account's StorageInventorySizeBonus (0x7E7BD0), the
    // item count the outpost inventory's (0x7E7D80).
    static int32_t GetStorageVaultCapacity(AFortPlayerControllerOutpost* Player);
    static int32_t GetStorageVaultNumItems(AFortPlayerControllerOutpost* Player);

    // The fabricator left the game with them; its RPCs then do nothing.
    static bool HasFabricator();
    static int32_t FabricatorCanDisintegrateItem(AFortPlayerControllerOutpost* FortPC, UFortWorldItem* Item, int32_t Count);
    static int32_t GetGooRequiredToFabricateItem(const UFortWorldItem* Item);
    static int32_t GetFabricatorStoredGooAmount(AFortPlayerControllerOutpost* FortPC);
    static TArray<UFortItem*> GetFabricatorRecipes(AFortPlayerControllerOutpost* FortPC);
    static UObject* GetOutpostBuildingItemDefinition(UObject* WorldContextObject, EOutpostBuildings Building);
};
