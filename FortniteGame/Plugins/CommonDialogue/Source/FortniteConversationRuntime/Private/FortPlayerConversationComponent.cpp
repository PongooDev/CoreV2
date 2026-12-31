#include "pch.h"
#include "FortPlayerConversationComponent.h"
#include "ConversationContext.h"
#include "ConversationInstance.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortPlayerConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPlayerConversation)

UFortPlayerConversationComponent* UFortPlayerConversationComponent::Get(AController* Player)
{
    UConversationParticipantComponent* const Participant = UConversationContextHelpers::FindConversationComponent(reinterpret_cast<AActor*>(Player));
    return Participant && StaticClass() && Participant->IsA(StaticClass()) ? static_cast<UFortPlayerConversationComponent*>(Participant) : nullptr;
}

void UFortPlayerConversationComponent::ClientReceiveConversationGiftUINotification(const FString& ItemDefinitionPath, int32_t Count)
{
    // Epic's FConversationGiftUINotificationInfo (16.00 CL-15685441: 0x30 bytes).
    struct FConversationGiftUINotificationInfo
    {
        FSoftObjectPtr SoftItemPtr;
        int32_t Count = 0;
    };
    Reflection::FParams Params(FindStaticFunction_ClientReceiveConversationGiftUINotification());
    FConversationGiftUINotificationInfo Info;
    Info.SoftItemPtr.ObjectID.AssetPathName = FName(*ItemDefinitionPath);
    Info.Count = Count;
    if (Params.Set(L"ConversationGiftUINotification", Info))
    {
        Params.Call(this);
    }
}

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

// OnEnterConversationState and OnLeaveConversationState bind and unbind both on the server (21.40's BindExternalRefreshTriggers,
// UnbindExternalRefreshTriggers, 15.00 CL-14835335 0x9E5C80 and 0x9E8F80), and both bodies are stripped. Best guess at them: the
// upgrade on offer is the held weapon's, and what can be bought depends on the bars.
void UFortPlayerConversationComponent::HandleInventoryChanged()
{
    if (UConversationInstance* const Conversation = Auth_CurrentConversation)
    {
        Conversation->ServerRefreshConversationChoices();
    }
}

void UFortPlayerConversationComponent::HandleWaponEquipped(AFortWeapon* NewWeapon, AFortWeapon* PrevWeapon)
{
    if (UConversationInstance* const Conversation = Auth_CurrentConversation)
    {
        Conversation->ServerRefreshConversationChoices();
    }
}

void UFortPlayerConversationComponent::HandleInventoryChangedHK(UFortPlayerConversationComponent* Component)
{
    Component->HandleInventoryChanged();
}

DEFINE_FUNCTION(UFortPlayerConversationComponent::execHandleWaponEquipped)
{
    P_GET_OBJECT(AFortWeapon, Z_Param_NewWeapon);
    P_GET_OBJECT(AFortWeapon, Z_Param_PrevWeapon);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortPlayerConversationComponent*>(Context)->HandleWaponEquipped(Z_Param_NewWeapon, Z_Param_PrevWeapon);
    P_NATIVE_END;
}

void UFortPlayerConversationComponent::HookExternalRefreshTriggers()
{
    UFunction* const Equipped = FindStaticFunction_HandleWaponEquipped();
    if (!Equipped || !Natives::SharedEmptyFunction)
    {
        return;
    }
    const bool bNoBody = Finder::ExecHasNoBody(Equipped);
    if (!bNoBody && !Finder::StrippedCallIn(reinterpret_cast<uintptr_t>(Equipped->GetNativeFunc()), &Finder::IsStubFunction))
    {
        UE_LOG(LogFortPlayerConversation, Log, TEXT("Finder: UFortPlayerConversationComponent::HandleWaponEquipped is native in this build"));
        return;
    }
    Equipped->SetNativeFunc(&execHandleWaponEquipped);

    // The inventory's delegate is bound first, the weapon's (by its name, the address isn't used) after it.
    uintptr_t InventoryLea = 0;
    int32_t Leas = 0;
    for (const uintptr_t Reference : Finder::StringRefs(L"&UFortPlayerConversationComponent::HandleWaponEquipped"))
    {
        for (const uintptr_t Function : Finder::OwningFunctions(Reference))
        {
            for (const auto& [Site, Taken] : Finder::DecodedAddressesTaken(Function))
            {
                if (Taken == reinterpret_cast<uintptr_t>(Natives::SharedEmptyFunction))
                {
                    InventoryLea = InventoryLea == 0 || Site < InventoryLea ? Site : InventoryLea;
                    ++Leas;
                }
            }
        }
    }
    // 16.00 (CL-15685441, 0x3428298) binds the weapon's by its name alone.
    if (Leas != (bNoBody ? 1 : 2))
    {
        UE_LOG(LogFortPlayerConversation, Error, TEXT("Finder: BindExternalRefreshTriggers takes the shared empty function's address %d times, not %d, so a wheel doesn't follow the player's bars"), Leas, bNoBody ? 1 : 2);
        return;
    }
    Hooks::RedirectAddress(L"UFortPlayerConversationComponent::HandleInventoryChanged (BindExternalRefreshTriggers)", reinterpret_cast<uint8_t*>(InventoryLea), reinterpret_cast<void*>(&HandleInventoryChangedHK));
    UE_LOG(LogFortPlayerConversation, Log, TEXT("Finder: UFortPlayerConversationComponent::HandleInventoryChanged (0x%llX) and HandleWaponEquipped are stripped, restored"), InventoryLea - Finder::ImageBase());
}

void UFortPlayerConversationComponent::HookVTable()
{
    HookExternalRefreshTriggers();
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
