#include "pch.h"
#include "Items/FortCampaignHeroLoadoutItem.h"
#include "Abilities/FortAbilityKit.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Heroes/FortHero.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

UFortHero* UFortCampaignHeroLoadoutItem::GetCommanderHero() const
{
    Reflection::FParams Params(StaticFunction_GetCommanderHero());
    return Params.Call(const_cast<UFortCampaignHeroLoadoutItem*>(this)) ? Params.Take<UFortHero*>(L"ReturnValue") : nullptr;
}

UFortGadgetItemDefinition* UFortCampaignHeroLoadoutItem::GetGadgetDefinitionBySlotIndex(int32_t SlotIndex) const
{
    Reflection::FParams Params(StaticFunction_GetGadgetDefinitionBySlotIndex());
    Params.Set(L"SlotIndex", SlotIndex);
    return Params.Call(const_cast<UFortCampaignHeroLoadoutItem*>(this)) ? Params.Take<UFortGadgetItemDefinition*>(L"ReturnValue") : nullptr;
}

void UFortCampaignHeroLoadoutItem::DetermineHeroLoadoutGadgetsAndItems(TArray<UFortGadgetItemDefinition*>& OutGadgets, TStructArray<FAbilityKitItem>& OutItems) const
{
    if (const UFortHero* Commander = GetCommanderHero())
    {
        Commander->DetermineCommanderGadgetsAndItems(OutGadgets, OutItems);
    }

    const TStructArray<FFilledGadgetSlot>& FilledSlots = Gadgets;
    for (int32_t Index = 0; Index < FilledSlots.Num(); ++Index)
    {
        if (UFortGadgetItemDefinition* Gadget = GetGadgetDefinitionBySlotIndex(FilledSlots[Index].slot_index))
        {
            if (!OutGadgets.Contains(Gadget))
            {
                OutGadgets.Add(Gadget);
                AddGadgetNodeAbilityKitItems(Gadget, OutItems);
            }
        }
    }
}

void UFortCampaignHeroLoadoutItem::AddGadgetNodeAbilityKitItems(const UFortGadgetItemDefinition* Gadget, TStructArray<FAbilityKitItem>& OutItems)
{
    // A slotted gadget's items come from its homebase node's ability kit (6.30+ GetSelectableGadgetItems takes the same
    // kits from the account's node items). Without them the Proximity Mine's ability cost (1 AmmoDataProximityMines) can't
    // be paid, CanActivateAbility fails with Activate.Failed.Cost and the client greys its quickbar slot (#761, 9.41).
    if (!Gadget || !UFortGadgetItemDefinition::HasNodeId() || !UFortHomebaseNodeItemDefinition::HasLevelData() || !FAbilityKitItem::StaticStruct())
    {
        return;
    }
    FString NodeType;
    FString NodeName;
    if (!Gadget->NodeId.Split(TEXT(":"), &NodeType, &NodeName) || NodeName.IsEmpty())
    {
        return;
    }

    UAssetManager* Manager = GEngine ? static_cast<UAssetManager*>(GEngine->AssetManager) : nullptr;
    TArray<FAssetData> AssetDataList;
    if (!Manager || !Manager->GetPrimaryAssetDataList(FName(*NodeType), AssetDataList))
    {
        return;
    }
    UFortHomebaseNodeItemDefinition* Node = nullptr;
    for (int32_t Index = 0; Index < AssetDataList.Num() && !Node; ++Index)
    {
        const FAssetData& AssetData = AssetDataList[Index];
        if (_wcsicmp(*AssetData.AssetName.ToString(), *NodeName) == 0)
        {
            Node = LoadObject<UFortHomebaseNodeItemDefinition>(nullptr, *AssetData.ObjectPath.ToString());
        }
    }
    if (!Node)
    {
        UE_LOG(LogFort, Warning, TEXT("DetermineHeroLoadoutGadgetsAndItems: %s's homebase node %s wasn't found"), *Gadget->GetName(), *Gadget->NodeId);
        return;
    }

    const TStructArray<FHomebaseNodeLevel>& LevelData = Node->LevelData;
    for (int32_t LevelIndex = 0; LevelIndex < LevelData.Num(); ++LevelIndex)
    {
        UFortAbilityKit* Kit = LevelData[LevelIndex].AbilityKit.LoadSynchronous();
        if (!Kit)
        {
            continue;
        }
        const TStructArray<FAbilityKitItem>& KitItems = Kit->Items;
        for (int32_t ItemIndex = 0; ItemIndex < KitItems.Num(); ++ItemIndex)
        {
            const FAbilityKitItem& KitItem = KitItems[ItemIndex];
            bool bListed = false;
            for (int32_t Index = 0; Index < OutItems.Num() && !bListed; ++Index)
            {
                bListed = OutItems[Index].Item == KitItem.Item;
            }
            if (KitItem.Item && !bListed)
            {
                FAbilityKitItem::StaticStruct()->CopyScriptStruct(&OutItems.AddDefaulted(), &KitItem);
            }
        }
    }
}
