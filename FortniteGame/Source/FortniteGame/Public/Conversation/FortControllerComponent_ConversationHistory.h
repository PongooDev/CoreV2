#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "GameplayTagContainer.h"

class AFortPlayerController;

// Whom a player has talked to (from 16.00; the FortniteConversation plugin puts it on the controller). Server only: the build
// keeps the readers (UFortControllerRequirement_IsFirstEverConversationWithNPC and _CheckNPCMatchConversationCount, which choose
// a character's greeting) and nothing that writes it.
class UFortControllerComponent_ConversationHistory : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_ConversationHistory, FortniteGame)

public:
    // Null where the build has none.
    static UFortControllerComponent_ConversationHistory* Get(const AFortPlayerController* Controller);

    // Core's name: a talk with the character begins. True for their first of the match.
    bool OnConversationStarted(const FGameplayTag& Character, bool bFirstEver);
};
