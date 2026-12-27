#pragma once

#include "ConversationContext.h"
#include "Reflection.h"
#include "UObject/Object.h"

class AActor;
class AFortPlayerController;
class UConversationParticipantComponent;

// Who takes part in a talk (from 15.00). Intact.
class UFortConversationContextLibrary : public UObject
{
    DefineUnrealClass(UFortConversationContextLibrary, FortniteGame)
    DefineUFunction(GetParticipantActorNPC)
    DefineUFunction(GetParticipantComponentNPC)
    DefineUFunction(GetParticipantPlayerController)

public:
    static AActor* GetParticipantActorNPC(const FConversationContext& Context);
    static UConversationParticipantComponent* GetParticipantComponentNPC(const FConversationContext& Context);
    static AFortPlayerController* GetParticipantPlayerController(const FConversationContext& Context);
};
