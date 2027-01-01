#pragma once

#include "Components/ActorComponent.h"
#include "ConversationTypes.h"
#include "Reflection.h"

class UConversationInstance;
struct FConversationContext;

class UConversationParticipantComponent : public UActorComponent
{
    DefineMovedUnrealClass(UConversationParticipantComponent, CommonConversationRuntime, CommonDialogueRuntime)
    DefineUFunction(ClientExecuteTaskAndSideEffects)
    DefineUFunction(ClientStartConversation)
    DefineUFunction(ClientUpdateConversation)
    DefineUFunction(ClientUpdateConversations)
    DefineUFunction(ClientUpdateParticipants)
    DefineUFunction(OnRep_ConversationsActive)
    DefineUFunction(ServerAdvanceConversation)

public:
    DefineUProperty(int32_t, ConversationsActive)
    DefineUProperty(UConversationInstance*, Auth_CurrentConversation)
    DefineUProperty(TArray<UConversationInstance*>, Auth_Conversations)

    void ServerNotifyConversationStarted(UConversationInstance* Conversation, FGameplayTag AsParticipant);
    void ServerNotifyConversationEnded(UConversationInstance* Conversation);
    void ServerNotifyExecuteTaskAndSideEffects(const FConversationNodeHandle& Handle);
    void SendClientConversationMessage(const FConversationContext& Context, const FClientConversationMessagePayload& Payload);
    // The last message again, with other choices.
    void SendClientUpdatedChoices(const FConversationContext& Context, const TArray<FClientConversationOptionEntry>& Options);

    // The component's class and Fortnite's player component, whose client sends the choices.
    static void HookVTables();

private:
    // Whether a client owns the component: only it gets the Client functions.
    bool HasOwningClient() const;
    void SetConversationsActive(int32_t NewConversationsActive);

    static void ServerAdvanceConversation_ImplementationHK(UConversationParticipantComponent* Component, const FAdvanceConversationRequest& InChoicePicked);
};
