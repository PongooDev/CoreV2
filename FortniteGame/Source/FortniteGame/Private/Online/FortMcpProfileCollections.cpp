#include "pch.h"
#include "Online/FortMcpProfileCollections.h"
#include "GameplayTagContainer.h"
#include "Items/FortTandemCharacterData.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Player/FortPlayerController.h"

FString UFortMcpCollectableFish::SpeciesOf(const FString& Variant)
{
    FString Species;
    return Variant.Split(L".", nullptr, &Species) && Species.Split(L".", &Species, nullptr) ? Species : FString();
}

EFortCollectedState UFortMcpCollectableFish::AddToPlayerCollection(AFortPlayerController* FPC, const FGameplayTag& Variant, const FFortMcpCollectedFishProperties& Props, const FGameplayTagContainer& ContextTags)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(FPC);
    const FString VariantName = Variant.TagName.ToString();
    if (Collections && !SpeciesOf(VariantName).IsEmpty())
    {
        TArray<FString> ContextNames;
        for (const FGameplayTag& ContextTag : ContextTags.GameplayTags)
        {
            ContextNames.Add(ContextTag.TagName.ToString());
        }
        return Collections->AddCollected(VariantName, ContextNames, Props);
    }
#endif
    return EFortCollectedState::GetUnknown();
}

FString UFortMcpCollectableCharacter::SpeciesOf(const FString& Variant)
{
    // 0x28F0680: the part before the last.
    FString Species;
    if (!Variant.Split(L".", &Species, nullptr, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
    {
        return FString();
    }
    Species.Split(L".", nullptr, &Species, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
    return Species;
}

EFortCollectedState UFortMcpCollectableCharacter::AddToPlayerCollection(AFortPlayerController* FPC, const FGameplayTag& Variant, const FGameplayTagContainer& ContextTags, ECharacterEncounterType EncounterType)
{
#if WITH_SERVER_CODE
    UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(FPC);
    const UFortTandemCharacterData* const Character = Collections ? Collections->FindCharacterData(Variant) : nullptr;
    if (Character)
    {
        // Only the places the character is listed at count.
        const FGameplayTagContainer& Listed = Character->POILocations;
        TArray<FString> Places;
        for (const FGameplayTag& ContextTag : ContextTags.GameplayTags)
        {
            if (Listed.GameplayTags.Contains(ContextTag))
            {
                Places.Add(ContextTag.TagName.ToString());
            }
        }
        return Collections->AddMetCharacter(Variant.TagName.ToString(), Places, Listed.Num(), EncounterType == ECharacterEncounterType::GetAttack());
    }
#endif
    return EFortCollectedState::GetUnknown();
}

void UFortMcpCollectableCharacter::SavePlayerQuestUpdate(AFortPlayerController* FPC, const FGameplayTag& Variant, ESavePlayerQuestUpdate UpdateType)
{
#if WITH_SERVER_CODE
    if (UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(FPC))
    {
        Collections->AddCharacterQuest(Variant.TagName.ToString(), UpdateType == ESavePlayerQuestUpdate::GetQuestCompleted());
    }
#endif
}
