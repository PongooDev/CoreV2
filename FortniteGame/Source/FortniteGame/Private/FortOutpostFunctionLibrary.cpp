#include "pch.h"
#include "FortOutpostFunctionLibrary.h"
#include "Player/FortPlayerControllerOutpost.h"
#include "Abilities/FortHomebaseSet.h"
#include "AbilitySystemComponent.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Online/FortMcpProfileWorld.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

int32_t UFortOutpostFunctionLibrary::GetStorageVaultCapacity(AFortPlayerControllerOutpost* Player)
{
    if (FindStaticFunction_GetStorageVaultCapacity())
    {
        Reflection::FParams Params(StaticFunction_GetStorageVaultCapacity());
        Params.Set(L"Player", Player);
        return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
    }

    UFortRegisteredPlayerInfo* PlayerInfo = Player ? static_cast<UFortRegisteredPlayerInfo*>(Player->MyPlayerInfo) : nullptr;
    UAbilitySystemComponent* AbilitySystemComponent = PlayerInfo ? PlayerInfo->GetAbilitySystemComponent() : nullptr;
    UFortHomebaseSet* HomebaseSet = AbilitySystemComponent ? const_cast<UFortHomebaseSet*>(AbilitySystemComponent->GetSet<UFortHomebaseSet>()) : nullptr;
    if (!HomebaseSet)
    {
        return 0;
    }
    FFortGameplayAttributeData& StorageInventorySizeBonus = HomebaseSet->StorageInventorySizeBonus;
    return static_cast<int32_t>(StorageInventorySizeBonus.GetCurrentValue());
}

int32_t UFortOutpostFunctionLibrary::GetStorageVaultNumItems(AFortPlayerControllerOutpost* Player)
{
    if (FindStaticFunction_GetStorageVaultNumItems())
    {
        Reflection::FParams Params(StaticFunction_GetStorageVaultNumItems());
        Params.Set(L"Player", Player);
        return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : -1;
    }

    AFortInventory* OutpostInventory = Player ? Player->OutpostInventory : nullptr;
    if (!OutpostInventory)
    {
        return -1;
    }
    FFortItemList& ItemList = OutpostInventory->Inventory;
    TArray<UFortWorldItem*>& ItemInstances = ItemList.ItemInstances;
    return ItemInstances.Num();
}

bool UFortOutpostFunctionLibrary::HasFabricator()
{
    return FindStaticFunction_FabricatorCanDisintegrateItem() && FindStaticFunction_GetGooRequiredToFabricateItem() && FindStaticFunction_GetFabricatorStoredGooAmount() && FindStaticFunction_GetFabricatorRecipes();
}

int32_t UFortOutpostFunctionLibrary::FabricatorCanDisintegrateItem(AFortPlayerControllerOutpost* FortPC, UFortWorldItem* Item, int32_t Count)
{
    Reflection::FParams Params(StaticFunction_FabricatorCanDisintegrateItem());
    Params.Set(L"FortPC", FortPC);
    Params.Set(L"Item", Item);
    Params.Set(L"Count", Count);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

int32_t UFortOutpostFunctionLibrary::GetGooRequiredToFabricateItem(const UFortWorldItem* Item)
{
    Reflection::FParams Params(StaticFunction_GetGooRequiredToFabricateItem());
    Params.Set(L"Item", Item);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

int32_t UFortOutpostFunctionLibrary::GetFabricatorStoredGooAmount(AFortPlayerControllerOutpost* FortPC)
{
    Reflection::FParams Params(StaticFunction_GetFabricatorStoredGooAmount());
    Params.Set(L"FortPC", FortPC);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

TArray<UFortItem*> UFortOutpostFunctionLibrary::GetFabricatorRecipes(AFortPlayerControllerOutpost* FortPC)
{
    Reflection::FParams Params(StaticFunction_GetFabricatorRecipes(), true);
    Params.Set(L"FortPC", FortPC);
    Params.Set(L"InventoryFilter", EFortInventoryFilter::GetMax_None());
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<TArray<UFortItem*>>(L"ReturnValue") : TArray<UFortItem*>();
}

UObject* UFortOutpostFunctionLibrary::GetOutpostBuildingItemDefinition(UObject* WorldContextObject, EOutpostBuildings Building)
{
    Reflection::FParams Params(StaticFunction_GetOutpostBuildingItemDefinition());
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"Building", Building);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UObject*>(L"ReturnValue") : nullptr;
}
