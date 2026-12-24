#include "pch.h"
#include "Online/FortMcpProfileCollections.h"
#include "GameplayTagContainer.h"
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
