#pragma once

#include "ConversationParticipantComponent.h"
#include "GameplayTagContainer.h"
#include "Items/FortTandemCharacterData.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class AFortAthenaAIBotController;
class AFortPawn;
class AFortPlayerPawn;
class UDataTable;
class UFortQuestItemDefinition;

// The rows of the characters' tables: which services, sales and quests each can have.
struct FNPCDynamicServiceRow
{
    DefineUnrealStruct(FNPCDynamicServiceRow, FortniteGame)

public:
    DefineUProperty(FGameplayTag, NPC)
    DefineUProperty(float, Chance)
    DefineUProperty(FGameplayTag, ServiceTag)
    DefineUProperty(int32_t, Priority)
};

struct FNPCSaleInventoryRow
{
    DefineUnrealStruct(FNPCSaleInventoryRow, FortniteGame)

public:
    DefineUProperty(FGameplayTag, NPC)
    DefineUProperty(FName, LootTier)
    DefineUProperty(int32_t, LootLevel)
    DefineUProperty(FGameplayTagContainer, LootTags)
    DefineUProperty(int32_t, Priority)
};

struct FNPCQuestRow
{
    DefineUnrealStruct(FNPCQuestRow, FortniteGame)

public:
    DefineUProperty(FGameplayTag, NPC)
    DefineUProperty(TAssetPtr<UObject>, Quest)
    DefineUProperty(float, Weight)
};

// A character's part in talks. The AI spawner's conversation data makes it, with the tables and the character on it.
class UFortNPCConversationParticipantComponent : public UConversationParticipantComponent
{
    DefineUnrealClass(UFortNPCConversationParticipantComponent, FortniteGame)
    DefineUFunction(OnBotControllerAlertLevelChanged)
    DefineUFunction(OnBotControllerDBNOStatusChanged)

public:
    // UFortNonPlayerConversationParticipantComponent's.
    DefineUProperty(FGameplayTag, ConversationEntryTag)
    DefineUProperty(UDataTable*, SalesInventory)
    DefineUProperty(UDataTable*, Services)
    DefineUProperty(UDataTable*, Quests)
    DefineUProperty(int32_t, MaxServices)
    DefineUProperty(UFortTandemCharacterData*, CharacterData)
    DefineUStructArrayProperty(FNPCSaleInventoryRow, SupportedSales)
    DefineUProperty(FGameplayTagContainer, SupportedServices)
    DefineUProperty(TArray<FSoftObjectPtr>, SupportedQuests)
    DefineUProperty(AFortAthenaAIBotController*, BotControllerOwner)
    DefineUProperty(AFortPlayerPawn*, PlayerPawnOwner)
    DefineUProperty(bool, bCanStartConversation)
    DefineUProperty(bool, bConversationModeActive)

    // Core's name: the character of a talk; null when it isn't with one.
    static UFortNPCConversationParticipantComponent* Get(const FConversationContext& Context);
    // An empty tag is no condition.
    bool IsServiceSupported(const FGameplayTag& ServiceTag) const;
    // Core's name: the quest of a slot, counted from 1; null without one.
    UFortQuestItemDefinition* GetSupportedQuest(int32_t QuestSlot) const;

    // Core's name: the character talks to somebody, or to nobody any more.
    void SetConversationModeActive(bool bActive);
    // Core's name: a player begins to talk to the character.
    void OnConversationStarted(UConversationInstance* Conversation);
    // Core's name: a character's bot is configured, with its pawn possessed. Nothing for any other bot.
    static void OnBotConfigured(AFortAthenaAIBotController* BotController);
    // The two natives Core adds to the class.
    static void HookNatives();

private:
    // Core's name.
    void SetBotControllerOwner(AFortAthenaAIBotController* BotController, AFortPawn* Pawn);
    // Core's name: rolls the character's services, sales and quests of this match off its tables.
    void RollOffers();
    void ServerAbortConversations();

    DECLARE_FUNCTION(execServerAbortIfUnavailable);
    DECLARE_FUNCTION(execOnPlayerPawnOwnerDied);
};
