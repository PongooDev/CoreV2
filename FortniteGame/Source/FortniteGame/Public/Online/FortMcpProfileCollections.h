#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "JsonObjectWrapper.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"

class AFortPlayerController;
struct FGameplayTag;
struct FGameplayTagContainer;

class EFortCollectedState
{
    DefineUnrealEnum(EFortCollectedState, FortniteGame)
    DefineUEnumValue(Unknown)
    DefineUEnumValue(New)
    DefineUEnumValue(Known)
    DefineUEnumValue(NewlyCollected)
    DefineUEnumValue(Collected)
    DefineUEnumValue(NewBest)
    DefineUEnumValue(NewRecord)
};

// What AFortPlayerController::UpdateClientCollection changes: a kind the player didn't have, its count alone, or all of it.
class EFortCollectedVariantClientUpdate
{
    DefineUnrealEnum(EFortCollectedVariantClientUpdate, FortniteGame)
    DefineUEnumValue(NewVariant)
    DefineUEnumValue(CollectedCount)
    DefineUEnumValue(Improvement)
};

struct FFortMcpCollectedFishProperties
{
    DefineUnrealStruct(FFortMcpCollectedFishProperties, FortniteGame)
    DefineUProperty(float, Weight)
    DefineUProperty(float, Length)
};

struct FFortMcpCollectedItemProperties
{
    DefineUnrealStruct(FFortMcpCollectedItemProperties, FortniteGame)
    DefineUProperty(FString, VariantTag)
    DefineUProperty(TArray<FString>, ContextTags)
    // A fish's: {"length": ..., "weight": ...}.
    DefineUProperty(FJsonObjectWrapper, Properties)
    DefineUProperty(EFortCollectedState, SeenState)
    DefineUProperty(int32_t, Count)
};

// An item of the collections profile: one species, with the kinds of it the player has.
class UFortMcpCollectionBase : public UObject
{
    DefineUnrealClass(UFortMcpCollectionBase, FortniteGame)

public:
    DefineUStructArrayProperty(FFortMcpCollectedItemProperties, Collected)
};

class UFortMcpCollectableFish : public UFortMcpCollectionBase
{
    DefineUnrealClass(UFortMcpCollectableFish, FortniteGame)

public:
    // 14.00's (0x2760A60) still looks the species' item up in the player's profile, and what added the catch to it is
    // stripped: it always answers Unknown. Variant is the fish's collection tag, Fish.<species>.<kind>.
    static EFortCollectedState AddToPlayerCollection(AFortPlayerController* FPC, const FGameplayTag& Variant, const FFortMcpCollectedFishProperties& Props, const FGameplayTagContainer& ContextTags);

    // The profile has an item for each species, CollectableFish:<species>. Core's names.
    static constexpr const wchar_t* ItemType = L"CollectableFish";
    static FString SpeciesOf(const FString& Variant);
};
