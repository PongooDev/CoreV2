#pragma once

#include "Abilities/FortGameplayAbility.h"
#include "GameplayTagContainer.h"
#include "UObject/Stack.h"

class AFortPlayerStateAthena;
class UFortPlayerStateComponent_Quests;

// What the hunter, the hunted player and the protectors of a bounty have while it runs (GA_QuestBountyHunter, from 15.00).
class UFortPlayerBountyGameplayAbility : public UFortGameplayAbility
{
    DefineUnrealClass(UFortPlayerBountyGameplayAbility, FortniteGame)
    // From 15.20.
    DefineUFunction(SpectatorShowUrgentQuestMessage)
    DefineUFunction(SpectatorCompleteUrgentQuest)
    DefineUFunction(SpectatorFailUrgentQuest)

public:
    static void HookNatives();

private:
    // The player state of the ability's player and its quests component. False without either.
    bool GetSpectated(AFortPlayerStateAthena*& OutPlayerState, UFortPlayerStateComponent_Quests*& OutQuestsComponent) const;

    DECLARE_FUNCTION(execSpectatorShowUrgentQuestMessage);
    DECLARE_FUNCTION(execSpectatorCompleteUrgentQuest);
    DECLARE_FUNCTION(execSpectatorFailUrgentQuest);
};
