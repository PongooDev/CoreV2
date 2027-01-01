#pragma once

#include "ConversationTypes.h"
#include "Reflection.h"
#include "UObject/Object.h"

class UConversationInstance;
class UConversationRegistry;
class UConversationTaskNode;

// What a conversation's task does to it (Epic's CommonConversation, CommonDialogueRuntime in 15.00).
class EConversationTaskResultType
{
    DefineMovedUnrealEnum(EConversationTaskResultType, CommonConversationRuntime, CommonDialogueRuntime)
    DefineUEnumValue(AbortConversation)
    DefineUEnumValue(AdvanceConversation)
    DefineUEnumValue(AdvanceConversationWithChoice)
    DefineUEnumValue(PauseConversationAndSendClientChoices)
    DefineUEnumValue(ReturnToLastClientChoice)
    DefineUEnumValue(ReturnToCurrentClientChoice)
    DefineUEnumValue(ReturnToConversationStart)
};

struct FConversationContext
{
    DefineMovedUnrealStruct(FConversationContext, CommonConversationRuntime, CommonDialogueRuntime)

    static FConversationContext CreateServerContext(UConversationInstance* InActiveConversation, const UConversationTaskNode* InTaskBeingConsidered);
    FConversationContext CreateChildContext(const UConversationTaskNode* NewTaskBeingConsidered) const;
    FConversationContext CreateReturnScopeContext(const FConversationNodeHandle& NewReturnScope) const;

    UConversationRegistry* ConversationRegistry = nullptr;
    UConversationInstance* ActiveConversation = nullptr;
    UConversationParticipantComponent* ClientParticipant = nullptr;
    const UConversationTaskNode* TaskBeingConsidered = nullptr;
    TArray<FConversationNodeHandle> ReturnScopeStack;
    bool bServer = false;
};

struct FConversationTaskResult
{
    DefineMovedUnrealStruct(FConversationTaskResult, CommonConversationRuntime, CommonDialogueRuntime)

    uint8_t Type = 0;
    FAdvanceConversationRequest AdvanceToChoice;
    FClientConversationMessage Message;
};

static_assert(sizeof(FConversationContext) == 0x38);
static_assert(sizeof(FConversationTaskResult) == 0x70);

class UConversationContextHelpers : public UObject
{
    DefineMovedUnrealClass(UConversationContextHelpers, CommonConversationRuntime, CommonDialogueRuntime)
    DefineUFunction(AdvanceConversation)
    DefineUFunction(AdvanceConversationWithChoice)
    DefineUFunction(PauseConversationAndSendClientChoices)
    DefineUFunction(ReturnToLastClientChoice)
    DefineUFunction(ReturnToCurrentClientChoice)
    DefineUFunction(ReturnToConversationStart)

public:
    static UConversationParticipantComponent* FindConversationComponent(AActor* Actor);
    // The actor takes part under the tag from now on.
    static void MakeConversationParticipant(const FConversationContext& Context, AActor* ParticipantActor, FGameplayTag ParticipantTag);

    // The Blueprint tasks (Speech_C, Back_C) end in these; every one answers AbortConversation without server code.
    static void HookNatives();
};
