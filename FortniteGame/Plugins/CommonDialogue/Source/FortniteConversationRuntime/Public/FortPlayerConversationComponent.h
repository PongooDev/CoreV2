#pragma once

#include "ConversationParticipantComponent.h"

// On the player controller.
class UFortPlayerConversationComponent : public UConversationParticipantComponent
{
    DefineUnrealClass(UFortPlayerConversationComponent, FortniteConversationRuntime)
    DefineUFunction(RequestServerAbortConversation)

public:
    static void HookVTable();

private:
    static void RequestServerAbortConversation_ImplementationHK(UFortPlayerConversationComponent* Component);
};
