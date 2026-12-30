#pragma once

#include "ConversationNode.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Items/FortItemDefinition.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AFortPlayerControllerAthena;
class AFortPlayerStateAthena;

// The bounty a character or a bounty board offers (from 15.00).
class UFortConversationTaskNode_GrantPlayerBounty : public UConversationTaskNode
{
    DefineUnrealClass(UFortConversationTaskNode_GrantPlayerBounty, FortniteGame)

public:
    // The hunters' (UFortConversationTaskNode_GrantStaticQuest's), the hunted player's and the ones of that player's squad.
    DefineUProperty(TAssetPtr<UFortItemDefinition>, QuestToGrantPtr)
    DefineUProperty(TAssetPtr<UFortItemDefinition>, TargetQuestToGrantPtr)
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ProtectorQuestToGrantPtr)
    DefineUProperty(FGameplayTagQuery, TargetFilter)
    // ChanceToBeHuman until 15.10, NumberOfPlayersToSelectFrom from 15.20.
    DefineUStructProperty(FScalableFloat, ChanceToBeHuman)
    DefineUStructProperty(FScalableFloat, NumberOfPlayersToSelectFrom)
    DefineUStructProperty(FScalableFloat, MediumThreatRange)
    DefineUStructProperty(FScalableFloat, HighThreatRange)
    DefineUStructProperty(FScalableFloat, ThreatRefreshRate)
    // What it costs: Price's curve at Rarity.
    DefineUStructProperty(FScalableFloat, Price)
    DefineUStructProperty(FScalableFloat, Rarity)

    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;

    // Core's name: starts the bounty for Hunter's squad. BountyGiver is the character or the board they talk to. False, with
    // nothing started, when the squad has one already or there is nobody to hunt.
    bool GrantPlayerBounty(AFortPlayerControllerAthena* Hunter, AActor* BountyGiver) const;

    // Core's name: the player this bounty would be on, null when there is none.
    AFortPlayerStateAthena* FindBountyTarget(const AFortPlayerStateAthena* Hunter) const;
};
