#pragma once

#include "Abilities/FortAbilitySet.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameplayTagContainer.h"
#include "ObjectLayout.h"
#include "StructArray.h"
#include "UObject/Object.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class EFortQuestObjectiveStatEvent
{
    DefineUnrealEnum(EFortQuestObjectiveStatEvent, FortniteGame)
    DefineUEnumValue(Kill)
    DefineUEnumValue(KillContribution)
    DefineUEnumValue(Damage)
    DefineUEnumValue(TeamKill)
    DefineUEnumValue(Build)
    DefineUEnumValue(BuildingEdit)
    DefineUEnumValue(BuildingRepair)
    DefineUEnumValue(BuildingUpgrade)
    DefineUEnumValue(Complete)
    DefineUEnumValue(Craft)
    DefineUEnumValue(Collect)
    DefineUEnumValue(Win)
    DefineUEnumValue(Interact)
    DefineUEnumValue(Destroy)
    DefineUEnumValue(Ability)
    DefineUEnumValue(WaveComplete)
    DefineUEnumValue(Custom)
    // 7.10 on (after Custom): what UFortQuestManager::SendComplexCustomStatEvent sends.
    DefineUEnumValue(ComplexCustom)
    DefineUEnumValue(Client)
    DefineUEnumValue(NumGameplayEvents)
    DefineUEnumValue(Acquire)
    DefineUEnumValue(Consume)
    DefineUEnumValue(OpenCardPack)
    DefineUEnumValue(PurchaseCardPack)
    DefineUEnumValue(Convert)
    DefineUEnumValue(Upgrade)
    DefineUEnumValue(QuestComplete)
    DefineUEnumValue(AssignWorker)
    DefineUEnumValue(CollectExpedition)
    DefineUEnumValue(CollectSuccessfulExpedition)
    DefineUEnumValue(HasItem)
    DefineUEnumValue(SlotInCollection)
    DefineUEnumValue(HasCompletedQuest)
    DefineUEnumValue(HasAssignedWorker)
    DefineUEnumValue(HasUpgraded)
    DefineUEnumValue(HasConverted)
    DefineUEnumValue(Max_None)
};

// 1.8: the sub game a quest manager belongs to (UFortRegisteredPlayerInfo::QuestManagers' key). Invalid asks for the
// current one (AFortPlayerController::GetQuestManager).
class ESubGame
{
    DefineUnrealEnum(ESubGame, FortniteGame)
    DefineUEnumValue(Campaign)
    DefineUEnumValue(Athena)
    DefineUEnumValue(Invalid)
};

class EFortQuestState
{
    DefineUnrealEnum(EFortQuestState, FortniteGame)
    DefineUEnumValue(Inactive)
    DefineUEnumValue(Active)
    DefineUEnumValue(Completed)
    DefineUEnumValue(Claimed)
};

struct FFortQuestEarnedBadgeData
{
    DefineUnrealStruct(FFortQuestEarnedBadgeData, FortniteGame)
    DefineUProperty(FString, TemplateId)
    DefineUProperty(int32_t, Count)
};

class AActor;
class AFortPawn;
class AFortPlayerController;
class APawn;
class UAbilitySystemComponent;
class UFortHero;
class UFortItemDefinition;
class UFortMcpProfileCampaign;
class UFortMcpProfileWorld;
class UFortQuestItemDefinition;

// What a quest manager's flush sends its profile as UpdateQuests' advance: an objective's BackendName and how far the
// stat events since the last flush moved it (a delta; the backend adds it to the objective's count).
struct FFortQuestObjectiveCompletion
{
    DefineUnrealStruct(FFortQuestObjectiveCompletion, FortniteGame)
    DefineUProperty(FString, StatName)
    DefineUProperty(int32_t, Count)
};

// One of a quest's objectives, as the quest item has it from its profile (the counts are the profile's).
class UFortQuestObjectiveInfo : public UObject
{
    DefineUnrealClass(UFortQuestObjectiveInfo, FortniteGame)

public:
    DefineUProperty(FName, BackendName)
    DefineUProperty(int32_t, AchievedCount)
    DefineUProperty(int32_t, RequiredCount)
};

class UFortQuestItem : public UObject
{
    DefineUnrealClass(UFortQuestItem, FortniteGame)

public:
    DefineUProperty(EFortQuestState, quest_state)
    DefineUProperty(TArray<UFortQuestObjectiveInfo*>, Objectives)
    // The stage the quest is at: only its objectives of that stage (or of every stage, -1) take stat events.
    DefineUProperty(int32_t, CurrentStage)

private:
    // The profile's count of each objective (BackendName). A TMap can't be copied, so it has no DefineUProperty accessors.
    static inline Reflection::FMemberInfo Member_CompletionCounts{ &StaticReflectionOwner, TEXT("CompletionCounts"), sizeof(TMap<FName, int32_t>), Reflection::EMemberKind::Value };

public:
    int32_t GetCompletionCount(FName BackendName)
    {
        if (!Member_CompletionCounts.IsAvailable())
        {
            return 0;
        }
        // 7.00's (UE 4.22) map elements are 0x14 bytes: its FName isn't 8-byte aligned.
        if (ObjectLayout::IsNameAligned4())
        {
            return Reflection::AccessMember<TMap<FPackedName, int32_t>>(this, Member_CompletionCounts).FindRef(FPackedName(BackendName));
        }
        return Reflection::AccessMember<TMap<FName, int32_t>>(this, Member_CompletionCounts).FindRef(BackendName);
    }

    // The quest's UFortQuestItemDefinition (UFortItem::GetItemDefinitionBP).
    UFortItemDefinition* GetQuestDefinition() const;
    static bool HasObjectives() { return Member_Objectives.IsAvailable(); }
};

class UFortQuestManager : public UObject
{
    DefineUnrealClass(UFortQuestManager, FortniteGame)
    DefineUFunction(EnableQuestStateLogging)
    DefineUProperty(bool, bDoQuestStateLogging)
    DefineUFunction(GetSourceAndContextTags)
    DefineUFunction(GetQuestWithDefinition)
    DefineUFunction(SendComplexCustomStatEvent)
    // 7.10's name for it (Epic's spelling; 7.20 has both).
    DefineUFunction(SendComplexCustomStatEven)
    // 8.00 on: sends the quest owner's client Client_DisplayQuestUpdate_Self, which shows the challenge toast.
    DefineUFunction(SelfCompletedUpdatedQuest)
    // 11.00: InitQuests binds it to the player controller's OnPlayerPawnPossessed (CL-9562734 +0x1BC5A90); its exec
    // (CL-9603448 +0x1E45FB0) reads the pawn and calls the shared empty function, so Core's native runs instead.
    DefineUFunction(InitializeQuestAbilities)

public:
    // The quests the manager's profile holds, as quest items (the server's copy for a player).
    DefineUProperty(TArray<UFortQuestItem*>, CurrentQuests)
    // The progress stat events made since the last flush, which the flush sends as UpdateQuests.
    DefineUStructArrayProperty(FFortQuestObjectiveCompletion, PendingChanges)
    // The account profile the progress goes to.
    DefineUProperty(FWeakObjectPtr, BoundProfile)
    // Broadcast at the end of UpdateQuests, which runs right after every InitQuests.
    DefineUProperty(FMulticastScriptDelegate, OnQuestsUpdated)
    // 11.00: the XP events of the match (CheckForXPTriggerOnStatEvent), which the player's registered XP component hears
    // (UFortPlayerControllerAthenaXPComponent::RegisterWithQuestManager).
    DefineUProperty(FMulticastScriptDelegate, OnObjectiveStatXPGranted)
    DefineUProperty(FMulticastScriptDelegate, OnXpValueDeltasUpdate)
    // 11.00: the ability sets of the current quests (UFortQuestItemDefinition::QuestAbilitySet) on the player's pawn.
    DefineUStructArrayProperty(FFortAbilitySetHandle, EquippedQuestAbilities)
    // 7.40 on (config, 5 seconds): how long the server let a player's hits add up before their Damage events.
    DefineUProperty(float, DamageEventFlushDelaySeconds)

    // 7.40 on, server: InitQuests' InitObjectivesAndRegister step (21.40's stat name) puts each quest in the lists of
    // the stat events its current objectives listen to; the native senders' listener check sends nothing for a type
    // whose list is empty. RegisterQuest adds one quest; RegisterCurrentQuests rebuilds the lists from CurrentQuests.
    void RegisterQuest(UFortQuestItem* Quest);
    void RegisterCurrentQuests();
    // The player's quest manager (AFortPlayerController::Possess): its lists now, and again after each InitQuests.
    void BindQuestsUpdated();
    static void HookNatives();
    // Server: the player's ability system, for the Damage events of what their pawn recorded (6.00 on, sent in the match from
    // 7.40) and the Ability event, once per ability system. Nothing where the build or Core lacks the parts.
    void BindDamageDone(UAbilitySystemComponent* AbilitySystem);
    void BindAbilityCommitted(UAbilitySystemComponent* AbilitySystem);
    // Whether one of the player's current quests has an objective for this event (the lists RegisterCurrentQuests fills).
    bool HasQuestsListeningTo(uint8_t Type) const;
    // Server (10.20 on): takes the equipped quest ability sets off and equips the QuestAbilitySet of each active current
    // quest on PlayerPawn's ability system: the alter ego styles' outfit challenges, "crouch near an enemy", "deal damage
    // after hiding", the Unfused carry/throw/destroy ones and the feats that need to know a recent bus jump or revive.
    void InitializeQuestAbilities(APawn* PlayerPawn);

    void GetSourceAndContextTags(FGameplayTagContainer& OutSourceTags, FGameplayTagContainer& OutContextTags);
    UFortQuestItem* GetQuestWithDefinition(UFortQuestItemDefinition* Definition);
    bool HasActiveQuest(UFortQuestItemDefinition* Definition);
    // Server, Battle Royale: whether stat events may move the challenges now, which they don't while the match is still
    // on the warmup island (#475).
    bool CanMakeQuestProgression() const;
    // 21.40's name (ProcessPendingStatEvents runs it before the pending progress is saved). Core's returns the progress it
    // held back, which the caller puts back once the rest is sent.
    TArray<TPair<FString, int32_t>> UpdateStatsForSingleMatchQuests();
    static bool HasCurrentQuests() { return Member_CurrentQuests.IsAvailable() && Member_PendingChanges.IsAvailable(); }
    static bool HasXPDelegates() { return Member_OnObjectiveStatXPGranted.IsAvailable() && Member_OnXpValueDeltasUpdate.IsAvailable(); }
    // Server ("cheat progressquest", #155): the objective of Quest moves Count on the way SendStatEventWithTags moves it
    // (1.9 0x8A5FB0): Count joins the manager's pending progress for the objective's BackendName, the flush sends it
    // to the profile as UpdateQuests at once, and the player's UpdatedObjectiveStats (replicated) shows the client the
    // objective's new count. Returns the objective's count afterwards, or -1 when this build can't send it.
    int32_t AdvanceObjective(AFortPlayerController* PlayerController, UFortQuestItem* Quest, UFortQuestObjectiveInfo* Objective, int32_t Count);
    void SendStatEvent(EFortQuestObjectiveStatEvent Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
    void SendItemStatEvent(EFortQuestObjectiveStatEvent Type, UFortItemDefinition* ItemDefinition, int32_t Count);
    // A stat event of the type named Type (looked up by name: older builds lack some), from the player's own source and
    // context tags with AdditionalSourceTags. Does nothing where the build has no such event.
    void SendNamedStatEvent(const wchar_t* Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& AdditionalSourceTags, int32_t Count, bool bFlush);
    // An actor's own gameplay tags (IGameplayTagAssetInterface::GetOwnedGameplayTags: a player pawn's Homebase.Class...),
    // as the game's senders give a target's.
    static void AppendOwnedGameplayTags(UObject* Actor, FGameplayTagContainer& Tags);
    // Damage a player did to an actor their pawn's OnDidDamage doesn't tell of, as HandlePawnDidDamage sends a pawn's (11.10's
    // Storm King weak points). Nothing where the build sends its Damage events itself, or for a dealer who is no player.
    static void SendDamageEventFor(AController* Dealer, AActor* DamagedActor, float Damage, AActor* DamageCauser);
    // The places the player's pawn stands in (Athena.Location.*), as the game's senders give the source's.
    void AppendLocationTags(FGameplayTagContainer& Tags) const;
    // 7.10 on (Final, BlueprintAuthorityOnly, Blueprint-callable; 7.10's SendComplexCustomStatEven): a ComplexCustom
    // stat event at TargetObject with TargetTags, from the player's own source tags and AdditionalSourceTags, in the player's context. 7.30 adds the
    // out parameters QuestActive and QuestCompleted. The build's native keeps only the tags' gathering (Core restores the
    // send, Hook).
    void SendComplexCustomStatEvent(UObject* TargetObject, const FGameplayTagContainer& AdditionalSourceTags, const FGameplayTagContainer& TargetTags, bool& QuestActive, bool& QuestCompleted, int32_t Count);
    void SendEndPrimaryMission(const FString& MatchmakingSessionId, const FString& MissionName, const FString& MissionStatus, TStructArray<FFortQuestEarnedBadgeData>& EarnedBadges, const TArray<FString>& EarnedItemCaches, int32_t DifficultyIncreaseTier, int32_t NumMissionPoints, bool bCriticalMatchBonus);
    // 5.21's EndMatch, which replaced EndPrimaryMission: the player's FAccountIdAndMatchEndData (EndPrimaryMission's data
    // and the score EarnScore sent) through the bound account profile.
    void SendEndMatch(const FString& MatchmakingSessionId, const FString& MissionName, const FString& MissionStatus, const FString& AccountId, TStructArray<FFortQuestEarnedBadgeData>& EarnedBadges, const TArray<FString>& EarnedItemCaches, int32_t DifficultyIncreaseTier, int32_t NumMissionPoints, int32_t TotalScore, bool bCriticalMatchBonus);

    // Saves Battle Royale's challenge progress (1.8), which the game keeps on the server, and sends the stat events on
    // builds that strip them (1.10: Finder::ResolveQuestStatEvents).
    static void Hook();

private:
    DECLARE_FUNCTION(execHandleQuestsUpdated);
    DECLARE_FUNCTION(execInitializeQuestAbilities);
    static void HookInitializeQuestAbilities();
    // EquippedQuestAbilities, or Core's own list for 10.20 to 10.40, whose quest manager reflects none.
    TStructArray<FFortAbilitySetHandle>& GetEquippedQuestAbilities();
    // 10.30 on: no Damage stat event is left (none of the stripped wrapper's calls sends one). Core's handler of the pawn's
    // OnDidDamage, bound as the pawn is possessed (InitializeQuestAbilities' trigger), sends it.
    void BindPawnDidDamage(APawn* PlayerPawn);
    void HandlePawnDidDamage(AActor* DamagedActor, float Damage, AActor* DamageCauser);
    // DamageTags: the damage's own tags (explosive, critical, from above), where the pawn recorded them.
    void SendDamageEvent(AActor* DamagedActor, int32_t Count, AActor* DamageCauser, const FGameplayTagContainer& DamageTags = FGameplayTagContainer());
    // Core's names (21.40 names none). The Damage events of what the player's pawn recorded: from 10.30 Core's flush,
    // which leaves out the hits on pawns OnDidDamage tells of, as each effect of the player's ability system has been
    // applied; before, the build's own (AFortPlayerController's), DamageEventFlushDelaySeconds after the first hit.
    void FlushDamageDone(AFortPawn* Pawn);
    static void FlushDamageDoneWhenDue(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, AFortPawn* Pawn);
    DECLARE_FUNCTION(execHandlePawnDidDamage);
    static inline UFunction* HandlePawnDidDamageFunction = nullptr;
    static inline UFunction* HandleQuestsUpdatedFunction = nullptr;

    static void SendStatEventWithTagsHK(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
    // Builds that strip the stat events: the calls the game makes in place of SendStatEventWithTags (the typed wrapper's
    // arguments), and SendCustomStatEvent, which validates the stat and then sends nothing.
    static void SendStatEventCall(UFortQuestManager* This, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
    // 6.00's stripped static sender of a team event (TeamInteract): the event goes to the quest manager of each player on
    // the instigating controller's team.
    static void SendTeamStatEvent(uint8_t Type, AFortPlayerController* PlayerController, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
    static void SendCustomStatEventHK(UFortQuestManager* This, const void* ObjectiveStat, int32_t Count, bool bForceFlush);
    // The native (the containers by value, which the callee destroys, as the build's native does):
    // 7.10's and 7.20's five arguments, and 7.30's with the out parameters' addresses.
    static void SendComplexCustomStatEventHK(UFortQuestManager* This, UObject* TargetObject, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags, int32_t Count);
    static void SendComplexCustomStatEventWithResultsHK(UFortQuestManager* This, UObject* TargetObject, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags, bool* QuestActive, bool* QuestCompleted,
        int32_t Count);
};

class UFortRegisteredPlayerInfo : public UObject
{
    using FQuestManagers = TMap<uint8_t, UFortQuestManager*>;

    DefineUnrealClass(UFortRegisteredPlayerInfo, FortniteGame)

public:
    DefineUStructProperty(FUniqueNetIdRepl, PlayerID)
    DefineUProperty(UFortMcpProfileCampaign*, AccountProfile)
    DefineUProperty(UFortMcpProfileWorld*, WorldProfile)
    DefineUProperty(UFortQuestManager*, QuestManager)
    DefineUProperty(UFortHero*, AthenaMenuHeroDef)
    DefineUFunction(GetAbilitySystemComponent)

    // The account's ability system, which holds its homebase stats (UFortHomebaseSet).
    class UAbilitySystemComponent* GetAbilitySystemComponent() const;

private:
    // 1.8: a quest manager per sub game (ESubGame: Campaign 0, Athena 1) instead of QuestManager. A TMap can't be copied,
    // so it has no DefineUProperty accessors. 8.30 made it a fixed array, UFortQuestManager* QuestManagers[2] indexed by
    // ESubGame (8.40 0x40BC000 creates QuestManagers[SubGame] at +0x118): FindQuestManager reads either.
    static inline Reflection::FMemberInfo Member_QuestManagers{ &StaticReflectionOwner, TEXT("QuestManagers"), sizeof(FQuestManagers), Reflection::EMemberKind::Value };

    UFortQuestManager* FindQuestManager(uint8_t SubGame);

public:
    // Save the World's quest manager (1.8 keeps Battle Royale's apart).
    UFortQuestManager* GetCampaignQuestManager()
    {
        constexpr uint8_t Campaign = 0;
        return Member_QuestManager.IsAvailable() ? static_cast<UFortQuestManager*>(QuestManager) : FindQuestManager(Campaign);
    }

    // Battle Royale's quest manager (1.8: the athena profile's challenges), null before 1.8.
    UFortQuestManager* GetAthenaQuestManager()
    {
        constexpr uint8_t Athena = 1;
        return FindQuestManager(Athena);
    }
};
