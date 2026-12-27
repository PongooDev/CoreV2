#include "pch.h"
#include "Conversation/FortConversationRequirement.h"
#include "Conversation/FortConversationContextLibrary.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "ConversationInstance.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestItemDefinition.h"
#include "Quests/FortQuestManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortConversation)

static UFortQuestManager* GetQuestManager(const FConversationContext& Context)
{
    const AFortPlayerController* const PlayerController = UFortConversationContextLibrary::GetParticipantPlayerController(Context);
    return PlayerController ? PlayerController->GetQuestManager(ESubGame::GetAthena()) : nullptr;
}

static UFortQuestItemDefinition* GetSlottedQuest(const FConversationContext& Context, int32_t QuestSlot)
{
    const UFortNPCConversationParticipantComponent* const Component = UFortNPCConversationParticipantComponent::Get(Context);
    return Component ? Component->GetSupportedQuest(QuestSlot) : nullptr;
}

EConversationRequirementResult UFortConversationRequirement_HasService::IsRequirementSatisfied_Implementation(const FConversationContext& Context) const
{
    const UFortNPCConversationParticipantComponent* const Component = UFortNPCConversationParticipantComponent::Get(Context);
    return Component && Component->IsServiceSupported(ServiceTag) ? EConversationRequirementResult::Passed : EConversationRequirementResult::FailedAndHidden;
}

// Best guess: a player does one character's quest at a time. A bounty, or a quest of another kind, has no character on it.
EConversationRequirementResult UFortConversationRequirement_HasNoActiveQuests::IsRequirementSatisfied_Implementation(const FConversationContext& Context) const
{
    UFortQuestManager* const QuestManager = GetQuestManager(Context);
    if (!QuestManager)
    {
        return EConversationRequirementResult::FailedAndHidden;
    }
    for (UFortQuestItem* const Quest : QuestManager->ActiveTransientQuests)
    {
        const UFortQuestItemDefinition* const Definition = Quest ? Cast<UFortQuestItemDefinition>(static_cast<UObject*>(Quest->GetQuestDefinition())) : nullptr;
        if (Definition && Definition->TandemCharacterData.ToStringReference().IsValid())
        {
            return EConversationRequirementResult::FailedAndHidden;
        }
    }
    return EConversationRequirementResult::Passed;
}

EConversationRequirementResult UFortConversationRequirement_SlottedQuestNotCompletedThisMatch::IsRequirementSatisfied_Implementation(const FConversationContext& Context) const
{
    UFortQuestManager* const QuestManager = GetQuestManager(Context);
    const UFortItemDefinition* const Quest = GetSlottedQuest(Context, QuestSlot);
    return QuestManager && Quest && !QuestManager->HasCompletedTransientQuest(Quest) ? EConversationRequirementResult::Passed : EConversationRequirementResult::FailedAndHidden;
}

EConversationRequirementResult UFortConversationRequirement_AllSlottedQuestPrerequisitesCompleted::IsRequirementSatisfied_Implementation(const FConversationContext& Context) const
{
    UFortQuestManager* const QuestManager = GetQuestManager(Context);
    const UFortQuestItemDefinition* const Quest = GetSlottedQuest(Context, QuestSlot);
    if (!QuestManager || !Quest)
    {
        return EConversationRequirementResult::FailedAndHidden;
    }
    const TArray<TAssetPtr<UFortItemDefinition>>& Prerequisites = Quest->TransientPrerequisiteQuests;
    for (int32_t Index = 0; Index < Prerequisites.Num(); ++Index)
    {
        if (!QuestManager->HasCompletedTransientQuest(SoftElementAt(Prerequisites, Index).LoadSynchronous()))
        {
            return EConversationRequirementResult::FailedAndHidden;
        }
    }
    return EConversationRequirementResult::Passed;
}

static EConversationRequirementResult IsRequirementSatisfied_ImplementationHK(const UConversationRequirementNode* Node, const FConversationContext& Context)
{
    if (Node->IsA<UFortConversationRequirement_HasService>())
    {
        return static_cast<const UFortConversationRequirement_HasService*>(Node)->IsRequirementSatisfied_Implementation(Context);
    }
    if (Node->IsA<UFortConversationRequirement_HasNoActiveQuests>())
    {
        return static_cast<const UFortConversationRequirement_HasNoActiveQuests*>(Node)->IsRequirementSatisfied_Implementation(Context);
    }
    if (Node->IsA<UFortConversationRequirement_SlottedQuestNotCompletedThisMatch>())
    {
        return static_cast<const UFortConversationRequirement_SlottedQuestNotCompletedThisMatch*>(Node)->IsRequirementSatisfied_Implementation(Context);
    }
    if (Node->IsA<UFortConversationRequirement_AllSlottedQuestPrerequisitesCompleted>())
    {
        return static_cast<const UFortConversationRequirement_AllSlottedQuestPrerequisitesCompleted*>(Node)->IsRequirementSatisfied_Implementation(Context);
    }
    // The base class's answer, as before.
    return EConversationRequirementResult::FailedAndHidden;
}

void UFortConversationRequirement_HasService::HookVTables()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !UConversationInstance::IsAvailable())
    {
        return;
    }
    const int32_t Index = Finder::ImplementationIndex(UConversationRequirementNode::FindStaticFunction_IsRequirementSatisfied());
    UClass* const Classes[] = { StaticClass(), UFortConversationRequirement_HasNoActiveQuests::StaticClass(), UFortConversationRequirement_SlottedQuestNotCompletedThisMatch::StaticClass(),
        UFortConversationRequirement_AllSlottedQuestPrerequisitesCompleted::StaticClass() };
    // Stripped is the override: what stands in its place is the base class's own answer (mov al, 2; 15.00 CL-14835335 0xB78510).
    UClass* const BaseClass = UConversationRequirementNode::StaticClass();
    void** const BaseVTable = BaseClass ? *reinterpret_cast<void***>(BaseClass->GetDefaultObject()) : nullptr;
    TArray<void**> Swapped;
    for (UClass* const Class : Classes)
    {
        void** const VTable = Class ? *reinterpret_cast<void***>(Class->GetDefaultObject()) : nullptr;
        if (!VTable || Swapped.Contains(VTable))
        {
            continue;
        }
        if (Index < 0 || !BaseVTable || VTable[Index] != BaseVTable[Index])
        {
            UE_LOG(LogFortConversation, Warning, TEXT("Finder: %s::IsRequirementSatisfied isn't stripped where it is expected (slot %d), left alone"), *Class->GetName(), Index);
            continue;
        }
        Hooks::SwapVTable(L"UFortConversationRequirement::IsRequirementSatisfied", VTable, Index, reinterpret_cast<void*>(&IsRequirementSatisfied_ImplementationHK));
        Swapped.Add(VTable);
    }
#endif
}
