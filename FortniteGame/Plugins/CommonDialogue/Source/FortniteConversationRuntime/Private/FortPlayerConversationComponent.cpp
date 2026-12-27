#include "pch.h"
#include "FortPlayerConversationComponent.h"
#include "ConversationContext.h"
#include "ConversationInstance.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerConversation)

void UFortPlayerConversationComponent::ServerAbortConversation(AController* Player)
{
    const UConversationParticipantComponent* const Participant = UConversationContextHelpers::FindConversationComponent(reinterpret_cast<AActor*>(Player));
    if (UConversationInstance* const Conversation = Participant ? static_cast<UConversationInstance*>(Participant->Auth_CurrentConversation) : nullptr)
    {
        Conversation->ServerAbortConversation();
    }
}

// Best guess: the build only measures the range on the player's own client (its tick, 15.00 CL-14835335 0x9E8220, waits for
// what the client's branch of OnEnterConversationState, 0x9E7110, sets), and from where the player stood as the talk began.
bool UFortPlayerConversationComponent::CanServerAdvanceConversation() const
{
    const AController* const Player = Cast<AController>(reinterpret_cast<UObject*>(GetOwner()));
    const AFortPawn* const Pawn = Player ? Cast<AFortPawn>(reinterpret_cast<UObject*>(Player->GetPawn())) : nullptr;
    const UConversationInstance* const Conversation = Auth_CurrentConversation;
    if (!Pawn || Pawn->bIsDying || Pawn->bIsDBNO || !Conversation)
    {
        return false;
    }
    if (!HasAbortConversationRange())
    {
        return true;
    }
    // How far from the character a talk can begin, and what the player has walked by the time the server hears of it.
    constexpr float Margin = 500.0f;
    const float Range = AbortConversationRange + Margin;
    const FVector Location = Pawn->GetTransform().GetLocation();
    for (const FConversationParticipantEntry& Entry : Conversation->Participants.List)
    {
        if (Entry.Actor && Entry.GetParticipantComponent() != this && (Entry.Actor->GetTransform().GetLocation() - Location).Size() > Range)
        {
            return false;
        }
    }
    return true;
}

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
