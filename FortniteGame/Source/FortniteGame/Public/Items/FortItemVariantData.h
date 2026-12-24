#pragma once

#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"

class UFortItemDefinition;
class UWorld;
struct FFortItemEntry;
struct FVector;

// One look of an item (14.00's fish: Fish.Flopper.Orange) and what it takes to get it. An empty container asks for nothing.
struct FFortVariantData
{
    DefineUnrealStruct(FFortVariantData, FortniteGame)
    DefineUStructProperty(FScalableFloat, Weight)
    // The kind in the player's collection.
    DefineUProperty(FGameplayTag, CollectionTag)
    DefineUProperty(FGameplayTag, AnalyticsTag)
    DefineUProperty(FGameplayTagContainer, POITags)
    DefineUProperty(FGameplayTagContainer, TODTags)
    DefineUProperty(FGameplayTagContainer, RequiredTags)
};

class UFortItemVariantData : public UObject
{
    DefineUnrealClass(UFortItemVariantData, FortniteGame)
    DefineUStructArrayProperty(FFortVariantData, Variants)

public:
    // A variant for an item that appears at Location, by weight among those whose tags fit; INDEX_NONE when none does.
    int32_t PickVariant(UWorld* World, const FVector& Location, const FGameplayTagContainer& SourceTags) const;
};

struct FItemDefToItemVariantDataMapping
{
    DefineUnrealStruct(FItemDefToItemVariantDataMapping, FortniteGame)
    DefineUProperty(FGameplayTagContainer, ItemDefinitionTags)
    DefineUProperty(UFortItemVariantData*, ItemVariantData)
};

// UGameDataBR::ItemDefToItemVariantDataMappingAsset (13.20+, without entries before 14.00).
class UFortItemDefToItemVariantDataMapping : public UObject
{
    DefineUnrealClass(UFortItemDefToItemVariantDataMapping, FortniteGame)
    DefineUStructArrayProperty(FItemDefToItemVariantDataMapping, ItemDefToItemVariantDataMappings)

public:
    // The build's asset; null where it has none.
    static UFortItemDefToItemVariantDataMapping* Get();

    // Gives an entry whose item has variants one of them (FFortItemEntry::ItemVariantDataMappingIndex, PickupVariantIndex).
    void PickVariantFor(FFortItemEntry& ItemEntry, UWorld* World, const FVector& Location, const FGameplayTagContainer& SourceTags) const;
    // The variant an entry has; null without one.
    const FFortVariantData* FindVariant(const FFortItemEntry& ItemEntry) const;
};
