#pragma once

#include "ConversationNode.h"
#include "Conversation/FortControllerEffect.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

// The conditions of a character's lines and choices (from 15.00). Without server code ChildRequirements answers Passed, the others
// FailedAndHidden.
class UFortConversationRequirement_HasService : public UConversationRequirementNode
{
    DefineUnrealClass(UFortConversationRequirement_HasService, FortniteGame)

public:
    DefineUProperty(FGameplayTag, ServiceTag)

    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
    // For the classes here, some of which share their vtables with others (HasNoActiveQuests with the base class).
    static void HookVTables();
};

class UFortConversationRequirement_HasNoActiveQuests : public UConversationRequirementNode
{
    DefineUnrealClass(UFortConversationRequirement_HasNoActiveQuests, FortniteGame)

public:
    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
};

class UFortConversationRequirement_SlottedQuestNotCompletedThisMatch : public UConversationRequirementNode
{
    DefineUnrealClass(UFortConversationRequirement_SlottedQuestNotCompletedThisMatch, FortniteGame)

public:
    // Counted from 1.
    DefineUProperty(int32_t, QuestSlot)

    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
};

class UFortConversationRequirement_AllSlottedQuestPrerequisitesCompleted : public UConversationRequirementNode
{
    DefineUnrealClass(UFortConversationRequirement_AllSlottedQuestPrerequisitesCompleted, FortniteGame)

public:
    DefineUProperty(int32_t, QuestSlot)

    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
};

// A condition of a participant's controller. 16.10's Spire quests (Shared_Conversation_TheSpire_*) ask for their quests with it.
class UFortConversationRequirement_ControllerRequirement : public UConversationRequirementNode
{
    DefineUnrealClass(UFortConversationRequirement_ControllerRequirement, FortniteGame)

public:
    DefineUProperty(FGameplayTag, ParticipantID)
    DefineUProperty(UFortControllerRequirement*, Requirement)

    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
};

class UFortConversationRequirement_ChildRequirements : public UConversationRequirementNode
{
    DefineUnrealClass(UFortConversationRequirement_ChildRequirements, FortniteGame)

public:
    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
};
