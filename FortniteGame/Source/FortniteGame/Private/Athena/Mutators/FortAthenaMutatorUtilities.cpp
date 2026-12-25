#include "pch.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Finder.h"
#include "GameplayTagContainer.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMutatorUtilities, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMutatorUtilities)

static void (*MutatorUtilitiesAdjustRespawnLocationForGroundHeight)(FVector& Location, float HeightAboveGround, const AFortAthenaMutator* Mutator) = nullptr;

bool UFortAthenaMutatorUtilities::ResolveAdjustRespawnLocationForGroundHeight()
{
    uintptr_t Found = 0;
    for (const uintptr_t Reference : MutatorUtilitiesAdjustRespawnLocationForGroundHeight ? decltype(Finder::StringRefs(L""))() : Finder::StringRefs(L"UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight: Playlist %s has an invalid MaxRespawnHeight of %f. Using UFortGlobals::MaxRespawnInAirHeight (%f) instead."))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        if (!Function || (Found && Found != Function))
        {
            return false;
        }
        Found = Function;
    }
    if (Found)
    {
        MutatorUtilitiesAdjustRespawnLocationForGroundHeight = reinterpret_cast<decltype(MutatorUtilitiesAdjustRespawnLocationForGroundHeight)>(Found);
    }
    return MutatorUtilitiesAdjustRespawnLocationForGroundHeight != nullptr;
}

void UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight(FVector& Location, float HeightAboveGround, const AFortAthenaMutator* Mutator)
{
    if (MutatorUtilitiesAdjustRespawnLocationForGroundHeight && Mutator)
    {
        MutatorUtilitiesAdjustRespawnLocationForGroundHeight(Location, HeightAboveGround, Mutator);
    }
}

void UFortAthenaMutatorUtilities::GrantAccoladeToPlayer(AFortAthenaMutator* GrantingMutator, const FGameplayTag& AccoladeTag, AFortPlayerController* PC)
{
#if WITH_SERVER_CODE
    UFortQuestManager* const QuestManager = GrantingMutator && PC && !AccoladeTag.TagName.IsNone() ? PC->GetQuestManager(ESubGame::GetInvalid()) : nullptr;
    if (!QuestManager)
    {
        return;
    }
    const FGameplayTagContainer NoSourceTags;
    FGameplayTagContainer TargetTags;
    TargetTags.AddTag(AccoladeTag);
    bool QuestActive = false;
    bool QuestCompleted = false;
    UE_LOG(LogFortMutatorUtilities, Log, TEXT("GrantAccoladeToPlayer: %s, %s"), *PC->GetName(), *AccoladeTag.TagName.ToString());
    QuestManager->SendComplexCustomStatEvent(reinterpret_cast<UObject*>(GrantingMutator), NoSourceTags, TargetTags, QuestActive, QuestCompleted, 1);
#endif
}
