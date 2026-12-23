#include "pch.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayTagContainer.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMutatorUtilities, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMutatorUtilities)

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
