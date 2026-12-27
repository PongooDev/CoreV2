#pragma once

#include "Containers/Array.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

// 14.00+: a kind a player can collect. A fish's EntryTag is Fish.<species>.<kind>.
class UFortCollectionDataEntry : public UObject
{
    DefineUnrealClass(UFortCollectionDataEntry, FortniteGame)

public:
    DefineOptionalUProperty(FGameplayTag, EntryTag)
    static bool HasEntryTag() { return Member_EntryTag.IsAvailable(); }
};

// Up to 14.60 the tag is every entry's, from 15.00 a fish's alone.
class UFortCollectionDataEntryFish : public UFortCollectionDataEntry
{
    DefineUnrealClass(UFortCollectionDataEntryFish, FortniteGame)

public:
    DefineOptionalUProperty(FGameplayTag, EntryTag)
};

class UFortTandemCharacterData;

// 15.00+: a character of the island.
class UFortCollectionDataEntryCharacter : public UFortCollectionDataEntry
{
    DefineUnrealClass(UFortCollectionDataEntryCharacter, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortTandemCharacterData>, CharacterData)
};

class UFortCollectionData : public UObject
{
    DefineUnrealClass(UFortCollectionData, FortniteGame)

public:
    DefineUProperty(TArray<UFortCollectionDataEntry*>, Entries)
};

struct FFortCollectionDataMapping
{
    DefineUnrealStruct(FFortCollectionDataMapping, FortniteGame)
    DefineUProperty(TAssetPtr<UFortCollectionData>, Collection)
};

class UFortCollectionsDataTable : public UObject
{
    DefineUnrealClass(UFortCollectionsDataTable, FortniteGame)

public:
    DefineUStructArrayProperty(FFortCollectionDataMapping, Collections)
};
