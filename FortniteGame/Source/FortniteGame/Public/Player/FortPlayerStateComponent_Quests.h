#pragma once

#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "UObject/ScriptDelegates.h"

class AFortPlayerStateAthena;

// What others may know of a player's quests (from 15.20): the bounty they run, for whoever spectates them, and whether a bounty
// is on them, for a bot, which has no quests of its own.
class UFortPlayerStateComponent_Quests : public UActorComponent
{
    DefineUnrealClass(UFortPlayerStateComponent_Quests, FortniteGame)
    DefineUFunction(ClientSpectatorShowUrgentQuestEntry)
    DefineUFunction(ClientSpectatorShowUrgentQuestMessage)
    DefineUFunction(ClientSpectatorCompleteUrgentQuestMessage)
    DefineUFunction(ClientSpectatorFailUrgentQuestMessage)
    DefineUFunction(HandleNoLongerTargetingBotUrgentQuest)

public:
    // The hunter's CleanupBountyHunter broadcasts it for a bot. Not reflected; null where the build has none.
    FMulticastScriptDelegate* GetOnNoLongerTargetingBotUrgentQuest() const;

    // Core's name. Null where the build has none.
    static UFortPlayerStateComponent_Quests* Get(const AFortPlayerStateAthena* PlayerState);

    // UrgentQuestData is a FUrgentQuestData.
    void SpectatorShowUrgentQuestMessage(AFortPlayerStateAthena* ViewTargetPlayerState, const void* UrgentQuestData);
    void SpectatorCompleteUrgentQuestMessage(const AFortPlayerStateAthena* ViewTargetPlayerState, const void* UrgentQuestData, const FGameplayTag& CompletedEventTag);
    void SpectatorFailUrgentQuestMessage(const AFortPlayerStateAthena* ViewTargetPlayerState, const void* UrgentQuestData, const FGameplayTag& FailedEventTag);

    // Core's names: a bounty on Target begins; Spectator, new to ViewTarget, gets the entries of their running quests.
    static void OnTargetedByBounty(AFortPlayerStateAthena* Target);
    static void OnBeginSpectating(const AFortPlayerStateAthena* Spectator, const AFortPlayerStateAthena* ViewTarget);
};
