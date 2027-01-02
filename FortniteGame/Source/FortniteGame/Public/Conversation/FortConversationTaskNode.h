#pragma once

#include "ConversationNode.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"

class AActor;
class AFortPlayerController;
class AFortPlayerPawn;
class UFortItemDefinition;
class UFortMontageItemDefinitionBase;
class UFortNPCConversationParticipantComponent;
class UFortWeaponItemDefinition;

// Fortnite's steps of a talk (from 15.00). What a step costs and shows the client is the build's own; what it does is
// stripped (every ExecuteTaskNode_Implementation only hands back an empty result, 15.00 CL-14835335 0x2465C90, 0x2465CB0).
class UFortConversationTaskNode : public UConversationTaskNode
{
    DefineUnrealClass(UFortConversationTaskNode, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, NodeTags)

    // The build's own virtuals.
    void GatherStaticExtraData(const FConversationContext& Context, TArray<FConversationNodeParameterPair>& InOutExtraData) const;
    bool HasPreviewData(const FConversationContext& Context, const FClientConversationOptionEntry& PreviewedChoice) const;
    void FillPreviewData(const FConversationContext& Context, const FClientConversationOptionEntry& PreviewedChoice, TArray<FConversationNodeParameterPair>& InOutExtraData) const;

    // Every service below and the choice that shows what is behind it.
    static void HookVTables();
};

// A choice that leads to a service: it shows the service's price and whether it can be had.
class UFortConversationChoiceWithPreviewNode : public UConversationSubNode
{
    DefineUnrealClass(UFortConversationChoiceWithPreviewNode, FortniteGame)

public:
    static bool GenerateChoiceHK(const UFortConversationChoiceWithPreviewNode* Node, const FConversationContext& Context, FClientConversationOptionEntry& ChoiceEntry);
    static inline void (*GenerateChoiceOG)(const UFortConversationChoiceWithPreviewNode*, const FConversationContext&, FClientConversationOptionEntry&) = nullptr;
};

class UFortConversationTaskNode_Service : public UFortConversationTaskNode
{
    DefineUnrealClass(UFortConversationTaskNode_Service, FortniteGame)

public:
    // Unset without a price in the node's PricingTables.
    TOptional<int32_t> FindServicePrice(FName RowName, int32_t Level) const;
};

class UFortConversationTaskNode_SellItem : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_SellItem, FortniteGame)

public:
    // Counted from 1.
    DefineUProperty(int32_t, SellSlot)
    DefineUProperty(FText, BuyTextFormat)
    DefineUProperty(FText, SoldOutTextFormat)
    DefineOptionalUProperty(UFortMontageItemDefinitionBase*, ExpensivePurchaseEmote)

    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
    EConversationRequirementResult IsRequirementSatisfied_Implementation(const FConversationContext& Context) const;
    void GatherDynamicChoices(FConversationBranchPointBuilder& BranchBuilder, const FConversationContext& Context) const;

private:
    // What the slot sells for the rest of the match. Epic's is the talk's task memory; Core keeps it by character.
    struct FConversationSellTaskMemory* GetSellingData(const FConversationContext& Context) const;
    TOptional<int32_t> GetPrice(const FConversationSellTaskMemory& SellingData) const;
    void PlayExpensivePurchaseEmote(const FConversationSellTaskMemory& SellingData) const;
};

class UFortConversationTaskNode_UpgradeItem : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_UpgradeItem, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

class UFortConversationTaskNode_HireNPC : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_HireNPC, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

// An ability for bars (from 16.00): RiftToGo and PropDisguise, whose price row, tag and event name are their constructors'.
class UFortConversationTaskNode_ApplyAbility : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_ApplyAbility, FortniteGame)

public:
    DefineUProperty(UClass*, GrantedAbility)
    DefineUProperty(int32_t, Level)
    DefineUProperty(bool, bActivateImmediatelyOnGranting)
    DefineUProperty(FGameplayTag, ServiceGameplayTag)
    DefineUProperty(FName, PricingKey)
    static bool HasGrantedAbility()
    {
        return StaticClass() && Member_GrantedAbility.IsAvailable() && Member_Level.IsAvailable() && Member_bActivateImmediatelyOnGranting.IsAvailable() && Member_ServiceGameplayTag.IsAvailable() && Member_PricingKey.IsAvailable();
    }

    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

class UFortConversationTaskNode_RiftToGo : public UFortConversationTaskNode_ApplyAbility
{
    DefineUnrealClass(UFortConversationTaskNode_RiftToGo, FortniteGame)
};

class UFortConversationTaskNode_PropDisguise : public UFortConversationTaskNode_ApplyAbility
{
    DefineUnrealClass(UFortConversationTaskNode_PropDisguise, FortniteGame)
};

// The storm circle after the next (from 16.00).
class UFortConversationTaskNode_ShowFutureStormCircle : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_ShowFutureStormCircle, FortniteGame)

public:
    DefineUProperty(UClass*, GrantedAbility)
    DefineUProperty(int32_t, Level)
    static bool HasGrantedAbility() { return StaticClass() && Member_GrantedAbility.IsAvailable() && Member_Level.IsAvailable(); }

    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

// The first step of every character's talk in 16.00: it may give the player something. 16.30 (CL-16163563) has no talk with it, 16.40
// (CL-16218553) only Printer's: UFortNPCConversationParticipantComponent::bTriggerGiftOnFirstConversationEnabled.
class UFortConversationTaskNode_GiveGift : public UFortConversationTaskNode
{
    DefineUnrealClass(UFortConversationTaskNode_GiveGift, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
    // Core's name: the gift of the talk's character, once for each player in a match.
    static void GiveGift(const FConversationContext& Context);
};

// Makes a disguised character show who it is (16.30). No price: the requirement (intact, 0x2E96710) and CashPricing have none.
class UFortConversationTaskNode_RevealDisguise : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_RevealDisguise, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

class UFortConversationTaskNode_DuelNPC : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_DuelNPC, FortniteGame)

public:
    // From 16.00: a TSoftClassPtr<UFortGameplayAbility_ObserveDuels> (GA_DuelObserver_C), the duel's banner.
    DefineUProperty(TAssetSubclassOf<UClass>, DuelObserverAbility)

    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

class UFortConversationTaskNode_GrantQuest : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_GrantQuest, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;

private:
    UFortItemDefinition* GetQuest(const FConversationContext& Context) const;
};

class UFortConversationTaskNode_GrantSlottedQuest : public UFortConversationTaskNode_GrantQuest
{
    DefineUnrealClass(UFortConversationTaskNode_GrantSlottedQuest, FortniteGame)

public:
    DefineUProperty(int32_t, QuestSlot)
    DefineUProperty(bool, bGrantQuestToSquad)
};

class UFortConversationTaskNode_GrantStaticQuest : public UFortConversationTaskNode_GrantQuest
{
    DefineUnrealClass(UFortConversationTaskNode_GrantStaticQuest, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, QuestToGrantPtr)
};

// The player hands in the quest whose only objective left is this (from 16.00, first used by 16.10's Spire quests).
class UFortConversationTaskNode_TurnInQuest : public UFortConversationTaskNode
{
    DefineUnrealClass(UFortConversationTaskNode_TurnInQuest, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;
};

// Intel: a price and what it finds.
struct FFindActorByClassData
{
    DefineUnrealStruct(FFindActorByClassData, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, ShowToSquad)
    DefineUStructProperty(FScalableFloat, ShowMarkerDetails)
    DefineUStructProperty(FScalableFloat, Price)
    DefineUStructProperty(FScalableFloat, Rarity)
};

class UFortConversationTaskNode_FindActorByClass : public UFortConversationTaskNode_Service
{
    DefineUnrealClass(UFortConversationTaskNode_FindActorByClass, FortniteGame)

public:
    FConversationTaskResult ExecuteTaskNode_Implementation(const FConversationContext& Context) const;

private:
    // The build's own.
    TArray<AActor*> GetFoundActors(const FConversationContext& Context, FFindActorByClassData& OutFilterData) const;
};
