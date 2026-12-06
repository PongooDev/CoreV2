#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Wax.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Customization/CustomCharacterPart.h"
#include "Heroes/FortHeroType.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Templates/Casts.h"

AFortAthenaMutator_Wax* AFortAthenaMutator_Wax::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* GameState = World && StaticClass() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* MutatorList = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    if (!MutatorList)
    {
        return nullptr;
    }
    const TArray<UObject*>& Mutators = *MutatorList;
    for (int32_t Index = 0; Index < Mutators.Num(); ++Index)
    {
        if (AFortAthenaMutator_Wax* Wax = Cast<AFortAthenaMutator_Wax>(Mutators[Index]))
        {
            return Wax;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Wax::FortGameStateAthena_OnClientPawnLoaded(AController* Controller)
{
#if WITH_SERVER_CODE
    if (Controller && Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex >= 0)
    {
        CallVirtual<uint8_t>(this, Natives::AFortAthenaMutator_Wax_OnClientPawnLoadedIndex, Controller);
    }
#endif
}

void AFortAthenaMutator_Wax::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    Finder::ResolveWaxOnClientPawnLoadedLive();
#endif
}

void AFortAthenaMutator_Wax::FortGameStateAthena_GatherCustomCharacterPartOverrides(UAthenaCharacterItemDefinition* Character, TArray<UCustomCharacterPart*>& OutParts) const
{
#if WITH_SERVER_CODE
    if (!Character || !Member_ShouldSwapSkins.IsAvailable() || !Member_OverrideParts.IsAvailable() || !FWaxPartOverrideData::StaticStruct()
        || GetMember_ShouldSwapSkins().GetValueAtLevel(0.0f) == 0.0f)
    {
        return;
    }
    // The outfit's tags, as the build's gatherer (0x1A44520) reads them: its MetaTags, then its active variants' (a bot
    // has no variant chosen).
    const FGameplayTagContainer NoTags;
    const FGameplayTagContainer& CharacterTags = UAthenaCharacterItemDefinition::HasMetaTags() ? static_cast<const FGameplayTagContainer&>(Character->MetaTags) : NoTags;
    const FGameplayTagContainer& SkipTags = SkinMetaTagsToSkip;
    for (const FGameplayTag& Tag : CharacterTags.GameplayTags)
    {
        if (SkipTags.HasTag(Tag))
        {
            return;
        }
    }
    // The hero's gender; 3 (Both) without a hero, as the build's.
    UFortHeroType* const Hero = static_cast<UFortHeroType*>(Character->HeroDefinition);
    const uint8_t Gender = Hero && UFortHeroType::HasGender() ? static_cast<uint8_t>(Hero->Gender) : 3;
    const TStructArray<FWaxPartOverrideData>& Overrides = OverrideParts;
    for (int32_t Index = 0; Index < Overrides.Num(); ++Index)
    {
        const FWaxPartOverrideData& Override = Overrides[Index];
        if (static_cast<uint8_t>(Override.Gender) != Gender)
        {
            continue;
        }
        // The default parts only for a headless outfit (FFortGameplayTags' Cosmetics.MetaTags.Trait.Headless).
        const FName HeadlessName(L"Cosmetics.MetaTags.Trait.Headless", FNAME_Find);
        if (!HeadlessName.IsNone() && CharacterTags.HasTag(FGameplayTag{ HeadlessName }))
        {
            for (UCustomCharacterPart* Part : static_cast<const TArray<UCustomCharacterPart*>&>(Override.DefaultParts))
            {
                if (Part)
                {
                    OutParts.Add(Part);
                }
            }
        }
        for (UCustomCharacterPart* Part : static_cast<const TArray<UCustomCharacterPart*>&>(Override.PartsToSwapIn))
        {
            if (Part)
            {
                OutParts.Add(Part);
            }
        }
        return;
    }
#endif
}
