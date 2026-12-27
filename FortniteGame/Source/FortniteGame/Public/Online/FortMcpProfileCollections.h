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
    // 14.60 on, a character's.
    DefineUEnumValue(NewLocation)
    DefineUEnumValue(NewlyCompleted)
    DefineUEnumValue(Complete)
};

// What AFortPlayerController::UpdateClientCollection changes: a kind the player didn't have, its count alone, or all of it.
class EFortCollectedVariantClientUpdate
{
    DefineUnrealEnum(EFortCollectedVariantClientUpdate, FortniteGame)
    DefineUEnumValue(NewVariant)
    DefineUEnumValue(CollectedCount)
    DefineUEnumValue(Improvement)
    // 15.00 on: all of it, and nothing the player is told of.
    DefineUEnumValue(HiddenImprovement)
};

// 15.00: how a player came upon a character, by a talk (Epic's spelling) or a fight.
class ECharacterEncounterType
{
    DefineUnrealEnum(ECharacterEncounterType, FortniteGame)
    DefineUEnumValue(Converstation)
    DefineUEnumValue(Attack)
};

class ESavePlayerQuestUpdate
{
    DefineUnrealEnum(ESavePlayerQuestUpdate, FortniteGame)
    DefineUEnumValue(QuestGiven)
    DefineUEnumValue(QuestCompleted)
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
    // A fish's: {"length": ..., "weight": ...}. A character's: {"questsGiven": ..., "questsCompleted": ...}.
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

// From 15.00: the characters of the island a player has met.
class UFortMcpCollectableCharacter : public UFortMcpCollectionBase
{
    DefineUnrealClass(UFortMcpCollectableCharacter, FortniteGame)

public:
    // 15.00 (CL-14835335) 0x28F7610 and 0x2918F40 still work the change out; what put it into the profile is stripped, so the first
    // always answers Unknown. Variant is the character's tag, AISpawnerData.Type.<species>.<kind>. The first one's third parameter,
    // the quests' counts, isn't read.
    static EFortCollectedState AddToPlayerCollection(AFortPlayerController* FPC, const FGameplayTag& Variant, const FGameplayTagContainer& ContextTags, ECharacterEncounterType EncounterType);
    static void SavePlayerQuestUpdate(AFortPlayerController* FPC, const FGameplayTag& Variant, ESavePlayerQuestUpdate UpdateType);

    // Core's names, as a fish's.
    static constexpr const wchar_t* ItemType = L"CollectableCharacter";
    static FString SpeciesOf(const FString& Variant);
};
