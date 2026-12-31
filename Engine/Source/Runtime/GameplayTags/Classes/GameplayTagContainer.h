#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/NameTypes.h"

struct FGameplayTag
{
    bool IsValid() const { return !TagName.IsNone(); }
    bool operator==(const FGameplayTag& Other) const { return TagName == Other.TagName; }

    FName TagName;
};

// Epic's GetTypeHash(const FGameplayTag&): its name's.
inline uint32_t GetTypeHash(const FGameplayTag& Tag)
{
    return GetTypeHash(Tag.TagName);
}

struct FGameplayTagContainer
{
    int32_t Num() const { return GameplayTags.Num(); }

    void AppendTags(const FGameplayTagContainer& Other)
    {
        for (const FGameplayTag& OtherTag : Other.GameplayTags)
        {
            if (!GameplayTags.Contains(OtherTag))
            {
                GameplayTags.Add(OtherTag);
            }
        }
        for (const FGameplayTag& OtherTag : Other.ParentTags)
        {
            if (!ParentTags.Contains(OtherTag))
            {
                ParentTags.Add(OtherTag);
            }
        }
    }

    // Adds the tag and its parents (its dotted prefixes, as UGameplayTagsManager registers them).
    void AddTag(const FGameplayTag& TagToAdd)
    {
        if (!TagToAdd.IsValid() || GameplayTags.Contains(TagToAdd))
        {
            return;
        }
        GameplayTags.Add(TagToAdd);
        FString Name = TagToAdd.TagName.ToString();
        int32_t Dot = INDEX_NONE;
        while (Name.FindLastChar(TEXT('.'), Dot) && Dot > 0)
        {
            Name = Name.Left(Dot);
            const FGameplayTag Parent{ FName(*Name) };
            if (!ParentTags.Contains(Parent))
            {
                ParentTags.Add(Parent);
            }
        }
    }

    // Matches the tag itself or one of its parents, as the native loot filters compare the container's two arrays.
    bool HasTag(const FGameplayTag& Tag) const
    {
        return GameplayTags.Contains(Tag) || ParentTags.Contains(Tag);
    }

    // Every tag of the other container matches here (an empty one always does), as UE's HasAll.
    bool HasAll(const FGameplayTagContainer& ContainerToCheck) const
    {
        for (const FGameplayTag& OtherTag : ContainerToCheck.GameplayTags)
        {
            if (!HasTag(OtherTag))
            {
                return false;
            }
        }
        return true;
    }

    // Any tag of the other container matches here (an empty one never does), as UE's HasAny.
    bool HasAny(const FGameplayTagContainer& ContainerToCheck) const
    {
        for (const FGameplayTag& OtherTag : ContainerToCheck.GameplayTags)
        {
            if (HasTag(OtherTag))
            {
                return true;
            }
        }
        return false;
    }

    // The tags here that match any tag of the other container, as UE's Filter.
    FGameplayTagContainer Filter(const FGameplayTagContainer& OtherContainer) const
    {
        FGameplayTagContainer ResultContainer;
        for (const FGameplayTag& Tag : GameplayTags)
        {
            FGameplayTagContainer TagWithParents;
            TagWithParents.AddTag(Tag);
            if (TagWithParents.HasAny(OtherContainer))
            {
                ResultContainer.AppendTags(TagWithParents);
            }
        }
        return ResultContainer;
    }

    TArray<FGameplayTag> GameplayTags;
    TArray<FGameplayTag> ParentTags;
};

static_assert(sizeof(FGameplayTagContainer) == 0x20);

struct FGameplayTagQuery
{
    bool IsEmpty() const { return QueryTokenStream.Num() == 0; }

    // ALL( InTags ): the stream version, a root expression, EGameplayTagQueryExprType::AllTagsMatch (2), the tag count and
    // each tag's index in the dictionary.
    static FGameplayTagQuery MakeQuery_MatchAllTags(const FGameplayTagContainer& InTags)
    {
        FGameplayTagQuery Query{};
        Query.TokenStreamVersion = 0;
        for (const uint8_t Token : { uint8_t(0), uint8_t(1), uint8_t(2), static_cast<uint8_t>(InTags.GameplayTags.Num()) })
        {
            Query.QueryTokenStream.Add(Token);
        }
        for (int32_t Index = 0; Index < InTags.GameplayTags.Num(); ++Index)
        {
            Query.TagDictionary.Add(InTags.GameplayTags[Index]);
            Query.QueryTokenStream.Add(static_cast<uint8_t>(Index));
        }
        return Query;
    }

    // ANY( InTags ): as MakeQuery_MatchAllTags, with EGameplayTagQueryExprType::AnyTagsMatch (1).
    static FGameplayTagQuery MakeQuery_MatchAnyTags(const FGameplayTagContainer& InTags)
    {
        FGameplayTagQuery Query = MakeQuery_MatchAllTags(InTags);
        Query.QueryTokenStream[2] = 1;
        return Query;
    }

    // For the flat queries the game's data carries (token stream: version, has-root, the expression type, the tag count, each
    // tag's dictionary index): AnyTagsMatch (1), AllTagsMatch (2), NoTagsMatch (3). Nested expressions match nothing.
    bool Matches(const FGameplayTagContainer& Tags) const
    {
        const TArray<uint8_t>& Stream = QueryTokenStream;
        if (Stream.Num() < 4 || Stream[1] == 0)
        {
            return false;
        }
        const uint8_t ExprType = Stream[2];
        const int32_t Count = Stream[3];
        if (ExprType < 1 || ExprType > 3 || Stream.Num() < 4 + Count)
        {
            return false;
        }
        int32_t Matched = 0;
        for (int32_t Index = 0; Index < Count; ++Index)
        {
            const int32_t TagIndex = Stream[4 + Index];
            Matched += TagIndex < TagDictionary.Num() && Tags.HasTag(TagDictionary[TagIndex]) ? 1 : 0;
        }
        return ExprType == 1 ? Matched > 0 : ExprType == 2 ? Matched == Count : Matched == 0;
    }

    int32_t TokenStreamVersion;
    TArray<FGameplayTag> TagDictionary;
    TArray<uint8_t> QueryTokenStream;
    FString UserDescription;
    FString AutoDescription;
};

static_assert(sizeof(FGameplayTagQuery) == 0x48);
