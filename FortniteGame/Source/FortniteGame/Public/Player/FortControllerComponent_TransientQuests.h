#pragma once

#include "GameplayTagContainer.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

class AFortPlayerController;
class AFortPlayerStateAthena;
class UFortItemDefinition;

// How near a hunter is to the hunted player (from 15.00).
class EPlayerBountyThreatLevel
{
    DefineUnrealEnum(EPlayerBountyThreatLevel, FortniteGame)
    DefineUEnumValue(Low)
    DefineUEnumValue(Medium)
    DefineUEnumValue(High)
};

// The quests a player gets in the match, from a character or a bounty, and the bounty they hunt, are hunted for or protect a
// squadmate from (from 15.00). Completing and failing a quest are the build's own.
class UFortControllerComponent_TransientQuests : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_TransientQuests, FortniteGame)
    DefineUFunction(ClientBroadcastOnPlayerBountyThreatLevelUpdated)

public:
    DefineUProperty(TArray<AFortPlayerStateAthena*>, TrackedBountyHunters)
    DefineUProperty(AFortPlayerStateAthena*, TrackedProtectorBountyTarget)
    DefineUProperty(AFortPlayerStateAthena*, TrackedHunterBountyTarget)

    // Core's name. Null where the build has no such quests, and for the AI's controllers.
    static UFortControllerComponent_TransientQuests* Get(const AFortPlayerController* PlayerController);

    // The build's own (15.00 CL-14835335 0x1FC0390): makes the quest, tells the client and gives the quest's abilities. Nothing for a
    // player without a pawn.
    void GrantTransientQuest(const UFortItemDefinition* QuestDefAthenaToGrant);

    // Core's names: the components of the player's squad, themselves included, who are still standing; and the player a bounty
    // of Hunter's would be on, null when there is none.
    static TArray<UFortControllerComponent_TransientQuests*> GetLivingSquadComponents(const AFortPlayerStateAthena* PlayerState);
    static AFortPlayerStateAthena* FindBountyTarget(const AFortPlayerStateAthena* Hunter, const FGameplayTagQuery& TargetFilter, float ChanceToBeHuman);

    // The hunted player's threat meter. The build's StopPlayerBountyThreatLevelUpdates, which the bounty's Blueprints call, ends it.
    void StartPlayerBountyThreatLevelUpdates(float MediumThreatRange, float HighThreatRange, float RefreshRate);

private:
    uint8_t UpdatePlayerBountyThreatLevel(float MediumThreatRange, float HighThreatRange) const;
    void ClientBroadcastOnPlayerBountyThreatLevelUpdated(uint8_t NewPlayerBountyThreatLevel);
};
