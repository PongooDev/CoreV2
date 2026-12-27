#include "pch.h"
#include "FortPlayerConversationComponent.h"
#include "ConversationInstance.h"
#include "Finder.h"
#include "Hooks.h"
#include "UObject/Class.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerConversation)

// The client asks when the player leaves AbortConversationRange (the component's own tick, 15.00 0x9E8220) or closes the talk.
void UFortPlayerConversationComponent::RequestServerAbortConversation_ImplementationHK(UFortPlayerConversationComponent* Component)
{
    if (UConversationInstance* const Conversation = Component->Auth_CurrentConversation)
    {
        Conversation->ServerAbortConversation();
    }
}

void UFortPlayerConversationComponent::HookVTable()
{
    UFunction* const Function = StaticClass() ? FindStaticFunction_RequestServerAbortConversation() : nullptr;
    const int32_t Index = Function ? Finder::ImplementationIndex(Function) : -1;
    UObject* const Default = Index > 0 ? StaticClass()->GetDefaultObject() : nullptr;
    if (!Default || !Finder::IsStubFunction((*reinterpret_cast<uintptr_t**>(Default))[Index]))
    {
        UE_LOG(LogFortPlayerConversation, Warning, TEXT("Finder: RequestServerAbortConversation_Implementation isn't stripped where it is expected (slot %d), left alone"), Index);
        return;
    }
    Hooks::SwapVTable(L"UFortPlayerConversationComponent::RequestServerAbortConversation_Implementation", *reinterpret_cast<void***>(Default), Index,
        reinterpret_cast<void*>(&RequestServerAbortConversation_ImplementationHK));
}
