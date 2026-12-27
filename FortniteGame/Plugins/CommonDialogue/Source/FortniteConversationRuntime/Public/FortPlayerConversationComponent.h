#pragma once

#include "ConversationParticipantComponent.h"

class AController;

// On the player controller.
class UFortPlayerConversationComponent : public UConversationParticipantComponent
{
    DefineUnrealClass(UFortPlayerConversationComponent, FortniteConversationRuntime)
    DefineUFunction(RequestServerAbortConversation)

public:
    DefineOptionalUProperty(float, AbortConversationRange)
    static bool HasAbortConversationRange() { return Member_AbortConversationRange.IsAvailable(); }

    // The talk of a player who leaves, dies or is knocked. Nothing on a build without conversations.
    static void ServerAbortConversation(AController* Player);
    // Whether the player may still choose: on their feet, and near the character.
    bool CanServerAdvanceConversation() const;

    static void HookVTable();

private:
    static void RequestServerAbortConversation_ImplementationHK(UFortPlayerConversationComponent* Component);
};
