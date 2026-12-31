#include "pch.h"
#include "Conversation/FortNonPlayerConversationParticipantComponent.h"
#include "ConversationLibrary.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortNonPlayerConversation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortNonPlayerConversation)

static int32_t CanStartConversationWithIndex = -1;
static bool (*PawnCanStartConversationOG)(AFortPlayerPawn*, AFortPlayerController*, UFortNonPlayerConversationParticipantComponent**) = nullptr;

bool UFortNonPlayerConversationParticipantComponent::CanStartConversationWith(AFortPlayerController* PlayerController)
{
    void** const VTable = *reinterpret_cast<void***>(this);
    return CanStartConversationWithIndex > 0
        && reinterpret_cast<bool (*)(UFortNonPlayerConversationParticipantComponent*, AFortPlayerController*)>(VTable[CanStartConversationWithIndex])(this, PlayerController);
}

void UFortNonPlayerConversationParticipantComponent::StartConversation(FGameplayTag InConversationEntryTag, AActor* Instigator, AActor* Target)
{
    UConversationLibrary::StartConversation(InConversationEntryTag, Instigator, InteractorParticipantTag, Target, SelfParticipantTag);
}

DEFINE_FUNCTION(UFortNonPlayerConversationParticipantComponent::execStartConversation)
{
    P_GET_STRUCT(FGameplayTag, Z_Param_InConversationEntryTag);
    P_GET_OBJECT(AActor, Z_Param_Instigator);
    P_GET_OBJECT(AActor, Z_Param_Target);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortNonPlayerConversationParticipantComponent*>(Context)->StartConversation(Z_Param_InConversationEntryTag, Z_Param_Instigator, Z_Param_Target);
    P_NATIVE_END;
}

// The last of AFortPlayerPawn::ServerOnAttemptInteract (16.00 0x49806E4, call 0x4980835): if CanStartConversation gives the
// character's component, the talk starts. The build still asks and drops the answer.
bool UFortNonPlayerConversationParticipantComponent::PawnCanStartConversationCall(AFortPlayerPawn* Pawn, AFortPlayerController* PlayerController, UFortNonPlayerConversationParticipantComponent** OutComponent)
{
    const bool bCanStart = PawnCanStartConversationOG(Pawn, PlayerController, OutComponent);
    if (UFortNonPlayerConversationParticipantComponent* const Component = bCanStart ? *OutComponent : nullptr)
    {
        Component->StartConversation(Component->ConversationEntryTag, reinterpret_cast<AActor*>(PlayerController), reinterpret_cast<AActor*>(Pawn));
    }
    return bCanStart;
}

// ABuildingGameplayActorConversationCompatible::ServerOnAttemptInteract's (16.00 0x44975E4, call 0x4497665), the same.
bool UFortNonPlayerConversationParticipantComponent::BuildingCanStartConversationCall(UFortNonPlayerConversationParticipantComponent* Component, AFortPlayerController* PlayerController)
{
    const bool bCanStart = Component->CanStartConversationWith(PlayerController);
    if (bCanStart)
    {
        Component->StartConversation(Component->ConversationEntryTag, reinterpret_cast<AActor*>(PlayerController), Component->GetOwner());
    }
    return bCanStart;
}

bool UFortNonPlayerConversationParticipantComponent::HookNatives()
{
    UFunction* const CanStart = StaticClass() ? FindStaticFunction_CanStartConversationWith() : nullptr;
    if (!CanStart || !Finder::HasColdPieces())
    {
        return false;
    }
    CanStartConversationWithIndex = Finder::ImplementationIndex(CanStart);
    if (UFunction* const Start = FindStaticFunction_StartConversation(); Start && Finder::ExecHasNoBody(Start))
    {
        Start->SetNativeFunc(&execStartConversation);
    }

    uint8_t* const PawnCall = Finder::ConversationInteractCall(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerPawn"), CanStartConversationWithIndex);
    uint8_t* const BuildingCall = Finder::ConversationInteractCall(FindObject<UClass>(nullptr, L"/Script/FortniteGame.BuildingGameplayActorConversationCompatible"), CanStartConversationWithIndex);
    if (PawnCall && *PawnCall == 0xE8)
    {
        PawnCanStartConversationOG = reinterpret_cast<decltype(PawnCanStartConversationOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(PawnCall), 1, 5));
        Hooks::RedirectCall(L"AFortPlayerPawn::ServerOnAttemptInteract -> UConversationLibrary::StartConversation", PawnCall, reinterpret_cast<void*>(&PawnCanStartConversationCall));
    }
    if (BuildingCall && *BuildingCall == 0xFF)
    {
        Hooks::RedirectCall(L"ABuildingGameplayActorConversationCompatible::ServerOnAttemptInteract -> UConversationLibrary::StartConversation", BuildingCall, reinterpret_cast<void*>(&BuildingCanStartConversationCall));
    }
    const auto Rva = [](const uint8_t* Address) { return Address ? reinterpret_cast<uintptr_t>(Address) - Finder::ImageBase() : 0; };
    UE_LOG(LogFortNonPlayerConversation, Log, TEXT("Finder: CanStartConversationWith is slot 0x%X, the interactions that ask it are at +0x%llX (characters) and +0x%llX (objects)"), CanStartConversationWithIndex,
        Rva(PawnCall), Rva(BuildingCall));
    return PawnCanStartConversationOG != nullptr;
}
