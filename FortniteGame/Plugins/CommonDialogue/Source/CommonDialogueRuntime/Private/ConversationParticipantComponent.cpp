#include "pch.h"
#include "ConversationParticipantComponent.h"
#include "Conversation/FortNPCConversationParticipantComponent.h"
#include "ConversationInstance.h"
#include "Finder.h"
#include "FortPlayerConversationComponent.h"
#include "Hooks.h"
#include "ReflectionParams.h"
#include "UObject/WeakObjectPtr.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogConversationParticipant, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogConversationParticipant)

// Epic's LastMessage is a member of the component without reflection, so its place isn't known.
struct FSentMessage
{
    FWeakObjectPtr Component;
    FClientConversationMessagePayload LastMessage;
};
static TArray<FSentMessage> SentMessages;

static int32_t FindSentMessage(const UConversationParticipantComponent* Component)
{
    return SentMessages.IndexOfByPredicate([Component](const FSentMessage& Sent) { return Sent.Component.Get() == reinterpret_cast<const UObject*>(Component); });
}

bool UConversationParticipantComponent::HasOwningClient() const
{
    const AActor* const Owner = GetOwner();
    return Owner && Owner->GetRemoteRole() == ROLE_AutonomousProxy;
}

void UConversationParticipantComponent::SetConversationsActive(int32_t NewConversationsActive)
{
    const int32_t OldConversationsActive = ConversationsActive;
    if (OldConversationsActive == NewConversationsActive)
    {
        return;
    }
    ConversationsActive = NewConversationsActive;
    // The state's own side (OnEnterConversationState, OnLeaveConversationState) hangs on the rep notify, on the server too.
    Reflection::FParams Params(FindStaticFunction_OnRep_ConversationsActive());
    if (Params.Set(L"OldConversationsActive", OldConversationsActive))
    {
        Params.Call(this);
    }
    if (UFortNPCConversationParticipantComponent::StaticClass() && IsA<UFortNPCConversationParticipantComponent>())
    {
        static_cast<UFortNPCConversationParticipantComponent*>(this)->SetConversationModeActive(NewConversationsActive > 0);
    }
    Reflection::FParams ClientParams(HasOwningClient() ? FindStaticFunction_ClientUpdateConversations() : nullptr);
    if (HasOwningClient() && ClientParams.Set(L"InConversationsActive", NewConversationsActive))
    {
        ClientParams.Call(this);
    }
}

void UConversationParticipantComponent::ServerNotifyConversationStarted(UConversationInstance* Conversation, FGameplayTag AsParticipant)
{
    if (!Conversation || Auth_Conversations.Contains(Conversation))
    {
        return;
    }
    GetMember_Auth_Conversations().Add(Conversation);
    Auth_CurrentConversation = Conversation;
    if (HasOwningClient())
    {
        // From 15.50. The client's screen takes the conversation as new only after it (15.50 CL-15526472 0xD5DD10 clears what
        // 0xBCD810 asks): without it, it opens with the last conversation's text and choices.
        if (UFunction* const StartFunction = FindStaticFunction_ClientStartConversation())
        {
            Reflection::FParams StartParams(StartFunction);
            if (StartParams.Set(L"Conversation", Conversation) && StartParams.Set(L"AsParticipant", AsParticipant))
            {
                StartParams.Call(this);
            }
        }
        Reflection::FParams Params(FindStaticFunction_ClientUpdateParticipants());
        if (Params.Set(L"InParticipants", Conversation->Participants))
        {
            Params.Call(this);
        }
    }
    SetConversationsActive(GetMember_Auth_Conversations().Num());
    if (UFortNPCConversationParticipantComponent::StaticClass() && IsA<UFortNPCConversationParticipantComponent>())
    {
        static_cast<UFortNPCConversationParticipantComponent*>(this)->OnConversationStarted(Conversation);
    }
}

void UConversationParticipantComponent::ServerNotifyConversationEnded(UConversationInstance* Conversation)
{
    TArray<UConversationInstance*>& Conversations = GetMember_Auth_Conversations();
    if (!Conversation || Conversations.RemoveSingle(Conversation) == 0)
    {
        return;
    }
    for (int32_t Index = SentMessages.Num() - 1; Index >= 0; --Index)
    {
        const UObject* const Component = SentMessages[Index].Component.Get();
        if (!Component || Component == reinterpret_cast<const UObject*>(this))
        {
            SentMessages.RemoveAt(Index);
        }
    }
    if (Auth_CurrentConversation == Conversation)
    {
        Auth_CurrentConversation = Conversations.Num() > 0 ? Conversations.Last() : nullptr;
    }
    SetConversationsActive(Conversations.Num());
}

void UConversationParticipantComponent::ServerNotifyExecuteTaskAndSideEffects(const FConversationNodeHandle& Handle)
{
    if (HasOwningClient())
    {
        Reflection::FParams Params(FindStaticFunction_ClientExecuteTaskAndSideEffects());
        if (Params.Set(L"Handle", Handle))
        {
            Params.Call(this);
        }
    }
}

void UConversationParticipantComponent::SendClientConversationMessage(const FConversationContext& Context, const FClientConversationMessagePayload& Payload)
{
    if (HasOwningClient())
    {
        int32_t Index = FindSentMessage(this);
        if (Index == INDEX_NONE)
        {
            Index = SentMessages.Add(FSentMessage{ FWeakObjectPtr(reinterpret_cast<const UObject*>(this)) });
        }
        SentMessages[Index].LastMessage = Payload;

        Reflection::FParams Params(FindStaticFunction_ClientUpdateConversation());
        if (Params.Set(L"Message", Payload))
        {
            Params.Call(this);
        }
    }
}

void UConversationParticipantComponent::SendClientUpdatedChoices(const FConversationContext& Context, const TArray<FClientConversationOptionEntry>& Options)
{
    const int32_t Index = FindSentMessage(this);
    if (Index == INDEX_NONE || !Context.ActiveConversation)
    {
        return;
    }
    FClientConversationMessagePayload Payload = SentMessages[Index].LastMessage;
    Payload.Options = Options;
    Payload.Participants = Context.ActiveConversation->Participants;
    SendClientConversationMessage(Context, Payload);
}

void UConversationParticipantComponent::ServerAdvanceConversation_ImplementationHK(UConversationParticipantComponent* Component, const FAdvanceConversationRequest& InChoicePicked)
{
    UConversationInstance* const Conversation = Component->Auth_CurrentConversation;
    if (!Conversation)
    {
        return;
    }
    if (UFortPlayerConversationComponent::StaticClass() && Component->IsA<UFortPlayerConversationComponent>()
        && !static_cast<UFortPlayerConversationComponent*>(Component)->CanServerAdvanceConversation())
    {
        UE_LOG(LogConversationParticipant, Log, TEXT("%s can't go on with the conversation from where it is, it ends"), *GetNameSafe(reinterpret_cast<const UObject*>(Component->GetOwner())));
        Conversation->ServerAbortConversation();
        return;
    }
    Conversation->ServerAdvanceConversation(InChoicePicked);
}

void UConversationParticipantComponent::HookVTables()
{
    UFunction* const Function = FindStaticFunction_ServerAdvanceConversation();
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    for (UClass* const Class : { StaticClass(), UFortPlayerConversationComponent::StaticClass() })
    {
        UObject* const Default = Class ? Class->GetDefaultObject() : nullptr;
        if (Index < 0 || !Default || !Finder::IsStubFunction((*reinterpret_cast<uintptr_t**>(Default))[Index]))
        {
            UE_LOG(LogConversationParticipant, Warning, TEXT("Finder: ServerAdvanceConversation_Implementation isn't stripped where it is expected (slot %d), left alone"), Index);
            continue;
        }
        Hooks::SwapVTable(L"UConversationParticipantComponent::ServerAdvanceConversation_Implementation", *reinterpret_cast<void***>(Default), Index,
            reinterpret_cast<void*>(&ServerAdvanceConversation_ImplementationHK));
    }
    UFortPlayerConversationComponent::HookVTable();
}
