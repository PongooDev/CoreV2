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
    // 11.00 on: a place the player's map discovery has no entry for yet (AFortPoiManager::ProcessTagDeltaForController).
    DefineUEnumValue(VisitDiscoverPOI)
    // What the senders without a call send (Finder::InlinedStatEventSites).
    DefineUEnumValue(Visit)
    DefineUEnumValue(Land)
    DefineUEnumValue(PlaceTrap)
    DefineUEnumValue(Heal)
    DefineUEnumValue(EarnVehicleTrickPoints)
    DefineUEnumValue(VehicleAirTime)
    DefineUEnumValue(StormPhase)
    DefineUEnumValue(DistanceTraveled)
    DefineUEnumValue(DownOrElim)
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
class AFortPlayerControllerAthena;
class AFortPlayerState;
class APawn;
class UAbilitySystemComponent;
class UFortHero;
class UFortItemDefinition;
class UFortMcpProfileCampaign;
class UFortMcpProfileWorld;
class UMcpProfile;
class UFortQuestItemDefinition;

// What a quest manager's flush sends its profile as UpdateQuests' advance: an objective's BackendName and how far the
// stat events since the last flush moved it (a delta; the backend adds it to the objective's count).
struct FFortQuestObjectiveCompletion
{
    DefineUnrealStruct(FFortQuestObjectiveCompletion, FortniteGame)
    DefineUProperty(FString, StatName)
    DefineUProperty(int32_t, Count)
};

// 8.00's Party Assist: one objective of the quest a squad member pinned (FPartyAssistQuestData::Objectives), with its
// count so far.
struct FPartyAssistObjectiveData
{
    DefineUnrealStruct(FPartyAssistObjectiveData, FortniteGame)
    DefineUProperty(FName, BackEndName)
    DefineUProperty(int32_t, Count)
    DefineUProperty(bool, bCompleted)
};

// The quest a squad member pinned for Party Assist, as each of the others' controllers holds it
// (AFortPlayerControllerAthena::PartyAssistedMemberData): AssistedPlayer is the member whose quest it is.
struct FPartyAssistQuestData
{
    DefineUnrealStruct(FPartyAssistQuestData, FortniteGame)
    DefineUProperty(UFortItemDefinition*, AssistedQuestDef)
    DefineUProperty(AFortPlayerState*, AssistedPlayer)
    DefineUProperty(int32_t, CurrentQuestStage)
    DefineUProperty(bool, QuestCompleted)
    DefineUStructArrayProperty(FPartyAssistObjectiveData, Objectives)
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

// One objective's count in UFortQuestItem::CompletionCounts from 12.50 on; its fields aren't reflected (0xC, 13.00's parser
// 0x2886AA0 writes the name and the count at +8).
struct FCompletionCountEntry
{
    FPackedName Name;
    int32_t Count;
};
static_assert(sizeof(FCompletionCountEntry) == 0xC);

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
    // 12.50 on: an array instead of the map.
    static inline Reflection::FMemberInfo Member_CompletionCountEntries{ &StaticReflectionOwner, TEXT("CompletionCounts"), sizeof(TArray<FCompletionCountEntry>), Reflection::EMemberKind::Value };

public:
    int32_t GetCompletionCount(FName BackendName)
    {
        if (Member_CompletionCountEntries.IsAvailable())
        {
            const FPackedName Name(BackendName);
            const FCompletionCountEntry* const Entry = Reflection::AccessMember<TArray<FCompletionCountEntry>>(this, Member_CompletionCountEntries).FindByPredicate(
                [&Name](const FCompletionCountEntry& Other) { return Other.Name == Name; });
            return Entry ? Entry->Count : 0;
        }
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
    DefineUFunction(SendCustomStatEvent)
    DefineUFunction(SendComplexCustomStatEvent)
    // 7.10's name for it (Epic's spelling; 7.20 has both).
    DefineUFunction(SendComplexCustomStatEven)
    // 8.00 on: sends the quest owner's client Client_DisplayQuestUpdate_Self, which shows the challenge toast.
    DefineUFunction(SelfCompletedUpdatedQuest)
    // 13.00 (CL-13649278): SelfCompletedUpdatedQuest, AssistedPlayerUpdatedQuest and the manager's Client_DisplayQuestUpdate_Self
    // and _Assist are gone. HandleQuestUpdated (Final, Private; exec +0x2F1A4C0, body +0x2880780, "%s updated their own quest %s")
    // takes their parameters plus AssistingPlayer and sends the owner's controller AFortPlayerControllerAthena::
    // Client_DisplayQuestUpdate(FFortUpdatedObjectiveStat, QuestOwner's player state, AssistingPlayer), the challenge toast.
    DefineUFunction(HandleQuestUpdated)
    // 21.40's UFortQuestManagerComponent_Athena::UpdateQuestDisplay (0x14AD239C0). From 15.20 (CL-15070882) HandleQuestUpdated
    // only queues its update and sends the queue itself just when that was the quest's last objective. The other send, after
    // each stat event (21.40's HandleSendStatEvent 0x14AD08153), went with the server code: a taken XP coin stayed on its
    // player's screen (UQuestInteractableComponent::OnDisplayDynamicQuestUpdate, 15.30 0x254C740, waits for the update).
    void UpdateQuestDisplay(AFortPlayerControllerAthena* PlayerController);
    // 11.00: InitQuests binds it to the player controller's OnPlayerPawnPossessed (CL-9562734 +0x1BC5A90); its exec
    // (CL-9603448 +0x1E45FB0) reads the pawn and calls the shared empty function, so Core's native runs instead.
    DefineUFunction(InitializeQuestAbilities)
    // 12.21+ (Exec, Final, Private; 21.40's UFortCheatManager::Quests_GiveAthenaXp).
    DefineUFunction(GiveAthenaXp)
    // From 15.00, intact: whether the player has done that quest of the match.
    DefineUFunction(HasCompletedTransientQuest)
    // 12.60 (CL-13315662; not in 12.50 CL-13137020): BlueprintAuthorityOnly. Its native (+0x244F9C0) only builds the
    // one-quest array for the stripped SendStatEventWithTags and frees it, so Core's native runs instead (Hook).
    DefineUFunction(SendCustomStatEventDirect)
    // 8.00's Party Assist (intact, 12.50 native +0x23F9F70): QuestOwner's pinned quest moved through AssistingPlayer. It
    // writes the new count into the entry of this manager's controller's PartyAssistedMemberData and sends
    // Client_DisplayQuestUpdate_Assist to the assister and the owner. The server's caller is compiled out.
    DefineUFunction(AssistedPlayerUpdatedQuest)

public:
    // The quests the manager's profile holds, as quest items (the server's copy for a player).
    DefineUProperty(TArray<UFortQuestItem*>, CurrentQuests)
    // From 15.00: the quests given in the match.
    DefineOptionalUProperty(TArray<UFortQuestItem*>, ActiveTransientQuests)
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
    // whose list is empty. RegisterQuest adds one quest; Core's RegisterCurrentQuests (FortQuestManager.cpp) rebuilds the
    // lists from CurrentQuests.
    void RegisterQuest(UFortQuestItem* Quest);
    // The player's quest manager (AFortPlayerController::Possess): its lists now, and again after each InitQuests.
    void BindQuestsUpdated();
    static void HookNatives();
    // Server: the player's ability system, for the Damage events of what their pawn recorded (6.00 on, sent in the match from
    // 7.40) and the Ability event, once per ability system. Nothing where the build or Core lacks the parts.
    void BindDamageDone(UAbilitySystemComponent* AbilitySystem);
    void BindAbilityCommitted(UAbilitySystemComponent* AbilitySystem);
    // Whether one of the player's current quests has an objective for this event (the lists RegisterCurrentQuests fills).
    bool HasQuestsListeningTo(uint8_t Type) const;
    static bool HasPartyAssist();
    // Core's: the places (tags under Athena.Location) the quest's objectives ask the player to be at, each with its
    // objective's BackendName. From the objectives' own stats (13.00 on), not the stat table's rows.
    static TArray<TPair<FName, FGameplayTag>> GetObjectivePlaces(UObject* QuestDefinition);
    // Server, Party Assist: the quest the manager's player pinned (the athena profile's PartyAssistedQuest), when it is
    // one of the current quests, still active, and its definition allows it (UFortQuestItemDefinition::CanPartyAssist).
    UFortQuestItem* GetPartyAssistedQuest() const;
    // Server, Party Assist (Core's name: Epic's went with the server code): the pinned quest of the manager's player goes
    // into the PartyAssistedMemberData of each other member of their squad, and theirs into the player's own.
    void UpdatePartyAssistedMemberData();
    void AssistedPlayerUpdatedQuest(const AFortPlayerController* QuestOwner, const UFortItemDefinition* QuestDef, FName BackendName, int32_t CompletionCount, int32_t DeltaChange,
        const AFortPlayerState* AssistingPlayer, bool ObjectiveCompleted, bool QuestCompleted);
    // Server (10.20 on): takes the equipped quest ability sets off and equips the QuestAbilitySet of each active current
    // quest on PlayerPawn's ability system: the alter ego styles' outfit challenges, "crouch near an enemy", "deal damage
    // after hiding", the Unfused carry/throw/destroy ones and the feats that need to know a recent bus jump or revive.
    void InitializeQuestAbilities(APawn* PlayerPawn);
    // Server: as the quests are updated, the sets of the quests that came since the player's pawn was possessed (builds before 11.00).
    void EquipNewQuestAbilities();
    // Server, the "giveathenaxp <XpAmount>" cheat (12.21+): XpAmount of match XP for the quest manager's player, as an XP
    // event's goes to the registered XP component (OnXpValueDeltasUpdate), so the match report sends it to the backend.
    void GiveAthenaXp(float XpAmount);
    // Whether Core's GiveAthenaXp runs in this build (its exec is compiled out; HookNatives gives the UFunction Core's).
    static bool HasGiveAthenaXp() { return bGiveAthenaXpRestored; }

    void GetSourceAndContextTags(FGameplayTagContainer& OutSourceTags, FGameplayTagContainer& OutContextTags);
    UFortQuestItem* GetQuestWithDefinition(UFortQuestItemDefinition* Definition);
    bool HasActiveQuest(UFortQuestItemDefinition* Definition);
    bool HasCompletedTransientQuest(const UFortItemDefinition* Definition);
    // Server, Core's: UFortControllerComponent_TransientQuests has given the quest.
    void HandleTransientQuestGranted(const UFortItemDefinition* QuestDefinition);
    // Server, Battle Royale: whether stat events may move the challenges now, which they don't while the match is still
    // on the warmup island (#475).
    bool CanMakeQuestProgression() const;
    // 21.40's name (ProcessPendingStatEvents runs it before the pending progress is saved). Core's returns the progress it
    // held back, which the caller puts back once the rest is sent.
    TArray<TPair<FString, int32_t>> UpdateStatsForSingleMatchQuests();
    // Server: the progress no event has saved yet goes to the bound profile now (Epic's name, 3.0 0xEC9030; the build's
    // flush, or Core's where it's stripped).
    void ProcessPendingStatEvents();
    static bool HasCurrentQuests() { return Member_CurrentQuests.IsAvailable() && Member_PendingChanges.IsAvailable(); }
    static bool HasDoQuestStateLogging() { return Member_bDoQuestStateLogging.IsAvailable(); }
    // Core's, 12.00 on: has the build make the quest managers' shared XP event table now, as the match's playlist is there,
    // instead of at the first stat event, so a server's start shows it (logged).
    static void PrepareXPEventTable(UWorld* World);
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
    // 7.10 on (Final, BlueprintAuthorityOnly, Blueprint-callable; 7.10's SendComplexCustomStatEven): a ComplexCustom
    // stat event at TargetObject with TargetTags, from the player's own source tags and AdditionalSourceTags, in the player's context. 7.30 adds the
    // out parameters QuestActive and QuestCompleted. The build's native keeps only the tags' gathering (Core restores the
    // send, Hook).
    void SendComplexCustomStatEvent(UObject* TargetObject, const FGameplayTagContainer& AdditionalSourceTags, const FGameplayTagContainer& TargetTags, bool& QuestActive, bool& QuestCompleted, int32_t Count);
    // Core's: whether a Blueprint has sent this manager a Gameplay.Action.Player.Ziplining event no ride has taken yet, and
    // takes it (a ride counts once, by its ability's event or by AFortPlayerPawn's).
    bool TakeZipliningStatEvent();
    // 12.60: a Custom stat event for QuestItem's objective ObjectiveBackendName alone, by name rather than by stat row
    // (AthenaQuestFunctionLibrary's Athena_GiveQuestUpdateToPlayers when its ObjectiveStatEvent has no DataTable, and
    // Creative_Prop_Touch_FlamingHoops_Parent).
    void SendCustomStatEventDirect(FName ObjectiveBackendName, UFortQuestItem* QuestItem, int32_t Count, bool bForceFlush);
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
    DECLARE_FUNCTION(execGiveAthenaXp);
    static void HookGiveAthenaXp();
    static inline bool bGiveAthenaXpRestored = false;
    // 16.00 on: the UFunction's own native, for the Count and bForceFlush the stripped native isn't given any more.
    DECLARE_FUNCTION(execSendCustomStatEvent);
    DECLARE_FUNCTION(execSendCustomStatEventDirect);
    // 16.00 on: the UFunction's own native, for the parameters the stripped native isn't given any more.
    DECLARE_FUNCTION(execSendComplexCustomStatEvent);
    // EquippedQuestAbilities, or Core's own list for 10.20 to 10.40, whose quest manager reflects none.
    TStructArray<FFortAbilitySetHandle>& GetEquippedQuestAbilities();
    void EquipQuestAbilitySets(APawn* PlayerPawn, bool bNewOnly);
    void HandlePawnDidDamage(AActor* DamagedActor, float Damage, AActor* DamageCauser);
    DECLARE_FUNCTION(execHandlePawnDidDamage);

public:
    // 6.00's stripped static sender of a team event (TeamInteract): the event goes to the quest manager of each player on
    // the instigating controller's team.
    static void SendTeamStatEvent(uint8_t Type, AFortPlayerController* PlayerController, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
};

// Why the server put the player out of its game session.
enum class EFortKickReason : uint8_t
{
    NotKicked,
    GenericKick,
    WasBanned,
    EncryptionRequired,
    CrossPlayRestriction,
    ClientIdRestriction,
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
    // The player's athena profile (UFortMcpProfileAthena; 12.21/12.40 +0x110), which the controller copies.
    DefineOptionalUProperty(UObject*, AthenaProfile)
    static bool HasAthenaProfile() { return StaticClass() && Member_AthenaProfile.IsAvailable(); }
    // 13.20+: the profile of the player's collections (UFortMcpProfileCollections, +0x110).
    DefineOptionalUProperty(UMcpProfile*, CollectionsProfile)
    DefineUFunction(GetAbilitySystemComponent)

    // The account's ability system, which holds its homebase stats (UFortHomebaseSet).
    class UAbilitySystemComponent* GetAbilitySystemComponent() const;

    // Server: AFortGameSession::KickPlayer calls it. NotifyLogout then takes the player for one who gave up the match, so the
    // reservation goes at once instead of being kept for a rejoin.
    void MarkKicked(EFortKickReason Reason);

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
