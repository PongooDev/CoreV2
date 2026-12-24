#include "pch.h"
#include "Items/FortItemVariantData.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/GameDataBR.h"
#include "Engine/World.h"
#include "FortAssetManager.h"
#include "FortKismetLibrary.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

// Best guess: the build has the variants' weights and conditions, and nothing that reads them (their only user, the body of
// UFortKismetLibrary::SpawnItemVariantPickupInWorld, is stripped). A condition holds when any of its tags does.
int32_t UFortItemVariantData::PickVariant(UWorld* World, const FVector& Location, const FGameplayTagContainer& SourceTags) const
{
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const FGameplayTagContainer LocationTags = GameState ? GameState->GetPoiGridTagsForLocation(Location) : FGameplayTagContainer();
    // TimeOfDay.Morning, .Day, .Evening and .Night, as EFortDayPhase names them.
    FGameplayTagContainer TimeOfDayTags;
    TimeOfDayTags.AddTag(FGameplayTag{ FName(*FString::Printf(TEXT("TimeOfDay.%s"), *UFortKismetLibrary::GetCurrentDayPhase(reinterpret_cast<UObject*>(World)).ToString()), FNAME_Find) });

    const auto Fits = [](const FGameplayTagContainer& Condition, const FGameplayTagContainer& Tags) { return Condition.Num() == 0 || Tags.HasAny(Condition); };
    TArray<TPair<int32_t, float>> Candidates;
    float TotalWeight = 0.0f;
    const TStructArray<FFortVariantData>& AllVariants = Variants;
    for (int32_t Index = 0; Index < AllVariants.Num(); ++Index)
    {
        const FFortVariantData& Variant = AllVariants[Index];
        const float Weight = Variant.Weight.GetValueAtLevel(0.0f);
        if (Weight > 0.0f && Fits(Variant.POITags, LocationTags) && Fits(Variant.TODTags, TimeOfDayTags) && Fits(Variant.RequiredTags, SourceTags))
        {
            Candidates.Add({ Index, Weight });
            TotalWeight += Weight;
        }
    }

    float Roll = FMath::FRand() * TotalWeight;
    for (const TPair<int32_t, float>& Candidate : Candidates)
    {
        Roll -= Candidate.Value;
        if (Roll <= 0.0f)
        {
            return Candidate.Key;
        }
    }
    return Candidates.Num() > 0 ? Candidates.Last().Key : INDEX_NONE;
}

UFortItemDefToItemVariantDataMapping* UFortItemDefToItemVariantDataMapping::Get()
{
    const UGameDataBR* const GameDataBR = StaticClass() && UGameDataBR::HasItemDefToItemVariantDataMappingAsset() ? UFortAssetManager::Get().GetGameDataBR() : nullptr;
    return GameDataBR ? GameDataBR->ItemDefToItemVariantDataMappingAsset.LoadSynchronous() : nullptr;
}

void UFortItemDefToItemVariantDataMapping::PickVariantFor(FFortItemEntry& ItemEntry, UWorld* World, const FVector& Location, const FGameplayTagContainer& SourceTags) const
{
    const UFortItemDefinition* const ItemDefinition = ItemEntry.ItemDefinition;
    if (!ItemDefinition || !FFortItemEntry::HasItemVariant())
    {
        return;
    }
    // The first entry with one of the item's tags, as UGameDataBR's lookup for the client takes it (14.00 0x2034050).
    const FGameplayTagContainer& ItemTags = ItemDefinition->GameplayTags;
    const TStructArray<FItemDefToItemVariantDataMapping>& Mappings = ItemDefToItemVariantDataMappings;
    for (int32_t Index = 0; Index < Mappings.Num(); ++Index)
    {
        if (!ItemTags.HasAny(Mappings[Index].ItemDefinitionTags))
        {
            continue;
        }
        const UFortItemVariantData* const VariantData = Mappings[Index].ItemVariantData;
        const int32_t Variant = VariantData ? VariantData->PickVariant(World, Location, SourceTags) : INDEX_NONE;
        if (Variant != INDEX_NONE)
        {
            ItemEntry.ItemVariantDataMappingIndex = Index;
            ItemEntry.PickupVariantIndex = Variant;
        }
        const FFortVariantData* const Picked = FindVariant(ItemEntry);
        UE_LOG(LogFort, Log, TEXT("Item variants: %s at (%.0f, %.0f, %.0f) is %s"), *ItemDefinition->GetName(), Location.X, Location.Y, Location.Z,
            Picked ? *static_cast<const FGameplayTag&>(Picked->CollectionTag).TagName.ToString() : L"none of its variants");
        return;
    }
}

const FFortVariantData* UFortItemDefToItemVariantDataMapping::FindVariant(const FFortItemEntry& ItemEntry) const
{
    const TStructArray<FItemDefToItemVariantDataMapping>& Mappings = ItemDefToItemVariantDataMappings;
    const int32_t MappingIndex = FFortItemEntry::HasItemVariant() ? static_cast<int32_t>(ItemEntry.ItemVariantDataMappingIndex) : INDEX_NONE;
    const UFortItemVariantData* const VariantData = Mappings.IsValidIndex(MappingIndex) ? static_cast<UFortItemVariantData*>(Mappings[MappingIndex].ItemVariantData) : nullptr;
    return VariantData && VariantData->Variants.IsValidIndex(ItemEntry.PickupVariantIndex) ? &VariantData->Variants[ItemEntry.PickupVariantIndex] : nullptr;
}
