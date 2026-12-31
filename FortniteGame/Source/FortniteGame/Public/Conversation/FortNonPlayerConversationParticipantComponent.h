#pragma once

#include "ConversationParticipantComponent.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class AFortPlayerPawn;

// Somebody or something a player can talk to: the tags its talks start with.
class UFortNonPlayerConversationParticipantComponent : public UConversationParticipantComponent
{
    DefineUnrealClass(UFortNonPlayerConversationParticipantComponent, FortniteGame)
    DefineUFunction(CanStartConversationWith)
    DefineUFunction(StartConversation)

public:
    DefineUProperty(FGameplayTag, ConversationEntryTag)
    DefineUProperty(FGameplayTag, InteractorParticipantTag)
    DefineUProperty(FGameplayTag, SelfParticipantTag)

    static bool HasConversationEntryTag() { return Member_ConversationEntryTag.IsAvailable(); }
    bool CanStartConversationWith(AFortPlayerController* PlayerController);
    // From 16.00.
    void StartConversation(FGameplayTag InConversationEntryTag, AActor* Instigator, AActor* Target);

    // 16.00: StartConversation's native, and the interactions' talks, whose empty UConversationLibrary::StartConversation is
    // inlined away. False where the build isn't like that.
    static bool HookNatives();

private:
    DECLARE_FUNCTION(execStartConversation);
    static bool PawnCanStartConversationCall(AFortPlayerPawn* Pawn, AFortPlayerController* PlayerController, UFortNonPlayerConversationParticipantComponent** OutComponent);
    static bool BuildingCanStartConversationCall(UFortNonPlayerConversationParticipantComponent* Component, AFortPlayerController* PlayerController);
};
