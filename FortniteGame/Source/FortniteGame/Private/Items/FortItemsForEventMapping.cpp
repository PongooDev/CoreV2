#include "pch.h"
#include "Items/FortItemsForEventMapping.h"
#include "Athena/GameDataBR.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Log.h"

bool FEventItemNamedWeight::GetWeightValue(float& OutWeight) const
{
    if (Member_WeightValue.IsAvailable())
    {
        OutWeight = WeightValue.GetValueAtLevel(0.0f);
        return true;
    }
    if (Member_WeightValueFloat.IsAvailable())
    {
        OutWeight = Reflection::AccessMember<float>(this, Member_WeightValueFloat);
        return true;
    }
    return false;
}

bool UFortItemsForEventMapping::HasNamedWeights()
{
    return StaticClass() && Member_ItemsForEventArray.IsAvailable() && FItemsForEventData::StaticStruct();
}

void UFortItemsForEventMapping::FindNamedWeightsForEvents(const TArray<FString>& EventNames, TMap<FName, float>& OutNamedWeights) const
{
    if (!HasNamedWeights())
    {
        return;
    }
    const TStructArray<FItemsForEventData>& Items = ItemsForEventArray;
    for (const FString& EventName : EventNames)
    {
        for (int32_t Index = 0; Index < Items.Num(); ++Index)
        {
            const FItemsForEventData& Data = Items[Index];
            if (Data.RequiredEventName != EventName)
            {
                continue;
            }
            const FEventItemNamedWeight& NamedWeight = Data.EventItemNamedWeight;
            float Weight = 0.0f;
            if (!NamedWeight.WeightName.IsNone() && NamedWeight.GetWeightValue(Weight))
            {
                OutNamedWeights.FindOrAdd(NamedWeight.WeightName) = Weight;
                static bool bLogged = false;
                if (!bLogged)
                {
                    bLogged = true;
                    Log::Info(L"Event loot weights: {} gives {} {}", *EventName, NamedWeight.WeightName.ToStdString(), Weight);
                }
            }
            break;
        }
    }
}

UFortItemsForEventMapping* UFortItemsForEventMapping::Get()
{
    if (!HasNamedWeights())
    {
        return nullptr;
    }
    UFortAssetManager& AssetManager = UFortAssetManager::Get();
    if (UGameDataBR::HasFortItemsForEventMapping())
    {
        UGameDataBR* GameDataBR = AssetManager.GetGameDataBR();
        return GameDataBR ? GameDataBR->FortItemsForEventMapping.LoadSynchronous() : nullptr;
    }
    if (UFortGameData::HasFortItemsForEventMapping())
    {
        UFortGameData* GameData = AssetManager.GetGameData();
        return GameData ? GameData->FortItemsForEventMapping.LoadSynchronous() : nullptr;
    }
    return nullptr;
}
