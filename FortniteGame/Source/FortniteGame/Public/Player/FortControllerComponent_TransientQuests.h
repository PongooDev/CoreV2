#pragma once

#include "GameplayTagContainer.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"

class AFortPlayerController;
class AFortPlayerStateAthena;
class UAbilitySystemComponent;
class UFortAbilitySet;
class UFortItemDefinition;
class UFortTandemCharacterData;

// How near a hunter is to the hunted player (from 15.00).
class EPlayerBountyThreatLevel
{
    DefineUnrealEnum(EPlayerBountyThreatLevel, FortniteGame)
    DefineUEnumValue(Low)
    DefineUEnumValue(Medium)
    DefineUEnumValue(High)
};

// A quest that runs against the clock, as the HUD shows it (from 15.20).
struct FUrgentQuestData
{
    DefineUnrealStruct(FUrgentQuestData, FortniteGame)
    DefineUProperty(FGameplayTag, EventTag)
};

// The quests a player gets in the match, from a character or a bounty, and the bounty they hunt, are hunted for or protect a
// squadmate from (from 15.00). Completing and failing a quest are the build's own.
class UFortControllerComponent_TransientQuests : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_TransientQuests, FortniteGame)
    DefineUFunction(ClientBroadcastOnPlayerBountyThreatLevelUpdated)
    DefineUFunction(ClientSetBountyHunterNPCIcon)

public:
    DefineUProperty(TArray<AFortPlayerStateAthena*>, TrackedBountyHunters)
    // The player's quests that run against the clock (from 15.20).
    DefineUStructArrayProperty(FUrgentQuestData, ActiveUrgentQuests)
    static bool HasActiveUrgentQuests() { return Member_ActiveUrgentQuests.IsAvailable(); }
    DefineUProperty(AFortPlayerStateAthena*, TrackedProtectorBountyTarget)
    DefineUProperty(AFortPlayerStateAthena*, TrackedHunterBountyTarget)
    // From 15.30: who of the squad took the bounty, and for Mando's Bounty's card (bShowBountyPriceAndDistance) what the target is
    // worth and how far they are, in metres: the card prints the number as it comes, or "----" for a negative one (15.30 CL-15341163 0x5A1D310).
    DefineUProperty(AFortPlayerStateAthena*, TrackedPrimaryHunter)
    DefineUProperty(int32_t, TrackedHunterBountyTargetPrice)
    DefineUProperty(int32_t, TrackedHunterBountyTargetDistance)

    // Core's name: whom this player hunts, before they get the quest, whose ability reads it.
    void SetTrackedHunterBountyTarget(AFortPlayerStateAthena* Target, AFortPlayerStateAthena* PrimaryHunter, int32_t Price, float RefreshRate);

    // Core's name. Null where the build has no such quests, and for the AI's controllers.
    static UFortControllerComponent_TransientQuests* Get(const AFortPlayerController* PlayerController);

    // Core's name: the character who gives the quest; null for a bounty's.
    static const UFortTandemCharacterData* GetCharacterOf(const UFortItemDefinition* QuestDefAthena);

    // The build's own (15.00 CL-14835335 0x1FC0390): makes the quest, tells the client and gives the quest's abilities. Nothing for a
    // player without a pawn.
    void GrantTransientQuest(const UFortItemDefinition* QuestDefAthenaToGrant);
    // The build's own was found (Finder::GrantTransientQuest, once).
    static bool CanGrantTransientQuest();

    // Core's name: the abilities of an active quest of the match for a pawn that has them no more (they went with the last one).
    // A bounty doesn't start over, so it has failed.
    void RestoreQuestAbility(const UFortItemDefinition* QuestDefAthena, const UFortAbilitySet* AbilitySet, UAbilitySystemComponent* AbilitySystem);

    // Core's names: the components of the player's squad, themselves included, who are still standing; and the player a bounty
    // of Hunter's would be on, null when there is none. NumberOfPlayersToSelectFrom is 0 where the build only has a chance.
    static TArray<UFortControllerComponent_TransientQuests*> GetLivingSquadComponents(const AFortPlayerStateAthena* PlayerState);
    static AFortPlayerStateAthena* FindBountyTarget(const AFortPlayerStateAthena* Hunter, const FGameplayTagQuery& TargetFilter, float ChanceToBeHuman, int32_t NumberOfPlayersToSelectFrom);

    // From 15.30: the picture of the character who gave the bounty, for the hunter's notice (21.40: UFortNotificationEntry_Quest::UpdateSourceIcon).
    void SetBountyHunterNPCIcon(const FSoftObjectPtr& NPCIcon);

    // The hunted player's threat meter. The build's StopPlayerBountyThreatLevelUpdates, which the bounty's Blueprints call, ends it.
    void StartPlayerBountyThreatLevelUpdates(float MediumThreatRange, float HighThreatRange, float RefreshRate);

private:
    void UpdateTrackedHunterBountyTargetDistance();
    uint8_t UpdatePlayerBountyThreatLevel(float MediumThreatRange, float HighThreatRange) const;
    void ClientBroadcastOnPlayerBountyThreatLevelUpdated(uint8_t NewPlayerBountyThreatLevel);
};
