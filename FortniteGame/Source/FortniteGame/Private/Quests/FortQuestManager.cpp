#include "pch.h"
#include "Quests/FortQuestManager.h"
#include "Abilities/GameplayAbility.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortControllerComponent_MapDiscoverability.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerControllerAthenaXPComponent.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/GameDataBR.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "BackendRequest.h"
#include "Building/BuildingActor.h"
#include "Configuration.h"
#include "Containers/Map.h"
#include "Containers/ScriptArray.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameMode.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortTeamInfo.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "HAL/UnrealMemory.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortTandemCharacterData.h"
#include "Kismet/KismetSystemLibrary.h"
#include "McpProfile.h"
#include "Missions/FortMission.h"
#include "Natives.h"
#include "Online/FortMcpProfileAthena.h"
#include "Online/FortMcpProfileCampaign.h"
#include "Online/FortMcpProfileSubgame.h"
#include "Online/FortMcpProfileWorld.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Misc/CString.h"
#include "Misc/Char.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Pawns/FortPlayerPawn.h"
#include "Pawns/FortPlayerPetRepState.h"
#include "Packed.h"
#include "Weapons/FortWeapon.h"
#include "Player/FortCheatManager.h"
#include "Player/FortControllerComponent_Collections.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortControllerComponent_TransientQuests.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "RemoteControlledPawn/FortRemoteControlledPawnAthena.h"
#include "ReflectionParams.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

#include <intrin.h>

#include <utility>
#include "Logging/LogMacros.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Score.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFortQuest, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortQuest)

// Core's natives added to the class (UFortQuestManager::HookInitializeQuestAbilities, HookNatives): the pawn's OnDidDamage
// handler (10.30 on) and the OnQuestsUpdated handler that rebuilds the stat event lists.
static UFunction* HandlePawnDidDamageFunction = nullptr;
static UFunction* HandleQuestsUpdatedFunction = nullptr;

static void RegisterCurrentQuests(UFortQuestManager* QuestManager);
static TArray<AFortPlayerControllerAthena*> PartyAssistMembersOf(AFortPlayerController* PlayerController);
static UFortQuestManager* AthenaQuestManagerOf(AFortPlayerController* PlayerController);
static void UpdatePartyAssistObjective(AFortPlayerController* QuestOwner, const UFortItemDefinition* QuestDef, FName BackendName, int32_t Count, bool bCompleted);
static TArray<TPair<UFortQuestManager*, UFortQuestItem*>> PartyAssistedQuestsOf(UFortQuestManager* QuestManager);
static void BindPawnDidDamage(UFortQuestManager* QuestManager, APawn* PlayerPawn);
static void FlushDamageDoneWhenDue(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, AFortPawn* Pawn);
static void FlushDamageDone(UFortQuestManager* QuestManager, AFortPawn* Pawn);
static void SendBuildingDamageEvent(UFortQuestManager* QuestManager, UAbilitySystemComponent* Target, const FGameplayEffectSpec& Spec);
static void SendDamageEvent(UFortQuestManager* QuestManager, AActor* DamagedActor, int32_t Count, AActor* DamageCauser, const FGameplayTagContainer& DamageTags = FGameplayTagContainer());
static void AppendLocationTags(const UFortQuestManager* QuestManager, FGameplayTagContainer& Tags);
static void SendStatEventWithTagsHK(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
static void SendStatEventCall(UFortQuestManager* This, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush);
static void SendCustomStatEventHK(UFortQuestManager* This, const void* ObjectiveStat, int32_t Count, bool bForceFlush);
static void SendComplexCustomStatEventHK(UFortQuestManager* This, UObject* TargetObject, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags, int32_t Count);
static void SendComplexCustomStatEventWithResultsHK(UFortQuestManager* This, UObject* TargetObject, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags, bool* QuestActive,
    bool* QuestCompleted, int32_t Count);

static void (*SendStatEventWithTagsOG)(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush) = nullptr;

// Battle Royale quest managers holding progress from events that asked for no flush. Each is saved by a one-off
// timer on the world's timer manager, SaveDelay seconds after its first such event, as 21.40's UFortQuestManager
// flushes its batched stat events from a timer (DamageEventFlushDelaySeconds and the others).
static TArray<FWeakObjectPtr> DueSaves;
static constexpr float SaveDelay = 5.0f;

// Whether the last event Core's SendStatEventWithTags took flushed (it asked to, or it completed an objective), for
// SendStatEventWithTagsHK. The builds that keep the native one leave it false.
static bool bLastEventFlushed = false;
// 10.40 to 14.60: InitQuests binds InitializeQuestAbilities to the player controller's OnPlayerPawnPossessed and calls it for the
// pawn there is (14.60 CL-14786821 0x2C2E5A5). 15.00 (CL-14835335 0x2C44CD7) has only the empty scope left, no name bound.
static bool bInitializeQuestAbilitiesUnbound = false;
// Whether the last event Core's SendStatEventWithTags took matched an objective of an active quest, and whether it
// brought one to its count (SendComplexCustomStatEvent's QuestActive and QuestCompleted, 7.30 on).
static bool bLastEventMatchedObjective = false;
static bool bLastEventCompletedObjective = false;
// Set while UFortQuestManager::SendComplexCustomStatEvent sends its event, which a Blueprint (or C++) called to name its
// challenge: the warmup gate in SendStatEventWithTagsHK lets it through as it does Custom events (#1127). The build's own
// typed ComplexCustom sends (the stripped wrapper's calls) don't set it.
static bool bSendingComplexCustomStatEvent = false;
// Set while UFortQuestManager::SendCustomStatEventDirect sends its Custom event: only DirectStatQuest's objective
// DirectStatObjective listens to it (the one-quest array the 12.60 native still builds for SendStatEventWithTags).
static UFortQuestItem* DirectStatQuest = nullptr;
static FName DirectStatObjective;
// Set while a timer's flush of the pawn's recorded damage runs (UFortQuestManager::BindDamageDone): the pawn plays on, so
// its events are saved as the others are.
static bool bInTimedDamageFlush = false;
// Set while SendBuildingDamageEvent sends its event: only an objective that names a Building.Type takes it.
static bool bSendingBuildingDamage = false;
// Set while FlushDamageDone sends the damage recorded against a building: only a row or inline stat that names one of RecordedBuildingTags takes it.
static bool bSendingRecordedBuildingDamage = false;
// Set while SendStatEventWithTagsHK sends an event of Party Royale: only an inline stat whose context names that playlist's own tag takes it.
static bool bSendingSocialMatchEvent = false;

// The target tags by which a recorded entry is a building's that a row asks for: an opponent's structure, or a supply drop
// still in the air (10.30 to 12.61's damage_falling_supplydrops). AthenaSupplyDrop's own Building.Quests.TrackDamage has the
// pawn record the hits on it (10.40 0x136AE1F), and the effect it falls with (GE_Athena_Quests_SupplyDrop) gives it the tag.
static FGameplayTagContainer RecordedBuildingTags()
{
    FGameplayTagContainer Tags;
    for (const TCHAR* const Name : { L"Building.Resource", L"Athena.Quests.SupplyDropIsFalling" })
    {
        const FGameplayTag Tag{ FName(Name, FNAME_Find) };
        if (Tag.IsValid())
        {
            Tags.AddTag(Tag);
        }
    }
    return Tags;
}

// Null before 3.5, whose playlists aren't data assets.
static UFortPlaylistAthena* CurrentPlaylistOf(AFortGameModeAthena* GameMode)
{
    UWorld* World = GameMode && AFortGameStateAthena::HasCurrentPlaylist() ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState ? GameState->GetCurrentPlaylist() : nullptr;
}

// Whether the match's playlist keeps its players' quests where they are (Playground's bIgnoreDefaultQuests, CoreV2 #344).
static bool IgnoresDefaultQuests(AFortGameModeAthena* GameMode)
{
    UFortPlaylistAthena* Playlist = UFortPlaylistAthena::HasIgnoreDefaultQuests() ? CurrentPlaylistOf(GameMode) : nullptr;
    return Playlist && Playlist->bIgnoreDefaultQuests;
}

#if WITH_SERVER_CODE
// Party Royale's match (12.50+): it has no warmup island and no end, players leave it alive.
static bool IsSocialMatch(AFortGameModeAthena* GameMode)
{
    const UFortPlaylistAthena* Playlist = CurrentPlaylistOf(GameMode);
    return Playlist && Playlist->IsSocialGameType();
}
#endif

#if WITH_SERVER_CODE
static bool bTraceQuestDamage = false;

static FString DescribeDamageTags(const FGameplayTagContainer& Tags)
{
    FString Names;
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        if (Names.Len() > 0)
        {
            Names += L", ";
        }
        Names += Tag.TagName.ToString();
    }
    return Names;
}

static void TraceQuestDamage(UFortQuestManager* Manager, uint8_t Type, UObject* Target, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, const wchar_t* Result)
{
    if (bTraceQuestDamage && Type == EFortQuestObjectiveStatEvent::GetDamage())
    {
        UE_LOG(LogFortQuest, Log, TEXT("Quest Damage: %s for %s, target %s, amount %d, target tags [%s], source tags [%s], context tags [%s]"),
            Result, *GetNameSafe(Manager), *GetNameSafe(Target), Count, *DescribeDamageTags(TargetTags), *DescribeDamageTags(SourceTags), *DescribeDamageTags(ContextTags));
    }
}
namespace
{

    // Stat names and the counts held back or sent for them, in the pending progress's order.
    using FStatCounts = TArray<TPair<FString, int32_t>>;
}

static void SaveStatEvents(UFortQuestManager* QuestManager);
static FStatCounts HoldStatsCountedFromResults(UFortQuestManager* QuestManager);
static void RestoreHeldStats(UFortQuestManager* QuestManager, const FStatCounts& Held);
#endif

// The quest manager's flush: its pending progress goes to its profile as UpdateQuests, nothing is sent when none is
// pending. The completion delegate it takes by value is left unbound. Builds that strip it save it through Core's.
// Battle Royale's objectives the backend counts from the match's results stay pending (HoldStatsCountedFromResults).
static void SaveProgress(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    const FStatCounts Held = HoldStatsCountedFromResults(QuestManager);
    if (!Natives::UFortQuestManager_FlushStatEvents)
    {
        SaveStatEvents(QuestManager);
        RestoreHeldStats(QuestManager, Held);
        return;
    }
#endif
    alignas(16) uint8_t OnComplete[0x40] = {};
    Natives::UFortQuestManager_FlushStatEvents(QuestManager, OnComplete);
#if WITH_SERVER_CODE
    RestoreHeldStats(QuestManager, Held);
#endif
}

static void SaveWhenDue(UWorld* World, UFortQuestManager* QuestManager)
{
    const FWeakObjectPtr Weak(QuestManager);
    if (!World || DueSaves.Contains(Weak))
    {
        return;
    }
    DueSaves.Add(Weak);
    FTimerHandle SaveTimerHandle;
    World->GetTimerManager().SetTimer(SaveTimerHandle, FTimerDelegate::CreateLambda([Weak]()
    {
        DueSaves.RemoveSingle(Weak);
        if (UFortQuestManager* DueQuestManager = static_cast<UFortQuestManager*>(Weak.Get()))
        {
            SaveProgress(DueQuestManager);
        }
    }), SaveDelay, false);
}

#if WITH_SERVER_CODE
// Core's SendStatEventWithTags and SaveStatEvents for builds that strip them (1.10), as 1.9.1's are (0x8CAC40, 0x8CBE80).
namespace
{
    // The item events an objective (ItemEvent) can listen to instead of a stat row; Max_None is none.
    class EFortQuestObjectiveItemEvent
    {
        DefineUnrealEnum(EFortQuestObjectiveItemEvent, FortniteGame)
        DefineUEnumValue(Craft)
        DefineUEnumValue(Collect)
        DefineUEnumValue(Max_None)
    };

    // A row of the objective stat table (Quests/ObjectiveStatTable): the event type and the tags the event must have, as
    // comma-separated names, and a condition on the event's target, the player and the zone. 11.30 (CL-10708866) on,
    // the cooked row holds the tags as containers instead (TargetTagContainer..., 21.40's layout; the FStrings are gone).
    struct FFortQuestObjectiveStatTableRow
    {
        DefineUnrealStruct(FFortQuestObjectiveStatTableRow, FortniteGame)
        DefineUProperty(uint8_t, Type)
        DefineUProperty(FString, TargetTags)
        DefineUProperty(FString, SourceTags)
        DefineUProperty(FString, ContextTags)
        DefineUProperty(FGameplayTagContainer, TargetTagContainer)
        DefineUProperty(FGameplayTagContainer, SourceTagContainer)
        DefineUProperty(FGameplayTagContainer, ContextTagContainer)
        DefineUProperty(FString, Condition)
        static bool HasTagContainers() { return Member_TargetTagContainer.IsAvailable(); }
    };

    // One tag test of an inline stat (13.00 on): Type says which of the event's containers (Target, Source, Context) it
    // looks in, Require whether the tag has to be there or must not be.
    struct FInlineObjectiveStatTagCheckEntry
    {
        DefineUnrealStruct(FInlineObjectiveStatTagCheckEntry, FortniteGame)
        DefineUProperty(FGameplayTag, Tag)
        DefineUProperty(uint8_t, Type)
        DefineBitfieldUProperty(Require)
    };

    // A stat written into the objective itself (FFortMcpQuestObjectiveInfo::InlineObjectiveStats) instead of a row of the
    // stat table, with the row's fields: 12.50 (CL-13137020) and 12.60 have it, 12.00 doesn't. Their layout is the tags
    // as tag containers (0, 0x20 and 0x40 of 0x98 in 12.50 and 12.61); 13.00 (CL-13649278, 0x48, as 21.40) replaced them with
    // TagConditions (FInlineObjectiveStatTagCheckEntry: Tag, Type, Require) and the bHasInclusive*Tags caches (HasTagConditions).
    struct FFortQuestObjectiveStat
    {
        DefineUnrealStruct(FFortQuestObjectiveStat, FortniteGame)
        DefineUProperty(uint8_t, Type)
        DefineUProperty(FGameplayTagContainer, TargetTags)
        DefineUProperty(FGameplayTagContainer, SourceTags)
        DefineUProperty(FGameplayTagContainer, ContextTags)
        DefineUStructArrayProperty(FInlineObjectiveStatTagCheckEntry, TagConditions)
        DefineUProperty(FString, Condition)
        DefineUProperty(TArray<FString>, TemplateIds)
        static bool HasTagContainers()
        {
            return Member_Type.IsAvailable() && Member_TargetTags.IsAvailable() && Member_SourceTags.IsAvailable() && Member_ContextTags.IsAvailable() && Member_Condition.IsAvailable()
                && Member_TemplateIds.IsAvailable();
        }
        static bool HasTagConditions()
        {
            return Member_Type.IsAvailable() && Member_TagConditions.IsAvailable() && Member_Condition.IsAvailable() && Member_TemplateIds.IsAvailable()
                && FInlineObjectiveStatTagCheckEntry::StaticStruct();
        }
    };

    // One objective of a quest definition.
    struct FFortMcpQuestObjectiveInfo
    {
        DefineUnrealStruct(FFortMcpQuestObjectiveInfo, FortniteGame)
        DefineUProperty(FName, BackendName)
        DefineUStructProperty(FDataTableRowHandle, ObjectiveStatHandle)
        DefineUStructArrayProperty(FDataTableRowHandle, AlternativeStatHandles)
        DefineUStructArrayProperty(FFortQuestObjectiveStat, InlineObjectiveStats)
        static bool HasInlineObjectiveStats() { return Member_InlineObjectiveStats.IsAvailable() && (FFortQuestObjectiveStat::HasTagContainers() || FFortQuestObjectiveStat::HasTagConditions()); }
        DefineUProperty(uint8_t, ItemEvent)
        DefineUProperty(TAssetPtr<UFortItemDefinition>, ItemReference)
        // The count that completes the objective.
        DefineUProperty(int32_t, Count)
        DefineUProperty(int32_t, Stage)
        DefineBitfieldUProperty(bHidden)
        static bool HasHidden() { return Member_bHidden.IsAvailable(); }
    };

    class EFortQuestType
    {
        DefineUnrealEnum(EFortQuestType, FortniteGame)
    };

    struct FFortQuestRewardTableRow
    {
        DefineUnrealStruct(FFortQuestRewardTableRow, FortniteGame)
        DefineUProperty(FName, TemplateId)
        DefineUProperty(int32_t, Quantity)
    };

    class UFortQuestItemDefinitionObjectives : public UFortItemDefinition
    {
        DefineUnrealClass(UFortQuestItemDefinition, FortniteGame)

    public:
        DefineUStructArrayProperty(FFortMcpQuestObjectiveInfo, Objectives)
        // 3.0: a Battle Royale challenge done "in a single match" keeps no progress from a match that didn't complete it.
        DefineBitfieldUProperty(bAthenaMustCompleteInSingleMatch)
        // 3.0: how many of the objectives complete the quest (Land at different named locations: 10 of 18), else all.
        DefineUProperty(int32_t, ObjectiveCompletionCount)
        // 5.40: a Battle Royale challenge done "in different matches" moves its objectives once a match.
        DefineBitfieldUProperty(bAthenaUpdateObjectiveOncePerMatch)
        static bool HasSingleMatch() { return Member_bAthenaMustCompleteInSingleMatch.IsAvailable(); }
        static bool HasObjectiveCompletionCount() { return Member_ObjectiveCompletionCount.IsAvailable(); }
        static bool HasUpdateObjectiveOncePerMatch() { return Member_bAthenaUpdateObjectiveOncePerMatch.IsAvailable(); }
        // The abilities a quest gives its owner's pawn while it is active (UFortQuestManager::InitializeQuestAbilities).
        DefineUProperty(TAssetPtr<UFortAbilitySet>, QuestAbilitySet)
        static bool HasQuestAbilitySet() { return Member_QuestAbilitySet.IsAvailable(); }
        DefineUProperty(uint8_t, QuestType)
        DefineUProperty(UDataTable*, RewardsTable)
        // 15.00 on: one a character or a bounty gave in the match. It is in no profile.
        bool IsAthenaTransientQuest() const
        {
            static const uint8_t AthenaTransientQuest = EFortQuestType::StaticEnumInfo().FindValue(L"AthenaTransientQuest");
            return AthenaTransientQuest != Reflection::InvalidEnumValue && Member_QuestType.IsAvailable() && QuestType == AthenaTransientQuest;
        }
        // 8.00's Party Assist (intact, 12.50 exec +0x2A70F40): whether a party may help with the quest.
        DefineUFunction(CanPartyAssist)
        bool CanPartyAssist()
        {
            UFunction* const Function = FindStaticFunction_CanPartyAssist();
            Reflection::FParams Params(Function);
            return Function && Params.Call(this) && Params.Take<bool>(L"ReturnValue");
        }
    };

    // An objective's new count for the player's client (AFortPlayerController::UpdatedObjectiveStats, replicated: its
    // OnRep shows the quest update). Quest is the quest's definition.
    struct FFortUpdatedObjectiveStat
    {
        DefineUnrealStruct(FFortUpdatedObjectiveStat, FortniteGame)
        DefineUProperty(UFortItemDefinition*, Quest)
        DefineUProperty(FName, BackendName)
        DefineUProperty(int32_t, StatValue)
    };

    class AFortPlayerControllerQuests : public UObject
    {
        DefineUnrealClass(AFortPlayerController, FortniteGame)

    public:
        DefineUStructArrayProperty(FFortUpdatedObjectiveStat, UpdatedObjectiveStats)
        static bool HasUpdatedObjectiveStats() { return Member_UpdatedObjectiveStats.IsAvailable(); }
        // 7.30: (Controller, QuestDef, BackendName, CompletionCount, ObjectiveCompleted, QuestCompleted), broadcast by the
        // UpdatedObjectiveStats setter. 11.00 on, the Athena XP component's QuestObjectiveUpdated listens.
        DefineUProperty(FMulticastScriptDelegate, OnQuestObjectiveStateChanged)
        static bool HasQuestObjectiveStateChanged() { return Member_OnQuestObjectiveStateChanged.IsAvailable(); }
    };
}

// 11.00 (CL-9603448) to 11.20: the same setter (11.20 0x1C4A460) then broadcasts the controller's
// OnQuestObjectiveStateChanged, with QuestCompleted when the quest item says so or its objectives' counts, with the
// new one, are all there (0x1C9B090, ObjectiveCompletionCount of them if set). The Athena XP component's
// QuestObjectiveUpdated (0x145E5C0, intact) listens: for a completed quest whose first reward is the season's XP
// item it adds the "Quest Complete" XP event (OnXPEvent's 0x145B370), the only thing that moves the client's
// in-match XP bar (UAthenaXPBarWidget::OnXPEvent adds each event's XP, 0x3D34A90). Its binding went with the server
// code (RegisterWithQuestManager binds it). Only a quest that wasn't complete before the update is broadcast: Epic's
// completed quest took no more stat events, Core's stays active until the profile's answer.
static void BroadcastQuestObjectiveStateChanged(AFortPlayerController* PlayerController, UFortQuestItem* Quest, UFortQuestItemDefinitionObjectives* Definition, FName BackendName,
    int32_t Count, int32_t PreviousCount, bool bObjectiveCompleted, bool bQuestStateCompleted)
{
    static UFunction* const Signature = AFortPlayerControllerQuests::HasQuestObjectiveStateChanged() && UFortPlayerControllerAthenaXPComponent::FindStaticFunction_QuestObjectiveUpdated()
        ? AFortPlayerControllerQuests::StaticClass()->FindDelegateSignature(L"OnQuestObjectiveStateChanged") : nullptr;
    if (!Signature)
    {
        return;
    }
    AFortPlayerControllerQuests* Controller = reinterpret_cast<AFortPlayerControllerQuests*>(PlayerController);
    UFortItemDefinition* const QuestDefinition = reinterpret_cast<UFortItemDefinition*>(Definition);
    TStructArray<FFortUpdatedObjectiveStat>& Updated = Controller->UpdatedObjectiveStats;
    const auto CountOf = [&](FName Name, bool bBefore)
    {
        if (Name == BackendName)
        {
            return bBefore ? PreviousCount : Count;
        }
        for (int32_t Index = 0; Index < Updated.Num(); ++Index)
        {
            if (Updated[Index].Quest == QuestDefinition && Updated[Index].BackendName == Name)
            {
                return static_cast<int32_t>(Updated[Index].StatValue);
            }
        }
        return Quest->GetCompletionCount(Name);
    };
    const int32_t CompletionCount = UFortQuestItemDefinitionObjectives::HasObjectiveCompletionCount() ? static_cast<int32_t>(Definition->ObjectiveCompletionCount) : 0;
    const auto AreObjectivesDone = [&](bool bBefore)
    {
        TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
        int32_t Done = 0;
        for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
        {
            Done += CountOf(Objectives[Index].BackendName, bBefore) >= static_cast<int32_t>(Objectives[Index].Count) ? 1 : 0;
        }
        return Objectives.Num() > 0 && Done >= (CompletionCount > 0 ? CompletionCount : Objectives.Num());
    };
    if (bQuestStateCompleted || AreObjectivesDone(true))
    {
        return;
    }
    const bool bQuestCompleted = AreObjectivesDone(false);
    UFortPlayerControllerAthenaXPComponent* XPComponent = nullptr;
    if (AFortPlayerControllerAthena* AthenaController = UFortPlayerControllerAthenaXPComponent::IsAvailable() ? Cast<AFortPlayerControllerAthena>(PlayerController) : nullptr)
    {
        XPComponent = static_cast<UFortPlayerControllerAthenaXPComponent*>(AthenaController->XPComponent);
    }
    // QuestObjectiveUpdated's event takes RestedXPRemaining from the quest manager's own rested XP bookkeeping, which
    // went with the server code (Core keeps it in FRestedXPState): a quest's XP takes no Supercharged XP, so the
    // component's RestXP stays what it was.
    const int32_t RestXP = XPComponent && UFortPlayerControllerAthenaXPComponent::HasRestXP() ? static_cast<int32_t>(XPComponent->RestXP) : -1;
    Reflection::FParams Params(Signature, true);
    Params.Set(L"Controller", PlayerController);
    Params.Set(L"QuestDef", QuestDefinition);
    Params.Set(L"BackendName", BackendName);
    Params.Set(L"CompletionCount", Count);
    Params.Set(L"ObjectiveCompleted", bObjectiveCompleted);
    Params.Set(L"QuestCompleted", bQuestCompleted);
    const FMulticastScriptDelegate& Delegate = Controller->OnQuestObjectiveStateChanged;
    Delegate.ProcessMulticastDelegate(Params.GetData());
    if (RestXP >= 0)
    {
        XPComponent->RestXP = RestXP;
    }
    if (bQuestCompleted)
    {
        UE_LOG(LogFortQuest, Log, TEXT("Quests: %s completed %s in the match (OnQuestObjectiveStateChanged%s)"), *PlayerController->GetName(), *QuestDefinition->GetName(),
            XPComponent ? L", the XP component's QuestObjectiveUpdated adds its XP event" : L"");
    }
}

// The objective's new count shows on the player's client, as SendStatEventWithTags gives it (1.9 0x866A00, 1.9.1
// 0x869010: the entry for the quest and objective, else a new one). 4.4.2 keeps it unchanged (0xFC0690: find by Quest
// and BackendName, else add, then StatValue), and its client shows the toast again (gone on 4.0-4.2, #320): the
// OnRep (0xFA5A30) has the Athena quest manager re-init its quests from the update (0x1008000), whose quest items
// take the replicated StatValue over the profile's count (0x101B430 reads it through 0xF7DE50).
// 8.00 (CL-5203069) no longer toasts from the OnRep (0x1802830 only re-inits the quests): its setter (0x147C2E0)
// also broadcasts the controller's unreflected objective-changes delegate (+0x860, 21.40's OnQuestObjectiveChanges)
// when the count rose and the objective isn't bHidden, and the quest manager's SelfCompletedUpdatedQuest (0x14E8FF0)
// sends Client_DisplayQuestUpdate_Self, whose client side (0xDA08E0) shows the toast. The server code binding that
// delegate is compiled out of the build, so Core calls the bound UFunction where the setter broadcasts.
// Party Assist: 12.50's setter (0x237E050) takes the squad member whose event moved the count (AssistingPlayer) and then
// broadcasts the controller's assist delegate (+0x7F8) instead of the self one (+0x7E0), with the same arguments and the
// assister. UFortQuestManager::AssistedPlayerUpdatedQuest is what listens (its arguments are the delegate's), on the other
// squad members' quest managers: nothing in the build binds it either.
static void ShowObjectiveCount(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, UFortQuestItem* Quest, FName BackendName, int32_t Count, AFortPlayerState* AssistingPlayer = nullptr)
{
    if (!PlayerController || !Quest || !AFortPlayerControllerQuests::HasUpdatedObjectiveStats())
    {
        return;
    }
    UFortItemDefinition* QuestDefinition = Quest->GetQuestDefinition();
    TStructArray<FFortUpdatedObjectiveStat>& Updated = reinterpret_cast<AFortPlayerControllerQuests*>(PlayerController)->UpdatedObjectiveStats;
    FFortUpdatedObjectiveStat* Stat = nullptr;
    for (int32_t Index = 0; Index < Updated.Num() && !Stat; ++Index)
    {
        if (Updated[Index].Quest == QuestDefinition && Updated[Index].BackendName == BackendName)
        {
            Stat = &Updated[Index];
        }
    }
    if (!Stat)
    {
        Stat = &Updated.AddDefaulted();
        Stat->Quest = QuestDefinition;
        Stat->BackendName = BackendName;
    }
    const int32_t DeltaChange = Count - Stat->StatValue;
    Stat->StatValue = Count;
    PlayerController->ForceNetUpdate();

    UFortQuestItemDefinitionObjectives* Definition = Cast<UFortQuestItemDefinitionObjectives>(QuestDefinition);
    if (!QuestManager || DeltaChange <= 0 || !Definition)
    {
        return;
    }
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    FFortMcpQuestObjectiveInfo* Objective = nullptr;
    for (int32_t Index = 0; Index < Objectives.Num() && !Objective; ++Index)
    {
        Objective = Objectives[Index].BackendName == BackendName ? &Objectives[Index] : nullptr;
    }
    if (!Objective || (FFortMcpQuestObjectiveInfo::HasHidden() && Objective->bHidden))
    {
        return;
    }
    const bool bObjectiveCompleted = static_cast<int32_t>(Objective->Count) <= Count;
    const uint8_t State = static_cast<uint8_t>(Quest->quest_state);
    const bool bQuestStateCompleted = State == static_cast<uint8_t>(EFortQuestState::GetCompleted()) || State == static_cast<uint8_t>(EFortQuestState::GetClaimed());
    if (AssistingPlayer)
    {
        for (AFortPlayerControllerAthena* Member : PartyAssistMembersOf(PlayerController))
        {
            if (UFortQuestManager* MemberManager = AthenaQuestManagerOf(Member))
            {
                MemberManager->AssistedPlayerUpdatedQuest(PlayerController, QuestDefinition, BackendName, Count, DeltaChange, AssistingPlayer, bObjectiveCompleted, bQuestStateCompleted);
            }
        }
    }
    // 13.00 has HandleQuestUpdated in its place (FortQuestManager.h); its AssistingPlayer stays null for the owner's own
    // event. Before Core called it, a 13.00 player got no toast for a quest moved in the match (a Legacy completed at the
    // landing showed nothing, 2026-12-21).
    else if (UFunction* QuestUpdated = UFortQuestManager::FindStaticFunction_SelfCompletedUpdatedQuest()
        ? UFortQuestManager::FindStaticFunction_SelfCompletedUpdatedQuest() : UFortQuestManager::FindStaticFunction_HandleQuestUpdated())
    {
        Reflection::FParams Params(QuestUpdated, true);
        // HandleQuestUpdated only in 13.00's shape (QuestOwner ... AssistingPlayer): no 12.x build has one, older ones aren't checked.
        if (QuestUpdated == UFortQuestManager::FindStaticFunction_SelfCompletedUpdatedQuest() || (Params.GetAddress(L"QuestOwner") && Params.GetAddress(L"AssistingPlayer")))
        {
            Params.Set(L"QuestOwner", PlayerController);
            Params.Set(L"QuestDef", static_cast<const UFortItemDefinition*>(QuestDefinition));
            Params.Set(L"BackendName", BackendName);
            Params.Set(L"CompletionCount", Count);
            Params.Set(L"DeltaChange", DeltaChange);
            Params.Set(L"ObjectiveCompleted", bObjectiveCompleted);
            Params.Set(L"QuestCompleted", bQuestStateCompleted);
            Params.Call(QuestManager);
        }
    }
    if (!AssistingPlayer)
    {
        UpdatePartyAssistObjective(PlayerController, QuestDefinition, BackendName, Count, bObjectiveCompleted);
    }
    BroadcastQuestObjectiveStateChanged(PlayerController, Quest, Definition, BackendName, Count, Count - DeltaChange, bObjectiveCompleted, bQuestStateCompleted);
}
namespace
{

    // What the conditions read from the zone, the player and the event's target (1.9.1 0x874590).
    struct FGameDifficultyInfo
    {
        DefineUnrealStruct(FGameDifficultyInfo, FortniteGame)
        // Gone from 10.00 (CL-7704164's row has bIsOnboarding at +0x8 instead): reads 0 there.
        DefineOptionalUProperty(int32_t, ContentAccountLevel)
        DefineUProperty(float, Difficulty)
    };

    class AFortGameStateZoneQuests : public UObject
    {
        DefineUnrealClass(AFortGameStateZone, FortniteGame)

    public:
        DefineUStructProperty(FDataTableRowHandle, ZoneDifficultyInfoRow)
    };

    class AFortPawnQuests : public UObject
    {
        DefineUnrealClass(AFortPawn, FortniteGame)

    public:
        DefineUProperty(FGameplayTagContainer, GameplayTags)
    };

    class AGameModeBaseQuests : public UObject
    {
        DefineUnrealClass(AGameModeBase, Engine)
        DefineUFunction(GetNumPlayers)

    public:
        int32_t GetNumPlayers()
        {
            Reflection::FParams Params(StaticFunction_GetNumPlayers());
            return Params.Call(this) ? Params.Take<int32_t>(L"ReturnValue") : 0;
        }
    };

    // The variables a condition can name, lower case (names are case-insensitive, as FNames are, and as FString keys
    // are). Not copyable (Core's TMap isn't): MakeConditionContext fills one in place.
    struct FConditionContext
    {
        TMap<FString, double> Numbers;
        // The enum a number is a value of: the condition names its enumerators ("Item.Rarity >= Rare", 7.10's "Sturdy").
        TMap<FString, Reflection::FEnumInfo*> Enums;
        TMap<FString, const FGameplayTagContainer*> Tags;
    };

    // A set of strings matched with case (Core's FString == ignores case).
    struct FCaseSensitiveStringKeyFuncs
    {
        using KeyInitType = const FString&;
        static constexpr bool bAllowDuplicateKeys = false;

        static KeyInitType GetSetKey(const FString& Element)
        {
            return Element;
        }

        static bool Matches(KeyInitType A, KeyInitType B)
        {
            return wcscmp(*A, *B) == 0;
        }

        static uint32_t GetKeyHash(KeyInitType Key)
        {
            return FCrc::MemCrc_DEPRECATED(*Key, Key.Len() * static_cast<int32_t>(sizeof(wchar_t)));
        }
    };
    using FCaseSensitiveStringSet = TSet<FString, FCaseSensitiveStringKeyFuncs>;

    // The quest conditions' expressions (FortQuestFilterExpressionEvaluator): numbers and variables compared with == !=
    // < <= > >=, a tag variable's HasTag, joined with && || ! (AND OR NOT) and parentheses. A variable the context
    // doesn't hold is an error, and the condition then doesn't hold (the game's evaluation fails the same way).
    class FConditionEvaluator
    {
    public:
        FConditionEvaluator(const FString& InText, const FConditionContext& InContext)
            : Text(InText), Context(InContext)
        {
        }

        TOptional<bool> Evaluate()
        {
            const TOptional<bool> Result = ParseOr();
            SkipSpace();
            if (!Result || Position != Text.Len())
            {
                return Error.IsEmpty() ? Fail(L"unexpected '" + Text.Mid(Position) + L"'") : TOptional<bool>();
            }
            return Result;
        }

        const FString& GetError() const { return Error; }

    private:
        struct FOperand
        {
            FString Token;
            TOptional<double> Number;
            const FGameplayTagContainer* Tags = nullptr;
        };

        TOptional<bool> Fail(const FString& Message)
        {
            if (Error.IsEmpty())
            {
                Error = Message;
            }
            return TOptional<bool>();
        }

        void SkipSpace()
        {
            while (Position < Text.Len() && FChar::IsWhitespace(Text[Position]))
            {
                ++Position;
            }
        }

        bool IsWordChar(int32_t Index) const
        {
            return FChar::IsAlnum(Text[Index]) || Text[Index] == L'_' || Text[Index] == L'.';
        }

        bool Accept(const wchar_t* Symbol)
        {
            SkipSpace();
            const int32_t Length = static_cast<int32_t>(FCString::Strlen(Symbol));
            if (FCString::Strncmp(*Text + Position, Symbol, Length) != 0)
            {
                return false;
            }
            // A word (AND, OR, NOT, HasTag) only as a whole word.
            if (FChar::IsAlpha(Symbol[0]) && Position + Length < Text.Len() && IsWordChar(Position + Length))
            {
                return false;
            }
            Position += Length;
            return true;
        }

        bool AcceptWord(const wchar_t* Word)
        {
            SkipSpace();
            const int32_t Length = static_cast<int32_t>(FCString::Strlen(Word));
            if (Position + Length > Text.Len() || !Text.Mid(Position, Length).Equals(Word, ESearchCase::IgnoreCase))
            {
                return false;
            }
            if (Position + Length < Text.Len() && IsWordChar(Position + Length))
            {
                return false;
            }
            Position += Length;
            return true;
        }

        TOptional<bool> ParseOr()
        {
            TOptional<bool> Left = ParseAnd();
            while (Left && (Accept(L"||") || AcceptWord(L"OR")))
            {
                const TOptional<bool> Right = ParseAnd();
                if (!Right)
                {
                    return TOptional<bool>();
                }
                Left = Left.GetValue() || Right.GetValue();
            }
            return Left;
        }

        TOptional<bool> ParseAnd()
        {
            TOptional<bool> Left = ParseUnary();
            while (Left && (Accept(L"&&") || AcceptWord(L"AND")))
            {
                const TOptional<bool> Right = ParseUnary();
                if (!Right)
                {
                    return TOptional<bool>();
                }
                Left = Left.GetValue() && Right.GetValue();
            }
            return Left;
        }

        TOptional<bool> ParseUnary()
        {
            SkipSpace();
            if (Position + 1 < Text.Len() && Text[Position] == L'!' && Text[Position + 1] != L'=')
            {
                ++Position;
                const TOptional<bool> Operand = ParseUnary();
                return Operand ? TOptional<bool>(!Operand.GetValue()) : TOptional<bool>();
            }
            if (AcceptWord(L"NOT"))
            {
                const TOptional<bool> Operand = ParseUnary();
                return Operand ? TOptional<bool>(!Operand.GetValue()) : TOptional<bool>();
            }
            return ParseComparison();
        }

        TOptional<FOperand> ParseOperand()
        {
            SkipSpace();
            const int32_t Start = Position;
            while (Position < Text.Len() && (FChar::IsAlnum(Text[Position]) || Text[Position] == L'_' || Text[Position] == L'.' || Text[Position] == L'-'))
            {
                ++Position;
            }
            if (Position == Start)
            {
                Fail(Position < Text.Len() ? L"unexpected '" + Text.Mid(Position) + L"'" : FString(L"an operand is missing"));
                return TOptional<FOperand>();
            }

            FOperand Operand;
            Operand.Token = Text.Mid(Start, Position - Start);
            const FString Key = Operand.Token.ToLower();
            wchar_t* End = nullptr;
            const double Value = FCString::Strtod(*Operand.Token, &End);
            if (End && *End == L'\0')
            {
                Operand.Number = Value;
            }
            else if (const double* Number = Context.Numbers.Find(Key))
            {
                Operand.Number = *Number;
            }
            else if (const FGameplayTagContainer* const* Tags = Context.Tags.Find(Key))
            {
                Operand.Tags = *Tags;
            }
            return Operand;
        }

        TOptional<bool> ParseComparison()
        {
            SkipSpace();
            if (Accept(L"("))
            {
                const TOptional<bool> Inner = ParseOr();
                if (!Inner)
                {
                    return TOptional<bool>();
                }
                return Accept(L")") ? Inner : Fail(L"a ')' is missing");
            }

            const TOptional<FOperand> Left = ParseOperand();
            if (!Left)
            {
                return TOptional<bool>();
            }
            const bool bMissingTag = AcceptWord(L"MissingTag");
            if (bMissingTag || AcceptWord(L"HasTag"))
            {
                const TOptional<FOperand> Tag = ParseOperand();
                if (!Tag)
                {
                    return TOptional<bool>();
                }
                if (!Left->Tags)
                {
                    return Fail(L"'" + Left->Token + L"' isn't a tag variable here");
                }
                FGameplayTag Wanted;
                Wanted.TagName = FName(*Tag->Token, FNAME_Find);
                const bool bHasTag = Wanted.IsValid() && Left->Tags->HasTag(Wanted);
                return bMissingTag ? !bHasTag : bHasTag;
            }

            static constexpr const wchar_t* Operators[] = { L"==", L"!=", L"<=", L">=", L"<", L">", L"=" };
            const wchar_t* Operator = nullptr;
            for (const wchar_t* Candidate : Operators)
            {
                if (!Operator && Accept(Candidate))
                {
                    Operator = Candidate;
                }
            }
            if (!Operator)
            {
                if (!Left->Number)
                {
                    return Fail(L"'" + Left->Token + L"' isn't a variable here");
                }
                return Left->Number.GetValue() != 0.0;
            }

            TOptional<FOperand> Right = ParseOperand();
            if (!Right)
            {
                return TOptional<bool>();
            }
            if (Reflection::FEnumInfo* const* Enum = Context.Enums.Find(Left->Token.ToLower()); Enum && !Right->Number)
            {
                const uint8_t Value = (*Enum)->FindValue(*Right->Token);
                Right->Number = Value != Reflection::InvalidEnumValue ? TOptional<double>(static_cast<double>(Value)) : TOptional<double>();
            }
            if (!Left->Number || !Right->Number)
            {
                return Fail(L"'" + (Left->Number ? Right->Token : Left->Token) + L"' isn't a variable here");
            }
            const double A = Left->Number.GetValue();
            const double B = Right->Number.GetValue();
            const FString Op = Operator;
            return Op.Equals(L"==") || Op.Equals(L"=") ? A == B : Op.Equals(L"!=") ? A != B : Op.Equals(L"<=") ? A <= B : Op.Equals(L">=") ? A >= B : Op.Equals(L"<") ? A < B : A > B;
        }

        const FString& Text;
        const FConditionContext& Context;
        int32_t Position = 0;
        FString Error;
    };
}

// The context of an event's conditions, as 1.9.1 builds it (0x874590): the target's variables (a pawn's tags, an
// item's tags, tier and rarity), the player's placement (Athena.Rank), the players in the match, and the zone's
// difficulty. 3.0's (0xE6EE10) adds the player's eliminations (Athena.Kills, the player state's KillScore) and the
// event's own tags, Source.Tags and Target.Tags, which Season 3's challenges ask for: an elimination at a named
// location ("Source.Tags HasTag Athena.Location.POI.TiltedTowers || Target.Tags HasTag ...": the killer's or the
// victim's AFortPoiVolume tags) and the building resources collected ("Target.Tags HasTag Building.Resource.Wood").
// The squadmates the player's client called friends (SquadFriend.Count, SquadPcbFriend.Count: 7.30's (0x1461F50) reads
// the player state's FriendsInSquad.Num() and FriendsInSquadAtPartnerCafe.Num(), filled by ServerSendSquadFriend), which
// complete_athena_friend asks for ("SquadFriend.Count > 0"). The target's own: a building's Building.Level (11.20 0x1C85C90:
// its level counted from 1), a mission's Mission.Tier and Mission.Wave (what OnWaveCompleted last kept, +0x624 and +0x628)
// and Mission.TimeElapsed (its TimerElapsedComponent's). Left out, so conditions on them don't hold, as no granted quest of
// any build asks for them: Pawn.Level, Team.Size and Account.*.
// 11.00's XP table also asks for the players left and the playlist's team size (Athena.PlayersLeft == 50 &&
// Athena.MaxTeamSize < 5: the Survivor medals), the event's context tags (Context.Tags), and the player's weak spot
// streak, elimination streak and last elimination's distance (Athena.WeakSpotCount, Athena.KillStreak,
// Athena.KillDistance: CL-9562734's context 0x1B7B4B0 reads them from the player state), and the team's score
// (Athena.TeamScore, from the team info).
static void MakeConditionContext(FConditionContext& Context, UObject* TargetObject, AFortPlayerController* PlayerController, const FGameplayTagContainer& SourceTags,
    const FGameplayTagContainer& TargetTags, const FGameplayTagContainer* ContextTags = nullptr)
{
    if (AFortPawn* Pawn = Cast<AFortPawn>(TargetObject))
    {
        Context.Tags.FindOrAdd(L"pawn.tags") = &static_cast<FGameplayTagContainer&>(reinterpret_cast<AFortPawnQuests*>(Pawn)->GameplayTags);
    }
    else if (UFortItemDefinition* Item = Cast<UFortItemDefinition>(TargetObject))
    {
        Context.Tags.FindOrAdd(L"item.tags") = &static_cast<FGameplayTagContainer&>(Item->GameplayTags);
        static Reflection::FEnumInfo TierEnum(L"FortniteGame", L"EFortItemTier");
        static Reflection::FEnumInfo RarityEnum(L"FortniteGame", L"EFortRarity");
        Context.Numbers.FindOrAdd(L"item.tier") = static_cast<uint8_t>(Item->Tier);
        Context.Enums.FindOrAdd(L"item.tier") = &TierEnum;
        Context.Numbers.FindOrAdd(L"item.rarity") = Item->GetRarity();
        Context.Enums.FindOrAdd(L"item.rarity") = &RarityEnum;
    }
    else if (ABuildingActor* Building = Cast<ABuildingActor>(TargetObject))
    {
        Context.Numbers.FindOrAdd(L"building.level") = static_cast<int32_t>(Building->CurrentBuildingLevel) + 1;
    }
    else if (AFortMission* Mission = Cast<AFortMission>(TargetObject))
    {
        if (Finder::ResolveMissionLastWaveLive())
        {
            const int32_t* const LastTier = reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(Mission) + Natives::AFortMission_LastTier);
            Context.Numbers.FindOrAdd(L"mission.tier") = LastTier[0];
            Context.Numbers.FindOrAdd(L"mission.wave") = LastTier[1];
        }
        if (float TimeElapsed = 0.0f; Mission->GetMissionTimeElapsed(TimeElapsed))
        {
            Context.Numbers.FindOrAdd(L"mission.timeelapsed") = TimeElapsed;
        }
    }

    if (AFortPlayerStateAthena* PlayerState = PlayerController ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr)
    {
        Context.Numbers.FindOrAdd(L"athena.rank") = static_cast<int32_t>(PlayerState->Place);
        if (AFortPlayerStateAthena::HasKillScore())
        {
            Context.Numbers.FindOrAdd(L"athena.kills") = static_cast<int32_t>(PlayerState->KillScore);
        }
        if (AFortPlayerStateAthena::HasFriendsInSquad())
        {
            Context.Numbers.FindOrAdd(L"squadfriend.count") = PlayerState->FriendsInSquad.Num();
        }
        if (AFortPlayerStateAthena::HasFriendsInSquadAtPartnerCafe())
        {
            Context.Numbers.FindOrAdd(L"squadpcbfriend.count") = PlayerState->FriendsInSquadAtPartnerCafe.Num();
        }
        // 11.00's Popup_WeakSpotStreak (ComplexCustom with Quest.Metadata.HitWeakSpot, "Athena.WeakSpotcount == 5",
        // AccoladeId_066_WeakSpotsInARow) reads the run ABuildingSMActor::OnDamageServer keeps on the player state.
        if (Natives::AFortPlayerStateAthena_WeakSpotCount > 0)
        {
            Context.Numbers.FindOrAdd(L"athena.weakspotcount") = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(PlayerState) + Natives::AFortPlayerStateAthena_WeakSpotCount);
        }
        // The elimination medals: Athena.KillStreak (2 to 6: AccoladeId_002_DoubleKill to _006_MonsterKill;
        // AFortPlayerStateAthena::IncrementKillStreak) and Athena.KillDistance (100 to 250+ metres, and quests'
        // "Athena.KillDistance>=50"): LastKillDistance, which the dead pawn's death handling sets on the killer's.
        if (Natives::AFortPlayerStateAthena_KillStreak > 0)
        {
            Context.Numbers.FindOrAdd(L"athena.killstreak") = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(PlayerState) + Natives::AFortPlayerStateAthena_KillStreak);
        }
        if (Natives::AFortPlayerStateAthena_LastKillDistance > 0)
        {
            Context.Numbers.FindOrAdd(L"athena.killdistance") = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(PlayerState) + Natives::AFortPlayerStateAthena_LastKillDistance);
        }
        // Before 11.00 no code left writes it for a player's elimination (6.21's +0xD34, 7.10's +0xD64, 9.00's +0xDA4 are only
        // read): 11.00's death handling, which sends DownOrElim too, does, as the two pawns' distance in metres (11.11
        // 0x13B5347). "Eliminate an opponent from at least 50m away" and "from less than 5m away" ask for it. The Kill
        // event's target is AFortGameModeZone::Killed's dead pawn (its r9: 6.21 0xEFA412, 7.10 0xF04E22, 9.00 0x138377B,
        // 10.40 0x159CCD6). A driver or a passenger still possesses their own pawn, a B.R.U.T.E.'s driver the mech they sit
        // in; one who flies a Guided Missile possesses the missile, so their own pawn is the one it names.
        static const bool bWritesLastKillDistance = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"DownOrElim") != Reflection::InvalidEnumValue;
        const APawn* const DeadPawn = bWritesLastKillDistance ? nullptr : Cast<APawn>(TargetObject);
        AFortPawn* KillerPawn = DeadPawn ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
        if (AFortRemoteControlledPawnAthena* const Missile = Cast<AFortRemoteControlledPawnAthena>(reinterpret_cast<UObject*>(KillerPawn)))
        {
            KillerPawn = AFortRemoteControlledPawnAthena::HasControllingPlayerPawn() ? Cast<AFortPawn>(static_cast<FWeakObjectPtr>(Missile->ControllingPlayerPawn).Get()) : nullptr;
        }
        if (KillerPawn && AFortPawn::FindStaticFunction_IsDead() && !KillerPawn->IsDead())
        {
            constexpr float CentimetresToMetres = 0.01f;
            Context.Numbers.FindOrAdd(L"athena.killdistance") = KillerPawn->GetDistanceTo(DeadPawn) * CentimetresToMetres;
        }
        // Team Rumble's score medals (TeamRumble_Medal_ScoreMedal*, "Athena.TeamScore >= 50"): the player's team's
        // score, which CL-9562734's context reads from the controller's team info (movd xmm0, [rbx+370h] at 0x1B7BD79,
        // AFortTeamInfoAthena's CurrentTeamScore, the one Team Rumble's mutator adds an elimination to).
        AFortTeamInfo* TeamInfo = static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam);
        UClass* const TeamInfoAthenaClass = TeamInfo ? AFortTeamInfoAthena::StaticClass() : nullptr;
        if (TeamInfoAthenaClass && reinterpret_cast<UObject*>(TeamInfo)->IsA(TeamInfoAthenaClass) && AFortAthenaMutator::HasOnPostEarnedKill()
            && Natives::AFortTeamInfoAthena_CurrentTeamScore > 0)
        {
            Context.Numbers.FindOrAdd(L"athena.teamscore") = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(TeamInfo) + Natives::AFortTeamInfoAthena_CurrentTeamScore);
        }
    }
    UWorld* World = PlayerController ? PlayerController->GetWorld() : nullptr;
    if (UObject* GameMode = World ? reinterpret_cast<UObject*>(World->GetAuthGameMode()) : nullptr)
    {
        Context.Numbers.FindOrAdd(L"player.count") = reinterpret_cast<AGameModeBaseQuests*>(GameMode)->GetNumPlayers();
    }
    UObject* GameState = World ? Cast<AFortGameStateZone>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState)
    {
        FDataTableRowHandle& Handle = reinterpret_cast<AFortGameStateZoneQuests*>(GameState)->ZoneDifficultyInfoRow;
        UDataTable* Table = Handle.DataTable;
        const FName RowName = Handle.RowName;
        if (const FGameDifficultyInfo* Info = Table && !RowName.IsNone() ? Table->FindRow<FGameDifficultyInfo>(RowName, L"AFortGameStateZone::GetZoneDifficultyInfo", false) : nullptr)
        {
            Context.Numbers.FindOrAdd(L"zone.difficulty") = static_cast<float>(Info->Difficulty);
            Context.Numbers.FindOrAdd(L"zone.contentaccountlevel") = static_cast<int32_t>(Info->ContentAccountLevel);
        }
    }
    if (AFortGameStateAthena* AthenaState = GameState ? Cast<AFortGameStateAthena>(GameState) : nullptr)
    {
        // Epic's context (11.40 CL-11039906 +0x1F07630) takes GetPlayersLeft's Total: the alive players and, from 11.00, the
        // alive bots (Core-Backend #525: with Epic's bots PlayersLeft alone was the players only, so the Survivor medals'
        // "Athena.PlayersLeft == 50" never held).
        Context.Numbers.FindOrAdd(L"athena.playersleft") = AthenaState->GetPlayersLeft().Total;
        UFortPlaylistAthena* Playlist = AFortGameStateAthena::HasCurrentPlaylist() ? AthenaState->GetCurrentPlaylist() : nullptr;
        if (Playlist)
        {
            Context.Numbers.FindOrAdd(L"athena.maxteamsize") = static_cast<int32_t>(Playlist->MaxTeamSize);
        }
    }
    Context.Tags.FindOrAdd(L"source.tags") = &SourceTags;
    Context.Tags.FindOrAdd(L"target.tags") = &TargetTags;
    if (ContextTags)
    {
        Context.Tags.FindOrAdd(L"context.tags") = ContextTags;
    }
}
namespace
{

    // A stat row's tags. Rows the game cached (bIsCached) were parsed the same way; Core parses each row once.
    struct FRowTags
    {
        TArray<FName> Target;
        TArray<FName> Source;
        TArray<FName> Context;
    };
}

static TArray<FName> ParseTagNames(const FString& Names)
{
    TArray<FName> Result;
    int32_t Start = 0;
    while (Start <= Names.Len())
    {
        const int32_t Comma = Names.Find(L",", ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
        const FString Entry = Names.Mid(Start, Comma < 0 ? INT_MAX : Comma - Start);
        // Spaces and tabs only, not every whitespace (TrimStartAndEnd).
        int32_t First = 0;
        int32_t Last = Entry.Len();
        while (First < Last && (Entry[First] == L' ' || Entry[First] == L'\t'))
        {
            ++First;
        }
        while (Last > First && (Entry[Last - 1] == L' ' || Entry[Last - 1] == L'\t'))
        {
            --Last;
        }
        const FString Name = Entry.Mid(First, Last - First);
        if (!Name.IsEmpty())
        {
            // A name no tag has can't match any event's tags.
            Result.Add(FName(*Name, FNAME_Find));
        }
        if (Comma < 0)
        {
            break;
        }
        Start = Comma + 1;
    }
    return Result;
}

// Epic caches the parsed tags in the row itself (bIsCached), so they go with it. Core's cache is keyed by the row's
// tag text, not by its address: the stat table can be let go with a match's quest managers and loaded again for
// the next match, its rows at new addresses, often ones another row had before (#274). Keyed by address, such a row
// took the other row's tags: the first match counted the Forbidden location danced at, and in a later match on the
// same server a dance or visit at a different location could match no objective, or the wrong one.
// The key ignores case (FString's): rows whose texts differ only in case parse to the same tags, FNAME_Find ignoring
// case. The reference lasts until the next row is added (the caller reads it at once).
static const FRowTags& RowTagsOf(const FFortQuestObjectiveStatTableRow* Row)
{
    static TMap<FString, FRowTags> Cache;
    const FString& TargetTags = Row->TargetTags;
    const FString& SourceTags = Row->SourceTags;
    const FString& ContextTags = Row->ContextTags;
    FString Key = TargetTags;
    Key += L'\n';
    Key += SourceTags;
    Key += L'\n';
    Key += ContextTags;
    if (const FRowTags* Found = Cache.Find(Key))
    {
        return *Found;
    }
    FRowTags& Added = Cache.FindOrAdd(Key);
    Added.Target = ParseTagNames(TargetTags);
    Added.Source = ParseTagNames(SourceTags);
    Added.Context = ParseTagNames(ContextTags);
    return Added;
}

// The row's tag names: its parsed FStrings before 11.30, its containers' tags from 11.30 (CL-10708866 dropped the
// FStrings, so reading them is a fatal "member not available").
static FRowTags RowTagNamesOf(const FFortQuestObjectiveStatTableRow* Row)
{
    if (!FFortQuestObjectiveStatTableRow::HasTagContainers())
    {
        return RowTagsOf(Row);
    }
    const auto NamesOf = [](const FGameplayTagContainer& Container)
    {
        TArray<FName> Names;
        for (const FGameplayTag& Tag : Container.GameplayTags)
        {
            Names.Add(Tag.TagName);
        }
        return Names;
    };
    FRowTags Tags;
    Tags.Target = NamesOf(Row->TargetTagContainer);
    Tags.Source = NamesOf(Row->SourceTagContainer);
    Tags.Context = NamesOf(Row->ContextTagContainer);
    return Tags;
}

static bool IsOnlyTag(const TArray<FName>& Names, const wchar_t* Tag)
{
    const FName Wanted(Tag, FNAME_Find);
    return Names.Num() == 1 && !Wanted.IsNone() && Names[0] == Wanted;
}

static bool HasAllTags(const TArray<FName>& Wanted, const FGameplayTagContainer& Tags)
{
    return !Wanted.ContainsByPredicate([&Tags](FName Name)
    {
        FGameplayTag Tag;
        Tag.TagName = Name;
        return Name.IsNone() || !Tags.HasTag(Tag);
    });
}

static const FFortQuestObjectiveStatTableRow* StatRowOf(const FDataTableRowHandle& Handle, const wchar_t* ContextString)
{
    UDataTable* Table = Handle.DataTable;
    const FName RowName = Handle.RowName;
    return Table && !RowName.IsNone() ? Table->FindRow<FFortQuestObjectiveStatTableRow>(RowName, ContextString, false) : nullptr;
}

// Whether the row asks for a target with one of RecordedBuildingTags ("damage opponent structures with a minigun, explosives",
// "damage a supply drop as it is falling").
static bool AsksForRecordedBuilding(const FFortQuestObjectiveStatTableRow* Row)
{
    const FGameplayTagContainer Tags = RecordedBuildingTags();
    for (const FGameplayTag& Tag : Tags.GameplayTags)
    {
        if (RowTagNamesOf(Row).Target.Contains(Tag.TagName))
        {
            return true;
        }
    }
    return false;
}

// A stat row takes the event when it is of the event's type and the event has every tag the row names (1.9.1
// 0x87C830).
static bool RowMatches(const FFortQuestObjectiveStatTableRow* Row, uint8_t Type, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags)
{
    if (!Row || static_cast<uint8_t>(Row->Type) != Type || (bSendingRecordedBuildingDamage && !AsksForRecordedBuilding(Row)))
    {
        return false;
    }
    // 11.30 on: the row's own containers, matched as the parsed names are (every row tag, parents matching). Epic's
    // check is likely FFortQuestObjectiveStatTableRow::AreRequirementsSatisfied (21.40), not found in 11.30.
    if (FFortQuestObjectiveStatTableRow::HasTagContainers())
    {
        const FGameplayTagContainer& RowTarget = Row->TargetTagContainer;
        const FGameplayTagContainer& RowSource = Row->SourceTagContainer;
        const FGameplayTagContainer& RowContext = Row->ContextTagContainer;
        return TargetTags.HasAll(RowTarget) && SourceTags.HasAll(RowSource) && ContextTags.HasAll(RowContext);
    }
    const FRowTags& Tags = RowTagsOf(Row);
    return HasAllTags(Tags.Target, TargetTags) && HasAllTags(Tags.Source, SourceTags) && HasAllTags(Tags.Context, ContextTags);
}

// An inline stat's TemplateIds ("AthenaGadget:Item_Name") name the items the event's target has to be; empty is any target.
// No 12.50 or 12.60 quest has one (12.60 FModel sweep of every quest definition), so this is Core's best reading of the
// name: the item definition whose asset name is the id's part after the type. 16.00's crafting quests (Quest_S16_W1_Epic_Q03 and
// _Q06) have one that is an empty string, beside the target tag they ask for: that names no item.
static bool MatchesTemplateIds(const TArray<FString>& TemplateIds, UObject* TargetObject)
{
    if (!TemplateIds.ContainsByPredicate([](const FString& TemplateId) { return !TemplateId.IsEmpty(); }))
    {
        return true;
    }
    UFortItemDefinition* const Item = Cast<UFortItemDefinition>(TargetObject);
    const FString ItemName = Item ? Item->GetName() : FString();
    return Item && TemplateIds.ContainsByPredicate([&ItemName](const FString& TemplateId)
    {
        int32_t Colon = INDEX_NONE;
        return TemplateId.FindChar(L':', Colon) && TemplateId.Mid(Colon + 1).Equals(ItemName, ESearchCase::IgnoreCase);
    });
}

// An inline stat takes the event as a stat row does (RowMatches): the event's type and every tag the stat names, plus its
// TemplateIds. Epic's own test is in the stripped SendStatEventWithTags (12.60's is Core's), so the rows' rule is kept.
static bool InlineStatMatches(const FFortQuestObjectiveStat& Stat, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags,
    const FGameplayTagContainer& ContextTags)
{
    if (static_cast<uint8_t>(Stat.Type) != Type || !MatchesTemplateIds(Stat.TemplateIds, TargetObject))
    {
        return false;
    }
    if (FFortQuestObjectiveStat::HasTagContainers())
    {
        return TargetTags.HasAll(Stat.TargetTags) && SourceTags.HasAll(Stat.SourceTags) && ContextTags.HasAll(Stat.ContextTags);
    }
    // 13.00's TagConditions (its test is in the stripped SendStatEventWithTags too; Core's reading of the entry's fields):
    // every entry's tag is in the container its Type names when Require is set, and isn't when it's clear.
    TStructArray<FInlineObjectiveStatTagCheckEntry>& Conditions = Stat.TagConditions;
    for (int32_t Index = 0; Index < Conditions.Num(); ++Index)
    {
        FInlineObjectiveStatTagCheckEntry& Entry = Conditions[Index];
        const FGameplayTag Tag = Entry.Tag;
        const uint8_t Container = static_cast<uint8_t>(Entry.Type);
        const FGameplayTagContainer& Tags = Container == 0 ? TargetTags : Container == 1 ? SourceTags : ContextTags;
        if (Tag.IsValid() && Tags.HasTag(Tag) != static_cast<bool>(Entry.Require))
        {
            return false;
        }
    }
    return true;
}

// Whether the inline stat asks for a target with one of the tags or a child of one.
static bool AsksForTarget(const FFortQuestObjectiveStat& Stat, const FGameplayTagContainer& Tags)
{
    if (Tags.Num() == 0 || !FFortQuestObjectiveStat::HasTagConditions())
    {
        return false;
    }
    FGameplayTagContainer Asked;
    TStructArray<FInlineObjectiveStatTagCheckEntry>& Conditions = Stat.TagConditions;
    for (int32_t Index = 0; Index < Conditions.Num(); ++Index)
    {
        FInlineObjectiveStatTagCheckEntry& Entry = Conditions[Index];
        if (static_cast<uint8_t>(Entry.Type) == 0 && static_cast<bool>(Entry.Require))
        {
            Asked.AddTag(Entry.Tag);
        }
    }
    return Asked.HasAny(Tags);
}

// Whether the inline stat asks for the match's playlist by its own tag (Party Royale's Athena.Playlist.Papaya), not by a parent of it: nearly
// every challenge asks for Athena.Playlist.
static bool AsksForCurrentPlaylist(const FFortQuestObjectiveStat& Stat)
{
    UFortPlaylistAthena* const Playlist = CurrentPlaylistOf(AFortGameModeAthena::GetCurrent(GWorld));
    if (!Playlist || !FFortQuestObjectiveStat::HasTagConditions())
    {
        return false;
    }
    const FGameplayTagContainer PlaylistTags = Playlist->GameplayTagContainer;
    TStructArray<FInlineObjectiveStatTagCheckEntry>& Conditions = Stat.TagConditions;
    for (int32_t Index = 0; Index < Conditions.Num(); ++Index)
    {
        FInlineObjectiveStatTagCheckEntry& Entry = Conditions[Index];
        if (static_cast<uint8_t>(Entry.Type) != 2 || !static_cast<bool>(Entry.Require))
        {
            continue;
        }
        const FName Asked = static_cast<FGameplayTag>(Entry.Tag).TagName;
        for (const FGameplayTag& Tag : PlaylistTags.GameplayTags)
        {
            if (Tag.TagName == Asked)
            {
                return true;
            }
        }
    }
    return false;
}

// 13.00's feat_damage_dumpster_fire (Building.Type.Prop.Hiding.Dumpster) and feat_damage_structure_burning_flaregun
// (Building.Type.Player).
static bool AsksForBuildingType(const FFortQuestObjectiveStat& Stat)
{
    FGameplayTagContainer Tags;
    const FGameplayTag BuildingType{ FName(L"Building.Type", FNAME_Find) };
    if (BuildingType.IsValid())
    {
        Tags.AddTag(BuildingType);
    }
    return AsksForTarget(Stat, Tags);
}

TArray<TPair<FName, FGameplayTag>> UFortQuestManager::GetObjectivePlaces(UObject* QuestDefinition)
{
    TArray<TPair<FName, FGameplayTag>> Places;
    UFortQuestItemDefinitionObjectives* const Definition = Cast<UFortQuestItemDefinitionObjectives>(QuestDefinition);
    if (!Definition || !FFortMcpQuestObjectiveInfo::HasInlineObjectiveStats() || !FFortQuestObjectiveStat::HasTagConditions())
    {
        return Places;
    }
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    for (int32_t ObjectiveIndex = 0; ObjectiveIndex < Objectives.Num(); ++ObjectiveIndex)
    {
        TStructArray<FFortQuestObjectiveStat>& Stats = Objectives[ObjectiveIndex].InlineObjectiveStats;
        for (int32_t StatIndex = 0; StatIndex < Stats.Num(); ++StatIndex)
        {
            TStructArray<FInlineObjectiveStatTagCheckEntry>& Conditions = Stats[StatIndex].TagConditions;
            for (int32_t Index = 0; Index < Conditions.Num(); ++Index)
            {
                FInlineObjectiveStatTagCheckEntry& Entry = Conditions[Index];
                const FGameplayTag Tag = Entry.Tag;
                // Type 1: the event's source tags, which have the player's places.
                if (static_cast<uint8_t>(Entry.Type) == 1 && static_cast<bool>(Entry.Require) && Tag.TagName.ToString().StartsWith(L"Athena.Location.", ESearchCase::IgnoreCase))
                {
                    Places.Add(TPair<FName, FGameplayTag>(Objectives[ObjectiveIndex].BackendName, Tag));
                }
            }
        }
    }
    return Places;
}

// The first of the objective's inline stats that takes the event, if the build has them. Its condition is the caller's
// to evaluate, as the row's is.
static const FFortQuestObjectiveStat* MatchingInlineStat(FFortMcpQuestObjectiveInfo& Objective, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags)
{
    if (!FFortMcpQuestObjectiveInfo::HasInlineObjectiveStats())
    {
        return nullptr;
    }
    TStructArray<FFortQuestObjectiveStat>& Stats = Objective.InlineObjectiveStats;
    for (int32_t Index = 0; Index < Stats.Num(); ++Index)
    {
        if ((bSendingRecordedBuildingDamage && !AsksForTarget(Stats[Index], RecordedBuildingTags())) || (bSendingBuildingDamage && !AsksForBuildingType(Stats[Index]))
            || (bSendingSocialMatchEvent && !AsksForCurrentPlaylist(Stats[Index])))
        {
            continue;
        }
        if (InlineStatMatches(Stats[Index], Type, TargetObject, TargetTags, SourceTags, ContextTags))
        {
            return &Stats[Index];
        }
    }
    return nullptr;
}

// Calls Listen with the event type of each of the objective's inline stats (RegisterQuest, HasQuestsListeningTo).
template <typename FunctorType>
static void ForEachInlineStatType(FFortMcpQuestObjectiveInfo& Objective, FunctorType&& Listen)
{
    if (!FFortMcpQuestObjectiveInfo::HasInlineObjectiveStats())
    {
        return;
    }
    TStructArray<FFortQuestObjectiveStat>& Stats = Objective.InlineObjectiveStats;
    for (int32_t Index = 0; Index < Stats.Num(); ++Index)
    {
        Listen(static_cast<uint8_t>(Stats[Index].Type));
    }
}

// The objective's row or one of its alternatives takes the event (1.9.1 0x87C750).
static bool ObjectiveMatches(FFortMcpQuestObjectiveInfo& Objective, uint8_t Type, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, const wchar_t* ContextString)
{
    if (RowMatches(StatRowOf(Objective.ObjectiveStatHandle, ContextString), Type, TargetTags, SourceTags, ContextTags))
    {
        return true;
    }
    TStructArray<FDataTableRowHandle>& Alternatives = Objective.AlternativeStatHandles;
    for (int32_t Index = 0; Index < Alternatives.Num(); ++Index)
    {
        if (RowMatches(StatRowOf(Alternatives[Index], ContextString), Type, TargetTags, SourceTags, ContextTags))
        {
            return true;
        }
    }
    return false;
}

// The player controller a registered player's quest manager belongs to (1.9.1 reads it from the player info,
// 0x630450).
static AFortPlayerController* PlayerControllerOf(UFortRegisteredPlayerInfo* PlayerInfo)
{
    static TMap<UFortRegisteredPlayerInfo*, FWeakObjectPtr> Known;
    if (const FWeakObjectPtr* Found = Known.Find(PlayerInfo))
    {
        AFortPlayerController* Cached = static_cast<AFortPlayerController*>(Found->Get());
        if (Cached && static_cast<UFortRegisteredPlayerInfo*>(Cached->MyPlayerInfo) == PlayerInfo)
        {
            return Cached;
        }
        Known.Remove(PlayerInfo);
    }
    const UWorld* const World = GWorld;
    if (!World)
    {
        return nullptr;
    }
    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (PlayerController && static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) == PlayerInfo)
        {
            Known.FindOrAdd(PlayerInfo) = FWeakObjectPtr(PlayerController);
            return PlayerController;
        }
    }
    return nullptr;
}
namespace
{

    // UpdateQuests sent and not yet answered (1.9.1's SaveRequests): their counts are the profile's already, but not
    // yet in the quests' CompletionCounts.
    struct FSaveRequest
    {
        FStatCounts Counts;
        FDateTime Sent;
        // The player's in Battle Royale, else empty.
        FString AccountId;
        // AFortGameModeAthena::MatchSourceJson as it was sent: it can go again once the next match has begun.
        FString MatchSource;
        // Sent again on its own from now on (KeepSaveRequest): the game's answer no longer matters.
        bool bKept = false;
    };

    struct FSaveRequests
    {
        FWeakObjectPtr QuestManager;
        // Oldest first.
        TArray<FSaveRequest> Requests;
    };
}

static TArray<FSaveRequests> SavesInFlight;

// How long a save after a player's match may go without an answer, before it is sent again.
static constexpr float SaveAnswerSeconds = 30.0f;

// Battle Royale: progress the backend didn't take is sent again with the match's results (AFortGameModeAthena's kept
// reports), for a player whose match is over: no later save of theirs would take it along.
static bool KeepSaveRequest(const FSaveRequest& Request)
{
    if (Request.AccountId.IsEmpty() || Request.Counts.Num() == 0)
    {
        return false;
    }
    FString Advance;
    for (const auto& [StatName, Count] : Request.Counts)
    {
        Advance += FString::Printf(TEXT("%s{\"statName\":\"%s\",\"count\":%d}"), Advance.IsEmpty() ? TEXT("") : TEXT(","), *EscapeJsonString(StatName), Count);
    }
    return AFortGameModeAthena::KeepPlayerProgress(TEXT("A player's challenge progress"),
        FString::Printf(TEXT("/fortnite/api/game/v2/profile/%s/dedicated_server/UpdateQuests?profileId=athena&rvn=-1"), *Request.AccountId),
        FString::Printf(TEXT("{\"build\":%u,\"advance\":[%s]%s}"), Packed::Changelist(), *Advance, *Request.MatchSource), Request.Sent);
}

// The quest managers that are gone with their players: nothing hears the answer to what they sent last. The backend tells
// whether it has it already (KeepPlayerProgress).
static void ForgetGoneSaves()
{
    const FDateTime Now = FDateTime::UtcNow();
    for (int32_t Index = SavesInFlight.Num() - 1; Index >= 0; --Index)
    {
        if (SavesInFlight[Index].QuestManager.Get())
        {
            continue;
        }
        TArray<FSaveRequest>& Requests = SavesInFlight[Index].Requests;
        while (Requests.Num() > 0 && (Requests[0].AccountId.IsEmpty() || Now.SecondsSince(Requests[0].Sent) >= SaveAnswerSeconds))
        {
            if (!Requests[0].bKept)
            {
                KeepSaveRequest(Requests[0]);
            }
            Requests.RemoveAt(0);
        }
        if (Requests.Num() == 0)
        {
            SavesInFlight.RemoveAt(Index);
        }
    }
}

static FSaveRequests* SaveRequestsOf(UFortQuestManager* QuestManager, bool bAdd)
{
    ForgetGoneSaves();
    const FWeakObjectPtr Weak(QuestManager);
    for (FSaveRequests& Saves : SavesInFlight)
    {
        if (Saves.QuestManager == Weak)
        {
            return &Saves;
        }
    }
    return bAdd ? &SavesInFlight[SavesInFlight.Add(FSaveRequests{ Weak, {} })] : nullptr;
}
namespace
{

    // The bAthenaUpdateObjectiveOncePerMatch quests (5.40) a quest manager moved in the current match, by definition
    // name, the match being its world's game mode (a server reloads its map for the next match, and a player who plays
    // it again may keep the quest manager). ObjectiveCompletions: every objective the match moved and by how much, for
    // the end-of-match ClientQuestsUpdated (PendingChanges leaves out what a build's client doesn't wait for, saved
    // during the match, and the stats held back from it). bQuestsReported: that ClientQuestsUpdated went out, the
    // progress is no longer held (UFortPlayerControllerAthenaXPComponent::SendEndOfMatchQuests).
    struct FQuestsUpdatedThisMatch
    {
        FWeakObjectPtr QuestManager;
        FWeakObjectPtr GameMode;
        TArray<FName> QuestNames;
        FStatCounts ObjectiveCompletions;
        bool bQuestsReported = false;
    };
}

static TArray<FQuestsUpdatedThisMatch> QuestsUpdatedThisMatch;

static FQuestsUpdatedThisMatch& MatchQuestUpdatesOf(UFortQuestManager* QuestManager, UObject* GameMode)
{
    for (int32_t Index = QuestsUpdatedThisMatch.Num() - 1; Index >= 0; --Index)
    {
        if (!QuestsUpdatedThisMatch[Index].QuestManager.Get())
        {
            QuestsUpdatedThisMatch.RemoveAtSwap(Index);
        }
    }
    const FWeakObjectPtr WeakQuestManager(QuestManager);
    const FWeakObjectPtr WeakGameMode(GameMode);
    for (FQuestsUpdatedThisMatch& Entry : QuestsUpdatedThisMatch)
    {
        if (Entry.QuestManager == WeakQuestManager)
        {
            if (!(Entry.GameMode == WeakGameMode))
            {
                Entry.GameMode = WeakGameMode;
                Entry.QuestNames.Reset();
                Entry.ObjectiveCompletions.Reset();
                Entry.bQuestsReported = false;
            }
            return Entry;
        }
    }
    const int32_t Index = QuestsUpdatedThisMatch.Add(FQuestsUpdatedThisMatch{ WeakQuestManager, WeakGameMode, {}, {} });
    return QuestsUpdatedThisMatch[Index];
}

static TArray<FName>& QuestsUpdatedThisMatchOf(UFortQuestManager* QuestManager, UObject* GameMode)
{
    return MatchQuestUpdatesOf(QuestManager, GameMode).QuestNames;
}

static void NoteObjectiveCompletionThisMatch(UFortQuestManager* QuestManager, UObject* GameMode, const FString& StatName, int32_t Count)
{
    FStatCounts& Completions = MatchQuestUpdatesOf(QuestManager, GameMode).ObjectiveCompletions;
    for (TPair<FString, int32_t>& Completion : Completions)
    {
        if (Completion.Key.Equals(StatName, ESearchCase::IgnoreCase))
        {
            Completion.Value += Count;
            return;
        }
    }
    Completions.Add({ StatName, Count });
}
namespace
{

    // The TimeElapsed objectives a player's quest manager moved in a mission. True the first time.
    struct FTimeElapsedCounted
    {
        FWeakObjectPtr QuestManager;
        FWeakObjectPtr Mission;
        FName BackendName;
    };
}

static TArray<FTimeElapsedCounted> TimeElapsedCounted;

static bool NoteTimeElapsedCounted(UFortQuestManager* QuestManager, UObject* Mission, FName BackendName)
{
    const FWeakObjectPtr WeakQuestManager(QuestManager);
    const FWeakObjectPtr WeakMission(Mission);
    for (int32_t Index = TimeElapsedCounted.Num() - 1; Index >= 0; --Index)
    {
        const FTimeElapsedCounted& Counted = TimeElapsedCounted[Index];
        if (Counted.QuestManager == WeakQuestManager && Counted.Mission == WeakMission && Counted.BackendName == BackendName)
        {
            return false;
        }
        if (!Counted.QuestManager.Get() || !Counted.Mission.Get())
        {
            TimeElapsedCounted.RemoveAtSwap(Index);
        }
    }
    TimeElapsedCounted.Add(FTimeElapsedCounted{ WeakQuestManager, WeakMission, BackendName });
    return true;
}

// 1.9.1 0x8BC420.
static int32_t CountInFlight(UFortQuestManager* QuestManager, const FString& StatName)
{
    int32_t Count = 0;
    if (FSaveRequests* Saves = SaveRequestsOf(QuestManager, false))
    {
        for (const auto& Request : Saves->Requests)
        {
            for (const auto& [Name, Advanced] : Request.Counts)
            {
                Count += Name.Equals(StatName, ESearchCase::IgnoreCase) ? Advanced : 0;
            }
        }
    }
    return Count;
}

// 1.9.1 0x8BDEA0: the pending progress of a stat, matched ignoring case.
static FFortQuestObjectiveCompletion* FindPending(UFortQuestManager* QuestManager, const FString& StatName)
{
    TStructArray<FFortQuestObjectiveCompletion>& Pending = QuestManager->PendingChanges;
    for (int32_t Index = 0; Index < Pending.Num(); ++Index)
    {
        if (static_cast<FString&>(Pending[Index].StatName).Equals(StatName, ESearchCase::IgnoreCase))
        {
            return &Pending[Index];
        }
    }
    return nullptr;
}

// 11.00+, whose match holds its progress to the end (UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress): the
// objective's count so far goes into the server's quest item too, as the client's has it from UpdatedObjectiveStats. The
// Blueprints ask the server's before they send their event again (UFortQuestManager::IsObjectiveWithNameInProgress, 13.30
// 0x298D8F0: AchievedCount below RequiredCount): an XP coin already taken (13.00's BP_ItemCollection_Touch) gave its XP and
// its punch once more each time its player came back to it, and a purple one burst again.
static void RaiseAchievedCount(UFortQuestItem* Quest, FName BackendName, int32_t Count)
{
    if (!Quest || !UFortQuestItem::HasObjectives() || !UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress())
    {
        return;
    }
    const TArray<UFortQuestObjectiveInfo*>& Objectives = Quest->Objectives;
    for (UFortQuestObjectiveInfo* const Objective : Objectives)
    {
        if (Objective && Objective->BackendName == BackendName)
        {
            const int32_t NewCount = FMath::Min<int32_t>(Count, Objective->RequiredCount);
            if (Objective->AchievedCount < NewCount)
            {
                Objective->AchievedCount = NewCount;
            }
            return;
        }
    }
}

static FFortQuestObjectiveCompletion& AddPending(UFortQuestManager* QuestManager, const FString& StatName)
{
    FFortQuestObjectiveCompletion* Entry = FindPending(QuestManager, StatName);
    if (!Entry)
    {
        TStructArray<FFortQuestObjectiveCompletion>& Pending = QuestManager->PendingChanges;
        Entry = &Pending.AddDefaulted();
        Entry->StatName = StatName;
        Entry->Count = 0;
    }
    return *Entry;
}

static void HoldStatsOfQuest(UFortQuestManager* QuestManager, UFortQuestItemDefinitionObjectives* Definition, FStatCounts& Held)
{
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    TStructArray<FFortQuestObjectiveCompletion>& Pending = QuestManager->PendingChanges;
    for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
    {
        const FString StatName = static_cast<FName>(Objectives[Index].BackendName).ToString();
        for (int32_t PendingIndex = Pending.Num() - 1; PendingIndex >= 0; --PendingIndex)
        {
            if (static_cast<FString&>(Pending[PendingIndex].StatName).Equals(StatName, ESearchCase::IgnoreCase))
            {
                Held.Add({ StatName, static_cast<int32_t>(Pending[PendingIndex].Count) });
                Pending.RemoveAt(PendingIndex);
            }
        }
    }
}

// 3.0 0xED1EC0 (UFortQuestManager::UpdateStatsForSingleMatchQuests), which ProcessPendingStatEvents (0xEC9030) runs
// before the pending progress is saved: a quest that must be completed in a single match (bAthenaMustCompleteInSingleMatch)
// counts its objectives whose pending count reaches the objective's Count, and when fewer than it needs
// (ObjectiveCompletionCount, else all of them) are done, "quest was not completed in a single match, clear all stats for
// this quest": its objectives' pending progress isn't saved. Epic's server saved Battle Royale's progress once, at the
// match's end, so that cleared a match's partial progress. Core saves it during the match (SendStatEventWithTagsHK), so
// such progress is held back here instead, not sent, and stays pending, which the client shows, until the quest is
// completed; the match's server goes with its quest managers, which clears what never completed. Returns the held
// back progress, which the caller puts back once the rest is sent.
FStatCounts UFortQuestManager::UpdateStatsForSingleMatchQuests()
{
    FStatCounts Held;
    if (!UFortQuestItemDefinitionObjectives::HasSingleMatch())
    {
        return Held;
    }
    const TArray<UFortQuestItem*>& Quests = CurrentQuests;
    for (int32_t QuestIndex = 0; QuestIndex < Quests.Num(); ++QuestIndex)
    {
        UFortQuestItem* Quest = Quests[QuestIndex];
        UFortQuestItemDefinitionObjectives* Definition = Quest && Quest->quest_state == EFortQuestState::GetActive() ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        if (!Definition || !static_cast<bool>(Definition->bAthenaMustCompleteInSingleMatch))
        {
            continue;
        }
        TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
        const int32_t CompletionCount = UFortQuestItemDefinitionObjectives::HasObjectiveCompletionCount() ? static_cast<int32_t>(Definition->ObjectiveCompletionCount) : 0;
        const int32_t Needed = CompletionCount > 0 ? CompletionCount : Objectives.Num();
        int32_t Completed = 0;
        bool bHasPending = false;
        for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
        {
            const FFortQuestObjectiveCompletion* Entry = FindPending(this, static_cast<FName>(Objectives[Index].BackendName).ToString());
            bHasPending |= Entry != nullptr;
            Completed += Entry && Entry->Count >= static_cast<int32_t>(Objectives[Index].Count) ? 1 : 0;
        }
        if (!bHasPending || Completed >= Needed)
        {
            continue;
        }
        UE_LOG(LogFortQuest, Log, TEXT("UFortQuestManager::UpdateStatsForSingleMatchQuests: %s quest is not completed in this match (%d of %d objectives), its stats are held back"),
            *Definition->GetName(), Completed, Needed);
        HoldStatsOfQuest(this, Definition, Held);
    }
    return Held;
}

// The progress of a quest given in the match goes nowhere but its own end (HandleTransientQuestObjectiveCompleted): the profile
// doesn't have the quest.
static void HoldTransientQuestStats(UFortQuestManager* QuestManager, FStatCounts& Held)
{
    const TArray<UFortQuestItem*>& Quests = QuestManager->CurrentQuests;
    for (UFortQuestItem* const Quest : Quests)
    {
        UFortQuestItemDefinitionObjectives* const Definition = Quest ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        if (Definition && Definition->IsAthenaTransientQuest())
        {
            HoldStatsOfQuest(QuestManager, Definition, Held);
        }
    }
}

static void RestoreHeldStats(UFortQuestManager* QuestManager, const FStatCounts& Held)
{
    for (const auto& [StatName, Count] : Held)
    {
        FFortQuestObjectiveCompletion& Entry = AddPending(QuestManager, StatName);
        Entry.Count = Entry.Count + Count;
    }
}

// Core-Backend counts two kinds of Battle Royale objectives from the match's results (battleroyale/recordresults,
// profiles/athena.js countedFromResults) and skips them in UpdateQuests, so a match counts once: placement
// (AthenaRank rows) and eliminations of players with any weapon (a Kill row whose SourceTags and TargetTags are just
// Homebase.Class, with no condition: killingblow_athena_player, "Eliminate opponents"). The results count players
// only: 6.20's Fortnitemares kills of Cube Monsters (killingblow_athena_deimos_monster, _fiend, _brute: the same
// source, an NPC.CharacterType target) are the quest manager's, and held back here they never reached the profile.
static bool IsCountedFromResults(FFortMcpQuestObjectiveInfo& Objective, const wchar_t* ContextString)
{
    const FFortQuestObjectiveStatTableRow* Row = StatRowOf(Objective.ObjectiveStatHandle, ContextString);
    if (!Row)
    {
        return false;
    }
    const uint8_t Type = static_cast<uint8_t>(Row->Type);
    if (Type == EFortQuestObjectiveStatEvent::GetKill())
    {
        const FString& Condition = Row->Condition;
        const FRowTags Tags = RowTagNamesOf(Row);
        return IsOnlyTag(Tags.Source, L"Homebase.Class") && IsOnlyTag(Tags.Target, L"Homebase.Class") && Condition.Len() == 0;
    }
    // A Creative match has no results (no place), so its AthenaRank (context Athena.Creative) is the quest manager's
    // (AFortGameModeAthena::SendCreativeRankStatEvent, #676).
    return EFortQuestObjectiveStatEvent{ Type }.ToString().EndsWith(L"AthenaRank", ESearchCase::CaseSensitive) && !IsOnlyTag(RowTagNamesOf(Row).Context, L"Athena.Creative");
}

// The pending progress of the objectives Core-Backend counts from the match's results is held back, not sent, and
// put back after the flush (RestoreHeldStats), so it stays pending for the rest of the match. Sent, the backend left
// it out and the server's copy of the profile never moved, so once the request was answered the objective's count
// (the profile's, the requests in flight and the pending progress) fell back, and the client, which shows the
// server's count (UpdatedObjectiveStats), went from 2/3 or 3/3 back to 1/3 at the next elimination (#366). Held, it
// counts up through the match, and the match's results move the profile. A name is held only when every active
// quest's objective of that name is counted from the results, so a name another objective counts still goes.
static FStatCounts HoldStatsCountedFromResults(UFortQuestManager* QuestManager)
{
    FStatCounts Held;
    UFortRegisteredPlayerInfo* PlayerInfo = QuestManager ? Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter()) : nullptr;
    if (!PlayerInfo || PlayerInfo->GetAthenaQuestManager() != QuestManager || !UFortQuestManager::HasCurrentQuests() || !Configuration::Get().IsBattleRoyale())
    {
        return Held;
    }
    TStructArray<FFortQuestObjectiveCompletion>& Pending = QuestManager->PendingChanges;
    if (Pending.Num() == 0)
    {
        return Held;
    }

    TMap<FString, bool> FromResults;
    const TArray<UFortQuestItem*>& Quests = QuestManager->CurrentQuests;
    for (int32_t QuestIndex = 0; QuestIndex < Quests.Num(); ++QuestIndex)
    {
        UFortQuestItem* Quest = Quests[QuestIndex];
        UFortQuestItemDefinitionObjectives* Definition = Quest && Quest->quest_state == EFortQuestState::GetActive() ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        if (!Definition)
        {
            continue;
        }
        const FString DefinitionName = Definition->GetName();
        TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
        for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
        {
            const bool bFromResults = IsCountedFromResults(Objectives[Index], *DefinitionName);
            const FString Key = static_cast<FName>(Objectives[Index].BackendName).ToString().ToLower();
            if (bool* Found = FromResults.Find(Key))
            {
                *Found = *Found && bFromResults;
            }
            else
            {
                FromResults.Add(Key, bFromResults);
            }
        }
    }

    FString Text;
    for (int32_t Index = Pending.Num() - 1; Index >= 0; --Index)
    {
        const FString StatName = static_cast<FString&>(Pending[Index].StatName);
        const bool* Found = FromResults.Find(StatName.ToLower());
        if (!Found || !*Found)
        {
            continue;
        }
        const int32_t HeldCount = static_cast<int32_t>(Pending[Index].Count);
        Held.Add({ StatName, HeldCount });
        Text += FString::Printf(L"%s%s:%d", Text.IsEmpty() ? L"" : L", ", *StatName, HeldCount);
        Pending.RemoveAt(Index);
    }
    if (Held.Num() > 0)
    {
        UE_LOG(LogFortQuest, Log, TEXT("SaveStatEvents for %s: %s held back, the backend counts them from the match's results"), *QuestManager->GetName(), *Text);
    }
    return Held;
}

// The player a Battle Royale quest manager's saves are for.
static FString AthenaAccountIdOf(UFortQuestManager* QuestManager)
{
    UFortRegisteredPlayerInfo* const PlayerInfo = AFortGameModeAthena::GetCurrent(QuestManager) ? Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter()) : nullptr;
    AFortPlayerController* const Controller = PlayerInfo && PlayerInfo->GetAthenaQuestManager() == QuestManager ? PlayerControllerOf(PlayerInfo) : nullptr;
    const APlayerState* const PlayerState = Controller ? static_cast<APlayerState*>(Controller->PlayerState) : nullptr;
    const FString AccountId = PlayerState ? PlayerState->UniqueId.ToString() : FString();
    return BackendRequest::IsAccountId(AccountId) ? AccountId : FString();
}

// Whether the player's match is over, so that no later event of theirs saves what is still pending.
static bool IsMatchOverFor(UFortQuestManager* QuestManager)
{
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(QuestManager);
    if (!GameMode)
    {
        return false;
    }
    UWorld* const World = GameMode->GetWorld();
    AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter()))));
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    return !Controller || !Alive.Contains(Controller) || (GameState && GameState->GamePhase >= EAthenaGamePhase::GetEndGame())
        || MatchQuestUpdatesOf(QuestManager, reinterpret_cast<UObject*>(GameMode)).bQuestsReported;
}

// The saves that had their time to be answered, of the players whose match is over.
static void KeepUnansweredSaves()
{
    const FDateTime Now = FDateTime::UtcNow();
    for (FSaveRequests& Saves : SavesInFlight)
    {
        UFortQuestManager* const QuestManager = static_cast<UFortQuestManager*>(Saves.QuestManager.Get());
        if (!QuestManager || !IsMatchOverFor(QuestManager))
        {
            continue;
        }
        for (FSaveRequest& Request : Saves.Requests)
        {
            if (!Request.bKept && Now.SecondsSince(Request.Sent) >= SaveAnswerSeconds)
            {
                Request.bKept = KeepSaveRequest(Request);
            }
        }
    }
    ForgetGoneSaves();
}

// The profile answered an UpdateQuests (1.9.1 0x8BF800): the request is done, and when it failed its progress is
// pending again, or kept for the backend when the player's match is over.
static void OnStatEventsSaved(UObject* Object, const void* Result)
{
    UFortQuestManager* QuestManager = static_cast<UFortQuestManager*>(Object);
    const bool bSuccess = Result && *static_cast<const uint8_t*>(Result) != 0;
    FSaveRequests* Saves = QuestManager ? SaveRequestsOf(QuestManager, false) : nullptr;
    if (!Saves || Saves->Requests.Num() == 0)
    {
        return;
    }
    const FSaveRequest Request = MoveTemp(Saves->Requests[0]);
    Saves->Requests.RemoveAt(0);
    if (!bSuccess && !Request.bKept && !(IsMatchOverFor(QuestManager) && KeepSaveRequest(Request)))
    {
        UE_LOG(LogFortQuest, Warning, TEXT("UpdateQuests for %s failed, %d update(s) placed back into the queue"), *QuestManager->GetName(), Request.Counts.Num());
        for (const auto& [StatName, Count] : Request.Counts)
        {
            FFortQuestObjectiveCompletion& Entry = AddPending(QuestManager, StatName);
            Entry.Count = Entry.Count + Count;
        }
    }
}

// 1.9.1 0x8CBE80: the progress pending goes to the bound profile as UpdateQuests, through the dedicated server's
// command URL.
static void SaveStatEvents(UFortQuestManager* QuestManager)
{
    TStructArray<FFortQuestObjectiveCompletion>& Pending = QuestManager->PendingChanges;
    if (Pending.Num() == 0)
    {
        return;
    }
    UFortMcpProfileSubgame* Profile = Cast<UFortMcpProfileSubgame>(static_cast<FWeakObjectPtr&>(QuestManager->BoundProfile).Get());
    if (!Profile)
    {
        UE_LOG(LogFortQuest, Warning, TEXT("SaveStatEvents for %s: no profile is bound, the progress stays pending"), *QuestManager->GetName());
        return;
    }
    // As ProcessPendingStatEvents (3.0 0xEC9030) does first.
    FStatCounts Held = QuestManager->UpdateStatsForSingleMatchQuests();
    HoldTransientQuestStats(QuestManager, Held);
    if (Pending.Num() == 0)
    {
        RestoreHeldStats(QuestManager, Held);
        return;
    }

    FStatCounts Request;
    FString Text;
    for (int32_t Index = 0; Index < Pending.Num(); ++Index)
    {
        const FString& StatName = static_cast<FString&>(Pending[Index].StatName);
        const int32_t Count = static_cast<int32_t>(Pending[Index].Count);
        Request.Add({ StatName, Count });
        Text += FString::Printf(L"%s%s:%d", Text.IsEmpty() ? L"" : L", ", *StatName, Count);
    }
    UE_LOG(LogFortQuest, Log, TEXT("SaveStatEvents for %s: %s"), *QuestManager->GetName(), *Text);

    // The request counts as in flight until the profile answers it (OnStatEventsSaved). Without the request's
    // completion delegate nothing would ever answer it, and its counts would add to the profile's for good once the
    // profile has them: every later event would show the objective a count ahead (#179).
    const bool bAnswered = Finder::ResolveOutpostMcpRequestLive();
    FSaveRequests* Saves = bAnswered ? SaveRequestsOf(QuestManager, true) : nullptr;
    if (Saves)
    {
        FSaveRequest& Save = Saves->Requests[Saves->Requests.Add(FSaveRequest{ MoveTemp(Request), FDateTime::UtcNow(), AthenaAccountIdOf(QuestManager), AFortGameModeAthena::MatchSourceJson() })];
        AFortGameModeAthena* const GameMode = Save.AccountId.IsEmpty() ? nullptr : AFortGameModeAthena::GetCurrent(QuestManager);
        if (UWorld* const World = GameMode ? GameMode->GetWorld() : nullptr)
        {
            FTimerHandle AnswerTimerHandle;
            World->GetTimerManager().SetTimer(AnswerTimerHandle, FTimerDelegate::CreateLambda([]() { KeepUnansweredSaves(); }), SaveAnswerSeconds + 1.0f, false);
        }
    }
    FScriptArray& Advance = Pending;
    if (!Profile->UpdateQuests(Advance, QuestManager, &OnStatEventsSaved))
    {
        if (Saves)
        {
            Saves->Requests.RemoveAt(Saves->Requests.Num() - 1);
        }
        UE_LOG(LogFortQuest, Error, TEXT("SaveStatEvents for %s: UpdateQuests couldn't be sent"), *QuestManager->GetName());
    }
    RestoreHeldStats(QuestManager, Held);
}
namespace
{

    // A row of 11.00's XP table (UGameDataBR::QuestEventXPTable, AthenaObjectiveStatXPTable): the stat event it
    // listens to, as an objective's stat row does, and the accolade it earns.
    struct FFortQuestObjectiveStatXPTableRow
    {
        DefineUnrealStruct(FFortQuestObjectiveStatXPTableRow, FortniteGame)
        DefineUProperty(uint8_t, Type)
        DefineUProperty(FGameplayTagContainer, TargetTags)
        DefineUProperty(FGameplayTagContainer, SourceTags)
        DefineUProperty(FGameplayTagContainer, ContextTags)
        DefineUProperty(FGameplayTagContainer, ExcludeContextTags)
        DefineUProperty(FString, Condition)
        DefineUProperty(int32_t, CountThreshhold)
        DefineUProperty(int32_t, MaxCount)
        DefineUProperty(FPrimaryAssetId, AccoladePrimaryAssetId)
        DefineUProperty(bool, bOnceOnly)
    };

    // A row's progress in a player's match (21.40's FXPEventState, UFortQuestManagerComponent_Athena::XPEventState), by
    // XP component: the component goes with its controller, so a later match starts over.
    struct FXPEventState
    {
        FWeakObjectPtr XPComponent;
        FName RowName;
        int32_t Count = 0;
        int32_t TimesGranted = 0;
        // 21.40's FXPEventState::bDisabled: the row earns nothing in this match (a once-a-day accolade already earned
        // today).
        bool bDisabled = false;
    };
}

static TArray<FXPEventState> XPEventStates;
namespace
{

    // What the match keeps of its players for the XP table's rows: the bOnceOnly rows already earned by someone, who
    // eliminated whom, and how often a player knocked down or eliminated another. By game mode, so a later match starts over.
    struct FMatchXPState
    {
        struct FTakedowns
        {
            FWeakObjectPtr Player;
            FWeakObjectPtr Opponent;
            int32_t Count = 0;
        };

        FWeakObjectPtr GameMode;
        TArray<FName> OnceOnlyEarned;
        TArray<FTakedowns> Eliminations;
        TArray<FTakedowns> DownsAndEliminations;

        static int32_t& CountOf(TArray<FTakedowns>& List, const UObject* Player, const UObject* Opponent)
        {
            const FWeakObjectPtr WeakPlayer(const_cast<UObject*>(Player));
            const FWeakObjectPtr WeakOpponent(const_cast<UObject*>(Opponent));
            for (FTakedowns& Entry : List)
            {
                if (Entry.Player == WeakPlayer && Entry.Opponent == WeakOpponent)
                {
                    return Entry.Count;
                }
            }
            return List[List.Add(FTakedowns{ WeakPlayer, WeakOpponent, 0 })].Count;
        }
    };
}

static FMatchXPState& MatchXPStateOf(const AFortPlayerController* PlayerController)
{
    static FMatchXPState State;
    const FWeakObjectPtr GameMode(reinterpret_cast<UObject*>(AFortGameModeAthena::GetCurrent(const_cast<AFortPlayerController*>(PlayerController))));
    if (!(State.GameMode == GameMode))
    {
        State = FMatchXPState();
        State.GameMode = GameMode;
    }
    return State;
}
namespace
{

    // A player's Supercharged XP in the match. 11.00's quest manager keeps it unreflected beside the rested XP InitRestedXp
    // reads (+0x7DC): the season's RestedXpMultiplier (+0x7E8, which 0x1BC61F0 sets from the bound profile's
    // GetActiveSeasonDefinition) and the rested XP the match used (+0x7E4, which QuestObjectiveUpdated subtracts).
    struct FRestedXPState
    {
        FWeakObjectPtr XPComponent;
        float Multiplier = 1.0f;
        int32_t RestedXPAccum = 0;
    };
}

static TArray<FRestedXPState> RestedXPStates;

static FRestedXPState* FindRestedXPState(const UFortPlayerControllerAthenaXPComponent* XPComponent)
{
    const FWeakObjectPtr Weak(const_cast<UFortPlayerControllerAthenaXPComponent*>(XPComponent));
    for (FRestedXPState& State : RestedXPStates)
    {
        if (State.XPComponent == Weak)
        {
            return &State;
        }
    }
    return nullptr;
}
namespace
{

    // 11.00's daily punch card, the athena item MedalsPunchCard:dailypunchcard: medal_punch_list holds the template ids of
    // the medals that punched it today, "" for a punch not made yet. The backend starts a new day's card empty.
    class UFortMedalsPunchCardItem : public UObject
    {
        DefineUnrealClass(UFortMedalsPunchCardItem, FortniteGame)

    public:
        DefineUProperty(TArray<FString>, medal_punch_list)
    };
}

static UFortAccoladeItemDefinition* LoadAccolade(const FPrimaryAssetId& Accolade);

// Whether the player already earned a once-a-day accolade (UFortAccoladeItemDefinition::bOnlyAllowOncePerDay,
// 11.00's AccoladeId_FirstMatchOfDay) today: it is on the daily punch card of the athena profile the quest manager is
// bound to. The client finds the card the same way (CL-9562734 RVA 0x3B62420: the profile's items by the template id
// MedalsPunchCard:dailypunchcard, RVA 0x3B537E0); the server's profile makes its items with itself as their outer.
// 🟡 Epic's server check is compiled out of 11.00; 21.40 disables the row in its XPEventState (bDisabled,
// UFortQuestManagerComponent_Athena::InitializeXpTableState), which is where Core puts it.
static bool IsOnceADayAccoladeEarnedToday(UFortQuestManager* QuestManager, const FPrimaryAssetId& Accolade)
{
    if (!UFortAccoladeItemDefinition::HasOnlyAllowOncePerDay() || !UFortMedalsPunchCardItem::StaticClass())
    {
        return false;
    }
    UObject* Profile = static_cast<FWeakObjectPtr&>(QuestManager->BoundProfile).Get();
    UFortAccoladeItemDefinition* Definition = Profile ? LoadAccolade(Accolade) : nullptr;
    if (!Definition || !Definition->bOnlyAllowOncePerDay)
    {
        return false;
    }
    // The card's entries are the match report's template ids ("Accolades:AccoladeId_FirstMatchOfDay"): their name.
    const FString Name = Accolade.PrimaryAssetName.ToString();
    // An event of the whole match (TimeElapsed) asks for every player in one frame, and a walk of all objects takes about
    // 45 ms: the frame's players share one.
    static TArray<FWeakObjectPtr> PunchCards;
    static FWeakObjectPtr PunchCardsWorld;
    static float PunchCardsTime = -1.0f;
    UWorld* const World = QuestManager->GetWorld();
    const float Now = World ? World->GetTimeSeconds() : -1.0f;
    if (!World || PunchCardsWorld.Get() != reinterpret_cast<UObject*>(World) || PunchCardsTime != Now)
    {
        PunchCards.Reset();
        for (TObjectIterator<UFortMedalsPunchCardItem> It; It; ++It)
        {
            PunchCards.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(*It)));
        }
        PunchCardsWorld = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
        PunchCardsTime = Now;
    }
    for (const FWeakObjectPtr& PunchCard : PunchCards)
    {
        UFortMedalsPunchCardItem* const Card = static_cast<UFortMedalsPunchCardItem*>(PunchCard.Get());
        if (!Card || Card->GetOuter() != Profile)
        {
            continue;
        }
        const TArray<FString>& Punches = Card->medal_punch_list;
        for (const FString& Punch : Punches)
        {
            int32_t Colon = -1;
            if ((Punch.FindChar(L':', Colon) ? Punch.Mid(Colon + 1) : Punch).Equals(Name, ESearchCase::IgnoreCase))
            {
                return true;
            }
        }
    }
    return false;
}

static FXPEventState& XPEventStateOf(UFortQuestManager* QuestManager, UFortPlayerControllerAthenaXPComponent* XPComponent, FName RowName, const FPrimaryAssetId& Accolade)
{
    const FWeakObjectPtr Weak(XPComponent);
    for (FXPEventState& State : XPEventStates)
    {
        if (State.RowName == RowName && State.XPComponent == Weak)
        {
            return State;
        }
    }
    FXPEventState NewState{ Weak, RowName, 0, 0 };
    NewState.bDisabled = IsOnceADayAccoladeEarnedToday(QuestManager, Accolade);
    if (NewState.bDisabled)
    {
        UE_LOG(LogFortQuest, Log, TEXT("XP events: %s already earned %s today (the daily punch card holds it), %s is off for the match"),
            XPComponent->GetOuter() ? *XPComponent->GetOuter()->GetName() : L"", *Accolade.PrimaryAssetName.ToString(),
            *RowName.ToString());
    }
    const int32_t Index = XPEventStates.Add(NewState);
    return XPEventStates[Index];
}

static void ForgetGoneXPComponents()
{
    for (int32_t Index = XPEventStates.Num() - 1; Index >= 0; --Index)
    {
        if (!XPEventStates[Index].XPComponent.Get())
        {
            XPEventStates.RemoveAtSwap(Index);
        }
    }
    for (int32_t Index = RestedXPStates.Num() - 1; Index >= 0; --Index)
    {
        if (!RestedXPStates[Index].XPComponent.Get())
        {
            RestedXPStates.RemoveAtSwap(Index);
        }
    }
}

// The game data's own table, the only one before 12.00.
static UDataTable* GameDataXPTable()
{
    static FWeakObjectPtr Loaded;
    if (UDataTable* Table = static_cast<UDataTable*>(Loaded.Get()))
    {
        return Table;
    }
    UGameDataBR* GameDataBR = UGameDataBR::HasQuestEventXPTable() ? UFortAssetManager::Get().GetGameDataBR() : nullptr;
    UDataTable* Table = GameDataBR ? GameDataBR->QuestEventXPTable.LoadSynchronous() : nullptr;
    if (Table)
    {
        Loaded = FWeakObjectPtr(Table);
        UE_LOG(LogFortQuest, Log, TEXT("XP events: %d rows in %s"), Table->GetRowMap().Num(), *Table->GetName());
    }
    return Table;
}

// 12.00 on the quest managers share a copy of it that the build makes on first use and keeps from garbage collection
// (13.00 0x2883760, which returns at once while there is one): the playlist's QuestEventXPTableOverride, else UGameDataBR's,
// with UFortGlobals::XPEventEntryHotfixes' thresholds and counts. A new quest manager drops it, the next use makes it again.
// The stat events of the bots are left in the builds and take a bOnceOnly row they meet out of it ("XP Stat Event
// 'Splash_First_FirstLanding' is once only and cleared by a bot"), so no player earns it after a bot did.
static UDataTable* QuestEventXPTable(UWorld* World)
{
    if (!Natives::UFortQuestManager_InitializeXPEventTable || !World)
    {
        return GameDataXPTable();
    }
    UDataTable* const Table = Natives::UFortQuestManager_InitializeXPEventTable(World) ? *Natives::UFortQuestManager_XPEventTable : nullptr;
    if (!Table || Table->GetRowMap().Num() <= 0)
    {
        static bool bReported = false;
        if (!bReported)
        {
            bReported = true;
            UE_LOG(LogFortQuest, Error, TEXT("XP events: the quest managers' shared table is %s, so the game data's is read"), Table ? TEXT("empty") : TEXT("not made"));
        }
        return GameDataXPTable();
    }
    static FWeakObjectPtr Reported;
    if (Reported.Get() != Table)
    {
        Reported = FWeakObjectPtr(Table);
        UDataTable* const GameDataTable = GameDataXPTable();
        const FName FirstLanding(L"Splash_First_FirstLanding");
        UE_LOG(LogFortQuest, Log, TEXT("XP events: the quest managers' shared table is made: %d rows (the game data's: %d), Splash_First_FirstLanding %s"), Table->GetRowMap().Num(),
            GameDataTable ? GameDataTable->GetRowMap().Num() : 0, Table->FindRowUnchecked(FirstLanding) ? TEXT("in it") : TEXT("not in it"));
    }
    return Table;
}

void UFortQuestManager::PrepareXPEventTable(UWorld* World)
{
    if (Natives::UFortQuestManager_InitializeXPEventTable)
    {
        QuestEventXPTable(World);
    }
}

// The accolade's definition, loaded: the XP component keeps only accolades the asset manager has in memory.
static UFortAccoladeItemDefinition* LoadAccolade(const FPrimaryAssetId& Accolade)
{
    UClass* AccoladeClass = UFortAccoladeItemDefinition::StaticClass();
    const FString Path = AccoladeClass ? UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(Accolade) : FString();
    UObject* Loaded = Path.Len() > 0 ? LoadObject<UObject>(nullptr, *Path) : nullptr;
    return Loaded && Loaded->IsA(AccoladeClass) ? static_cast<UFortAccoladeItemDefinition*>(Loaded) : nullptr;
}

// 12.00 (CL-11556442): the XP table's Popup_XPCoin_Green, _Blue and _Gold rows name AccoladeId_XPCoin_Green, _Blue and
// _Gold, which no pak of the build holds; only the purple coin's fragment, AccoladeId_XPCoin_Mini (Accolade.Metadata.Survival,
// AthenaAccoladeXP's XPToken_Exploding), was cooked. AthenaAccoladeXP keeps the other coins' rows, one per coin Blueprint:
// XPToken_Placed (BP_ItemCollection_Touch, Athena.Quests.ItemCollect.XPCoin.Green), XPToken_Random (BP_ItemCollection_Touch_Random,
// .Blue) and XPToken_Gold (BP_ItemCollection_Touch_Gold, .Gold). Epic's server half that reads the row is stripped, so where Epic
// found these definitions isn't known; Core takes the cooked fragment's definition for the kind and priority and its curve table
// at the coin's own row for the XP, and the event names the fragment (OutStandIn): the client's FXPEventEntry handler (0x187CF10)
// drops an event whose accolade it can't load and whose SimulatedText is empty, without adding its XP to the bar
// (the XP component's PlayerXp) or broadcasting it to the popups, and the server's OnXPEvent (0x187A6C0 ->
// 0x1868940) leaves it out of PlayerAccolades. A build that has the definitions uses them.
static UFortAccoladeItemDefinition* LoadXPCoinStandIn(const FPrimaryAssetId& Accolade, FName& OutCurveRow, FPrimaryAssetId& OutStandIn)
{
    static TMap<FName, FName> CoinCurveRows;
    if (CoinCurveRows.Num() == 0)
    {
        CoinCurveRows.Add(FName(L"AccoladeId_XPCoin_Green"), FName(L"XPToken_Placed"));
        CoinCurveRows.Add(FName(L"AccoladeId_XPCoin_Blue"), FName(L"XPToken_Random"));
        CoinCurveRows.Add(FName(L"AccoladeId_XPCoin_Gold"), FName(L"XPToken_Gold"));
    }
    const FName* CurveRow = CoinCurveRows.Find(Accolade.PrimaryAssetName);
    if (!CurveRow || !UFortAccoladeItemDefinition::HasXpRewardAmount())
    {
        return nullptr;
    }
    FPrimaryAssetId Fragment = Accolade;
    Fragment.PrimaryAssetName = FName(L"AccoladeId_XPCoin_Mini");
    UFortAccoladeItemDefinition* StandIn = LoadAccolade(Fragment);
    if (StandIn)
    {
        OutCurveRow = *CurveRow;
        OutStandIn = Fragment;
    }
    return StandIn;
}

// The stand-in's XpRewardAmount on the coin's row of its curve table (GetAccoladeXpValue's sum: Value times the row at level 1).
static TOptional<int32_t> XPCoinStandInXp(UFortAccoladeItemDefinition* StandIn, FName CurveRow)
{
    const FScalableFloat& Amount = StandIn->XpRewardAmount;
    // Core's reflected structs are empty C++ types (members sit at reflected offsets), so a handle is never copied by
    // value: the copy is one byte and RowName's write lands past it on the stack (#1012, 12.00 crash in UCurveTable::FindCurve).
    // The handle is built in storage of the build's own struct size instead.
    UScriptStruct* HandleStruct = FCurveTableRowHandle::StaticStruct();
    if (!HandleStruct || HandleStruct->GetPropertiesSize() <= 0)
    {
        return TOptional<int32_t>();
    }
    TArray<uint64_t> Storage;
    Storage.AddZeroed((HandleStruct->GetPropertiesSize() + 7) / 8);
    FCurveTableRowHandle& Row = *reinterpret_cast<FCurveTableRowHandle*>(Storage.GetData());
    Row.CurveTable = Amount.Curve.CurveTable;
    Row.RowName = CurveRow;
    float Scale = 0.0f;
    if (!Row.Eval(1.0f, &Scale, L"XPCoinStandInXp"))
    {
        return TOptional<int32_t>();
    }
    return TOptional<int32_t>(FMath::RoundToInt(Amount.Value * Scale));
}

// A broadcast of one of the quest manager's XP delegates (Epic's Broadcast, ProcessMulticastDelegate), with the
// parameters of its signature.
static void BroadcastXpValueDeltasUpdate(UFortQuestManager* QuestManager, int32_t CombatXp, int32_t SurvivalXp, int32_t MedalBonusXp, int32_t ChallengeXp, int32_t MatchXp, int32_t TotalXp)
{
    static UFunction* const Signature = UFortQuestManager::StaticClass()->FindDelegateSignature(L"OnXpValueDeltasUpdate");
    if (!Signature)
    {
        return;
    }
    Reflection::FParams Params(Signature);
    Params.Set(L"CombatXp", CombatXp);
    Params.Set(L"ServivalXp", SurvivalXp);
    Params.Set(L"MedalBonusXP", MedalBonusXp);
    Params.Set(L"ChallengeXp", ChallengeXp);
    Params.Set(L"MatchXp", MatchXp);
    Params.Set(L"TotalXp", TotalXp);
    const FMulticastScriptDelegate& Delegate = QuestManager->OnXpValueDeltasUpdate;
    Delegate.ProcessMulticastDelegate(Params.GetData());
}

static void BroadcastObjectiveStatXPGranted(UFortQuestManager* QuestManager, FName EventName, uint8_t Priority, int32_t EventXpValue, int32_t TotalXpEarnedInMatch, const FPrimaryAssetId& Accolade,
    int32_t RestedValuePortion, int32_t RestedXPRemaining)
{
    static UFunction* const Signature = UFortQuestManager::StaticClass()->FindDelegateSignature(L"OnObjectiveStatXPGranted");
    if (!Signature)
    {
        return;
    }
    Reflection::FParams Params(Signature, true);
    FXPEventInfo* Event = static_cast<FXPEventInfo*>(Params.GetAddress(L"XPEvent"));
    if (!Event)
    {
        return;
    }
    Event->EventName = EventName;
    Event->Priority = Priority;
    Event->EventXpValue = EventXpValue;
    Event->TotalXpEarnedInMatch = TotalXpEarnedInMatch;
    Event->Accolade = Accolade;
    if (FXPEventInfo::HasRestedValuePortion())
    {
        Event->RestedValuePortion = RestedValuePortion;
    }
    // OnXPEvent (0x139F1E0) sets RestXP from it on every event, so it carries what the player has.
    if (FXPEventInfo::HasRestedXPRemaining())
    {
        Event->RestedXPRemaining = RestedXPRemaining;
    }
    const FMulticastScriptDelegate& Delegate = QuestManager->OnObjectiveStatXPGranted;
    Delegate.ProcessMulticastDelegate(Params.GetData());
}

// 11.00 on: the Accolade stat event of an earned accolade, which the challenges' Accolade rows count: 11.x's and 12.00's
// accolade_first_elimination (source Accolade.Metadata.AdditionalStatEvent.FirstElim), accolade_weapon_specialist
// (a condition on the AdditionalStatEvent.*Specialist source tags), 12.00's 58 accolade_* objectives. The rows have no
// target tags; the source tags they ask for are the accolade definition's GameplayTags (AccoladeId_017_First_Elimination:
// Accolade.Metadata.Combat, Accolade.Metadata.AdditionalStatEvent.FirstElim). No build keeps a sender (no stripped
// typed-wrapper call loads the Accolade type, and 12.00's OnXPEvent 0x187A6C0 only replicates the popup and keeps the
// accolade); best guess at Epic's place: the grant of the XP event, as 21.40's UFortQuestManagerComponent_Athena
// grants it from CheckForXPTriggerOnStatEvent. The XP table has no Accolade rows, so it earns no further XP event.
// It runs inside the event that earned the accolade: the sender's per-event results are kept for that event.
static void SendAccoladeStatEvent(UFortQuestManager* QuestManager, UFortAccoladeItemDefinition* Definition)
{
    static const uint8_t AccoladeType = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Accolade");
    if (AccoladeType == Reflection::InvalidEnumValue || !QuestManager || !Definition)
    {
        return;
    }
    const bool bFlushed = bLastEventFlushed;
    const bool bMatched = bLastEventMatchedObjective;
    const bool bCompleted = bLastEventCompletedObjective;
    const FGameplayTagContainer NoTargetTags;
    QuestManager->SendNamedStatEvent(L"Accolade", Definition, NoTargetTags, Definition->GameplayTags, 1, false);
    bLastEventFlushed = bFlushed;
    bLastEventMatchedObjective = bMatched;
    bLastEventCompletedObjective = bCompleted;
}

// What the match's playlist multiplies its XP events by, 0 when it gives none. 21.40's CheckForXPTriggerOnStatEvent asks
// UFortKismetLibrary::IsXPSystemEnabledForWorld (0x14ACF337A), then takes InMatchXPRewardScalar (0x14ACF33A1). The library's
// function (13.30 0x244AF40, the same as 21.40's 0x149EF17E0) isn't called: it also wants UFortRuntimeOptions' bShowXPWidgets,
// a client's option, and refuses a custom match, whose rewards the backend decides. A build without the function keeps its XP.
static float PlaylistXPScalar(UWorld* World)
{
    AFortGameStateAthena* GameState = World && AFortGameStateAthena::HasCurrentPlaylist() && UFortKismetLibrary::StaticClass() && UFortKismetLibrary::FindStaticFunction_IsXPSystemEnabledForWorld()
        ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    if (!Playlist)
    {
        return 1.0f;
    }
    if (UFortPlaylistAthena::HasRewardsAllowXPProgression() && !Playlist->bRewardsAllowXPProgression)
    {
        return 0.0f;
    }
    if (!UFortPlaylistAthena::HasInMatchXPRewardScalar())
    {
        return 1.0f;
    }
    const FScalableFloat& Scalar = Playlist->InMatchXPRewardScalar;
    return FMath::Max(Scalar.GetValueAtLevel(0.0f), 0.0f);
}

// A row for Creative alone (context Athena.Creative, which only Playlist_PlaygroundV2's tags give): 12.00 on, the playtime
// medals'. No Battle Royale match, Battle Lab or older build has one.
static bool IsCreativeXPEvent(UWorld* World, FName EventName)
{
    const FGameplayTag Creative{ FName(L"Athena.Creative", FNAME_Find) };
    UDataTable* const Table = Creative.IsValid() ? QuestEventXPTable(World) : nullptr;
    const FFortQuestObjectiveStatXPTableRow* const Row = Table ? Table->FindRow<FFortQuestObjectiveStatXPTableRow>(EventName, L"IsCreativeXPEvent", false) : nullptr;
    return Row && static_cast<const FGameplayTagContainer&>(Row->ContextTags).HasTag(Creative);
}

// 15.00 on (GetAccoladeSubtype, which 21.40's CheckForXPTriggerOnStatEvent keeps with the row's count): the XP rules of
// that function. Before, Core's own reading of the table stays, whose medals the challenges of 11.00 to 12.61 count even
// where the build's data gives them no XP.
static bool UsesXPTriggerRules()
{
    static const bool bUses = UFortAccoladeItemDefinition::HasAccoladeSubtype();
    return bUses;
}

// 21.40's ExpectedStatEventWhenNotAlive (0x14ACFCFC0): the events of a player who is out.
static bool ExpectedStatEventWhenNotAlive(uint8_t Type)
{
    static const uint8_t AthenaRank = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaRank");
    static const uint8_t AthenaOutlive = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaOutlive");
    static const uint8_t Death = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Death");
    static const uint8_t PlacementUpdate = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"PlacementUpdate");
    return Type == AthenaRank || Type == AthenaOutlive || Type == Death || Type == PlacementUpdate;
}

// 21.40's ExpectedStatEventInAnyGamePhase (0x14ACFCFB0).
static bool ExpectedStatEventInAnyGamePhase(uint8_t Type)
{
    static const uint8_t Win = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Win");
    return Type == Win || Type == EFortQuestObjectiveStatEvent::GetComplexCustom();
}

// 21.40's CheckForXPTriggerOnStatEvent (0x14ACF3350): XP is for the match from the aircraft until it is decided. The
// elimination that decides it still counts: its events come after EndGame is set (AFortGameModeAthena::IsMatchEndUnderWay).
static bool IsXPGamePhase(const AFortGameStateAthena* GameState, uint8_t Type)
{
    if (!UsesXPTriggerRules() || !GameState || ExpectedStatEventWhenNotAlive(Type) || ExpectedStatEventInAnyGamePhase(Type))
    {
        return true;
    }
    const uint8_t Phase = static_cast<uint8_t>(GameState->GamePhase);
    if (Phase == EAthenaGamePhase::GetEndGame())
    {
        const AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(GameState);
        return GameMode && GameMode->IsMatchEndUnderWay();
    }
    return Phase > EAthenaGamePhase::GetWarmup();
}

// 21.40's bBlockBRXPWhenDead (on by default): a dead player earns no XP, but for the events above and the accolades
// tagged Accolade.Metadata.AllowWhenEliminated (the weapons' damage medals, whose damage is only sent as the pawn dies).
static bool IsXPBlockedWhenDead(const UFortPlayerControllerAthenaXPComponent* XPComponent, const UFortAccoladeItemDefinition* Definition, uint8_t Type)
{
    if (!UsesXPTriggerRules() || ExpectedStatEventWhenNotAlive(Type))
    {
        return false;
    }
    AFortPlayerControllerAthena* const PlayerController = Cast<AFortPlayerControllerAthena>(XPComponent->GetOuter());
    // AFortPlayerController::IsPlayerAlive.
    const AFortPawn* const Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (!PlayerController || (Pawn && !Pawn->IsDead()))
    {
        return false;
    }
    const FGameplayTag AllowWhenEliminated{ FName(L"Accolade.Metadata.AllowWhenEliminated", FNAME_Find) };
    return !AllowWhenEliminated.IsValid() || !static_cast<const FGameplayTagContainer&>(Definition->GameplayTags).HasTag(AllowWhenEliminated);
}

// The XP event a row earns: the accolade's XP goes to the registered XP component's totals by the accolade's kind
// (Accolade.Metadata.Combat, Survival, BonusMedals; the rest as match XP) through OnXpValueDeltasUpdate, then to its
// OnXPEvent through OnObjectiveStatXPGranted, which shows the popup and keeps the accolade for the match's report
// (AFortGameModeAthena's recordresults).
static void GrantXPEvent(UFortQuestManager* QuestManager, UFortPlayerControllerAthenaXPComponent* XPComponent, FName EventName, const FPrimaryAssetId& Accolade, uint8_t Type, int32_t ScalarCount)
{
    UFortAccoladeItemDefinition* Definition = LoadAccolade(Accolade);
    FName StandInRow;
    FPrimaryAssetId StandInAccolade;
    TOptional<int32_t> StandInXp;
    if (!Definition)
    {
        Definition = LoadXPCoinStandIn(Accolade, StandInRow, StandInAccolade);
        StandInXp = Definition ? XPCoinStandInXp(Definition, StandInRow) : TOptional<int32_t>();
        static TArray<FName> Reported;
        if (!Reported.Contains(Accolade.PrimaryAssetName))
        {
            Reported.Add(Accolade.PrimaryAssetName);
            if (StandInXp.IsSet())
            {
                UE_LOG(LogFortQuest, Log, TEXT("XP events: %s's accolade %s isn't in the build, its XP comes from %s's %s row (%d XP), its kind and popup from %s"),
                    *EventName.ToString(), *Accolade.PrimaryAssetName.ToString(),
                    Definition->XpRewardAmount.Curve.CurveTable ? *Definition->XpRewardAmount.Curve.CurveTable->GetName() : L"",
                    *StandInRow.ToString(), StandInXp.GetValue(), *Definition->GetName());
            }
            else
            {
                UE_LOG(LogFortQuest, Warning, TEXT("XP events: %s's accolade %s has no definition"), *EventName.ToString(), *Accolade.PrimaryAssetName.ToString());
            }
        }
        if (!StandInXp.IsSet())
        {
            return;
        }
    }
    if (IsXPBlockedWhenDead(XPComponent, Definition, Type))
    {
        UE_LOG(LogFortQuest, Log, TEXT("XP events: %s is out of the match, no %s"), XPComponent->GetOuter() ? *XPComponent->GetOuter()->GetName() : L"", *EventName.ToString());
        return;
    }
    // A row without a CountThreshhold scales its XP by how often it was earned (15.10: Operation Infiltration's).
    const int32_t AccoladeXp = FMath::Max(StandInXp.IsSet() ? StandInXp.GetValue()
        : UsesXPTriggerRules() && ScalarCount > 0 ? Definition->GetAccoladeXpValueWithCountScalar(ScalarCount) : Definition->GetAccoladeXpValue(), 0);
    const float PlaylistScalar = PlaylistXPScalar(XPComponent->GetWorld());
    const int32_t Xp = PlaylistScalar == 1.0f ? AccoladeXp : FMath::TruncToInt(static_cast<float>(AccoladeXp) * PlaylistScalar + 0.5f);
    // An accolade whose XP is 0 is switched off: no popup, no medal and no Accolade event (15.10's Medal_FirstMatchOfTheDay,
    // Popup_TimeElapsed, Splash_20Bomb and other rows AthenaAccoladeXP gives 0).
    if (Xp <= 0 && UsesXPTriggerRules() && !(UFortAccoladeItemDefinition::HasSecondaryXpValues() && Definition->SecondaryXpValues.Num() > 0))
    {
        return;
    }
    const FGameplayTagContainer& Tags = Definition->GameplayTags;
    const auto HasKind = [&Tags](const wchar_t* Name)
    {
        FGameplayTag Tag;
        Tag.TagName = FName(Name, FNAME_Find);
        return !Tag.TagName.IsNone() && Tags.HasTag(Tag);
    };
    // 21.40 asks in this order (its CheckForXPTriggerOnStatEvent).
    const bool bBonusMedal = HasKind(L"Accolade.Metadata.BonusMedals");
    const bool bChallenge = !bBonusMedal && HasKind(L"Accolade.Metadata.ChallengeCredit");
    const bool bSurvival = !bBonusMedal && !bChallenge && HasKind(L"Accolade.Metadata.Survival");
    const bool bCombat = !bBonusMedal && !bChallenge && !bSurvival && HasKind(L"Accolade.Metadata.Combat");
    // Supercharged XP: while the player has rested XP left, the event is worth the season's RestedXpMultiplier times its
    // XP, the part past its XP (RestedValuePortion) taken from the rested XP, except for an accolade tagged
    // Accolade.Metadata.NoRestedXPContribution. The match report leaves it out of the XP it sends (GetRestedXPAccum),
    // because the backend adds the Supercharged XP itself (superchargeXp), as much as the report's restedXp says.
    const int32_t RestXP = UFortPlayerControllerAthenaXPComponent::HasRestXP() ? FMath::Max<int32_t>(XPComponent->RestXP, 0) : 0;
    FRestedXPState* RestedState = FindRestedXPState(XPComponent);
    int32_t Rested = 0;
    if (RestedState && RestXP > 0 && RestedState->Multiplier > 1.0f && !HasKind(L"Accolade.Metadata.NoRestedXPContribution"))
    {
        Rested = FMath::Min(RestXP, FMath::TruncToInt(static_cast<float>(Xp) * (RestedState->Multiplier - 1.0f) + 0.5f));
        RestedState->RestedXPAccum += Rested;
    }
    const int32_t EventXp = Xp + Rested;
    BroadcastXpValueDeltasUpdate(QuestManager, bCombat ? EventXp : 0, bSurvival ? EventXp : 0, bBonusMedal ? EventXp : 0, bChallenge ? EventXp : 0,
        bCombat || bSurvival || bBonusMedal || bChallenge ? 0 : EventXp, EventXp);
    const int32_t TotalXp = XPComponent->TotalXpEarned;
    BroadcastObjectiveStatXPGranted(QuestManager, EventName, Definition->GetPriority(), EventXp, TotalXp, StandInXp.IsSet() ? StandInAccolade : Accolade, Rested, RestXP - Rested);
    UE_LOG(LogFortQuest, Log, TEXT("XP events: %s earned %s (%d XP%s, %d XP in the match)"), XPComponent->GetOuter() ? *XPComponent->GetOuter()->GetName() : L"",
        *Accolade.PrimaryAssetName.ToString(), EventXp, *(Rested > 0 ? FString::Printf(L", %d of it Supercharged, %d left", Rested, RestXP - Rested) : FString()), TotalXp);
    if (AFortPlayerControllerAthena::IsCreativeMatch(XPComponent) && IsCreativeXPEvent(XPComponent->GetWorld(), EventName))
    {
        if (AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(XPComponent))
        {
            GameMode->ReportCreativeXP(Cast<AFortPlayerControllerAthena>(XPComponent->GetOuter()), Definition,
                Accolade.PrimaryAssetType.Name.ToString() + L":" + Accolade.PrimaryAssetName.ToString(), Xp, XPComponent->HasRestedXPMultiplier() ? Rested : -1);
        }
    }
    // A stand-in's tags are the fragment's, not the missing accolade's: no Accolade event for it. 21.40 (SendEventsForAccolade,
    // 0x14AD1D320) sends it only for an accolade tagged Accolade.Metadata.AdditionalStatEvent.
    if (!StandInXp.IsSet() && (!UsesXPTriggerRules() || HasKind(L"Accolade.Metadata.AdditionalStatEvent")))
    {
        SendAccoladeStatEvent(QuestManager, Definition);
    }
}

// 12.21 to 12.41 keep the exec but not the body: 12.41's UFunction runs the float exec it shares with
// UCaptureComponent::SetProgressDecaySpeed (RVA 0x26B6760), which steps XpAmount and calls the shared empty function.
// Epic's body isn't in any build on hand; best guess at what it did: the amount as one XP event's worth of match XP
// (OnXpValueDeltasUpdate's MatchXp), which the registered XP component's intact OnXpUpdated adds to TotalXpEarned, the
// XP the match report sends (AFortGameModeAthena's recordresults). No Supercharged XP and no popup: it names no accolade.
void UFortQuestManager::GiveAthenaXp(float XpAmount)
{
    UFortRegisteredPlayerInfo* const PlayerInfo = Cast<UFortRegisteredPlayerInfo>(GetOuter());
    AFortPlayerController* const PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
    AFortPlayerControllerAthena* const AthenaController = UFortPlayerControllerAthenaXPComponent::IsAvailable() && HasXPDelegates()
        ? Cast<AFortPlayerControllerAthena>(PlayerController) : nullptr;
    UFortPlayerControllerAthenaXPComponent* const XPComponent = AthenaController ? static_cast<UFortPlayerControllerAthenaXPComponent*>(AthenaController->XPComponent) : nullptr;
    AFortPlayerController* const ReplyTo = UFortCheatManager::ReplyTo ? UFortCheatManager::ReplyTo : PlayerController;
    const int32_t Xp = FMath::TruncToInt(XpAmount);
    if (!XPComponent || Xp <= 0)
    {
        if (ReplyTo)
        {
            ReplyTo->ClientMessage(XPComponent ? FString(L"giveathenaxp needs an amount above 0") : FString(L"giveathenaxp needs a Battle Royale match with match XP"));
        }
        return;
    }
    // Possession registers it (AFortPlayerController::Possess); registering again changes nothing.
    XPComponent->RegisterWithQuestManager(this);
    BroadcastXpValueDeltasUpdate(this, 0, 0, 0, 0, Xp, Xp);
    const int32_t TotalXp = XPComponent->TotalXpEarned;
    UE_LOG(LogFortQuest, Log, TEXT("XP events: %s was given %d XP (giveathenaxp), %d XP in the match"), *GetNameSafe(PlayerController), Xp, TotalXp);
    if (ReplyTo)
    {
        ReplyTo->ClientMessage(FString::Printf(TEXT("Gave %d XP: %d XP in the match, sent to your account when the match ends"), Xp, TotalXp));
    }
}

// 11.00 (CL-9603448): Chapter 2's XP events (the medals, the accolades and their popups) come from the stat events,
// through the XP table's rows (21.40's UFortQuestManagerComponent_Athena::CheckForXPTriggerOnStatEvent, from
// HandleSendStatEvent). 11.00's quest manager holds their delegates (OnObjectiveStatXPGranted, OnXpValueDeltasUpdate),
// but the code went with SendStatEventWithTags: nothing uses FFortQuestObjectiveStatXPTableRow's struct (0x210B670 is
// only its registration). Core broadcasts both to the XP component it registered (RegisterWithQuestManager), whose
// OnXpUpdated and OnXPEvent (0x139F1E0) are intact.
// A row whose event matches (its type, all its target, source and context tags, none of its excluded context tags,
// and its condition) counts the event: a row with a CountThreshhold earns its accolade once the count reaches it (a
// medal tier), one without earns it at each event, up to MaxCount (of what the events count, from 15.00 on; 21.40's 0x14ACF3040
// still has the function). bOnceOnly is once in the match, for the first player of all
// who gets there: its accolades (Splash_First_*) say "First player in the match to touch the ground", "... to get an
// Elim" (11.11's and 11.20's AccoladeId_018_First_Landing, _017_First_Elimination and the other twelve).
static void CheckForXPTriggerOnStatEvent(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count)
{
    AFortPlayerControllerAthena* AthenaController = UFortPlayerControllerAthenaXPComponent::IsAvailable() && UFortQuestManager::HasXPDelegates()
        ? Cast<AFortPlayerControllerAthena>(PlayerController) : nullptr;
    UFortPlayerControllerAthenaXPComponent* XPComponent = AthenaController ? static_cast<UFortPlayerControllerAthenaXPComponent*>(AthenaController->XPComponent) : nullptr;
    UDataTable* Table = XPComponent && Count > 0 ? QuestEventXPTable(PlayerController->GetWorld()) : nullptr;
    if (!Table)
    {
        return;
    }
    // As 21.40's asks first (0x14ACF336A): no XP during a live event's show (12.61's The Device).
    const AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(PlayerController->GetWorld()->GetGameState()));
    if (GameState && GameState->IsBlockingXP())
    {
        static const AFortGameStateAthena* Reported = nullptr;
        if (Reported != GameState)
        {
            Reported = GameState;
            UE_LOG(LogFortQuest, Log, TEXT("XP events: none for now, a mutator blocks the match's XP (a live event)"));
        }
        return;
    }
    if (!IsXPGamePhase(GameState, Type))
    {
        return;
    }
    if (PlaylistXPScalar(PlayerController->GetWorld()) <= 0.0f)
    {
        static const AFortGameStateAthena* Reported = nullptr;
        if (Reported != GameState)
        {
            Reported = GameState;
            UE_LOG(LogFortQuest, Log, TEXT("XP events: none, the match's playlist gives no XP"));
        }
        return;
    }
    // Possession registers it (AFortPlayerController::Possess); this covers a controller that had no quest manager
    // then. Registering again changes nothing.
    XPComponent->RegisterWithQuestManager(QuestManager);
    ForgetGoneXPComponents();
    FMatchXPState& Match = MatchXPStateOf(PlayerController);
    FConditionContext Conditions;
    bool bConditionsMade = false;
    static FCaseSensitiveStringSet ReportedConditions;
    TArray<FName> EarnedEvents;
    TArray<FPrimaryAssetId> EarnedAccolades;
    TArray<int32_t> EarnedScalarCounts;
    for (auto& Pair : Table->GetRowMap())
    {
        const FFortQuestObjectiveStatXPTableRow* Row = reinterpret_cast<const FFortQuestObjectiveStatXPTableRow*>(Pair.Value);
        const FPrimaryAssetId Accolade = Row->AccoladePrimaryAssetId;
        if (static_cast<uint8_t>(Row->Type) != Type || !Accolade.IsValid() || !TargetTags.HasAll(Row->TargetTags) || !SourceTags.HasAll(Row->SourceTags)
            || !ContextTags.HasAll(Row->ContextTags) || ContextTags.HasAny(Row->ExcludeContextTags))
        {
            continue;
        }
        const FString& Condition = Row->Condition;
        if (Condition.Len() > 0)
        {
            if (!bConditionsMade)
            {
                MakeConditionContext(Conditions, TargetObject, PlayerController, SourceTags, TargetTags, &ContextTags);
                bConditionsMade = true;
            }
            FConditionEvaluator Evaluator(Condition, Conditions);
            const TOptional<bool> Holds = Evaluator.Evaluate();
            if (!Holds && !ReportedConditions.Contains(Condition))
            {
                ReportedConditions.Add(Condition);
                UE_LOG(LogFortQuest, Warning, TEXT("Failed to evaluate XP event condition %s: %s!"), *Condition, *Evaluator.GetError());
            }
            if (!Holds.Get(false))
            {
                continue;
            }
        }
        FXPEventState& State = XPEventStateOf(QuestManager, XPComponent, Pair.Key, Accolade);
        const bool bOnceOnly = Row->bOnceOnly;
        if (State.bDisabled || (bOnceOnly && Match.OnceOnlyEarned.Contains(Pair.Key)))
        {
            continue;
        }
        const int32_t Threshold = Row->CountThreshhold;
        const int32_t MaxCount = Row->MaxCount;
        const int32_t Before = State.Count;
        State.Count += Count;
        const bool bEarned = Threshold > 0 ? Before < Threshold && State.Count >= Threshold : MaxCount <= 0 || (UsesXPTriggerRules() ? Before : State.TimesGranted) < MaxCount;
        if (bEarned)
        {
            ++State.TimesGranted;
            if (bOnceOnly)
            {
                Match.OnceOnlyEarned.Add(Pair.Key);
            }
            EarnedEvents.Add(Pair.Key);
            EarnedAccolades.Add(Accolade);
            EarnedScalarCounts.Add(Threshold > 0 ? 0 : State.Count);
        }
    }
    for (int32_t Index = 0; Index < EarnedEvents.Num(); ++Index)
    {
        GrantXPEvent(QuestManager, XPComponent, EarnedEvents[Index], EarnedAccolades[Index], Type, EarnedScalarCounts[Index]);
    }
}

// A Custom row of the XP table, which is earned by its name: it has no tags of its own, and its sender decides.
static void SendCustomXPEvent(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, const FGameplayTagContainer& ContextTags, const wchar_t* RowName)
{
    AFortPlayerControllerAthena* AthenaController = UFortPlayerControllerAthenaXPComponent::IsAvailable() && UFortQuestManager::HasXPDelegates()
        ? Cast<AFortPlayerControllerAthena>(PlayerController) : nullptr;
    UFortPlayerControllerAthenaXPComponent* XPComponent = AthenaController ? static_cast<UFortPlayerControllerAthenaXPComponent*>(AthenaController->XPComponent) : nullptr;
    UDataTable* Table = XPComponent && PlaylistXPScalar(PlayerController->GetWorld()) > 0.0f ? QuestEventXPTable(PlayerController->GetWorld()) : nullptr;
    const FName Name(RowName, FNAME_Find);
    const FFortQuestObjectiveStatXPTableRow* Row = Table && !Name.IsNone() ? Table->FindRow<FFortQuestObjectiveStatXPTableRow>(Name, L"SendCustomXPEvent", false) : nullptr;
    if (!Row || !IsXPGamePhase(Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(PlayerController->GetWorld()->GetGameState())), EFortQuestObjectiveStatEvent::GetCustom()))
    {
        return;
    }
    const FPrimaryAssetId Accolade = Row->AccoladePrimaryAssetId;
    if (static_cast<uint8_t>(Row->Type) != EFortQuestObjectiveStatEvent::GetCustom() || !Accolade.IsValid() || !ContextTags.HasAll(Row->ContextTags) || ContextTags.HasAny(Row->ExcludeContextTags))
    {
        return;
    }
    FXPEventState& State = XPEventStateOf(QuestManager, XPComponent, Name, Accolade);
    const int32_t MaxCount = Row->MaxCount;
    if (State.bDisabled || (MaxCount > 0 && State.TimesGranted >= MaxCount))
    {
        return;
    }
    ++State.TimesGranted;
    GrantXPEvent(QuestManager, XPComponent, Name, Accolade, EFortQuestObjectiveStatEvent::GetCustom(), State.TimesGranted);
}

// The accolades for a way of eliminating (11.00 on), Custom rows of the XP table that no Blueprint and no code of the
// build sends. 🟡 Their senders went with Epic's server; what each is for is its accolade's own text: No Scope "Elim an
// opponent by hip-firing a scoped weapon" (the Feat eliminations_no_ads asks the Kill event for the same: source tags
// without Gameplay.Status.IsTargeting), Watch Your Step "Elim an opponent with falling damage", Payback "Elim someone who
// Eliminated you in the match", Stay Down "Knock or Elim the same player twice in the match". Finishing a knocked down
// player (the DownOrElim event's Quest.Metadata.Player.Finished, 11.11 0x13B5622) is the same takedown and counts once.
static void CheckForTakedownXPEvents(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags)
{
    static const uint8_t Death = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Death");
    static const uint8_t DownOrElim = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"DownOrElim");
    const uint8_t Kill = EFortQuestObjectiveStatEvent::GetKill();
    if (DownOrElim == Reflection::InvalidEnumValue || (Type != Kill && Type != DownOrElim && Type != Death))
    {
        return;
    }
    const APawn* const OtherPawn = Cast<APawn>(TargetObject);
    const UObject* const Other = OtherPawn ? reinterpret_cast<const UObject*>(static_cast<APlayerState*>(OtherPawn->PlayerState)) : nullptr;
    const UObject* const Player = reinterpret_cast<const UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState));
    const auto Has = [](const FGameplayTagContainer& Tags, const wchar_t* Name)
    {
        const FGameplayTag Tag{ FName(Name, FNAME_Find) };
        return !Tag.TagName.IsNone() && Tags.HasTag(Tag);
    };
    FMatchXPState& Match = MatchXPStateOf(PlayerController);
    if (Type == Death)
    {
        // The player's own death, its target the killer's pawn (AFortPlayerControllerAthena::SendDeathStatEvent).
        if (Player && Other && Player != Other)
        {
            ++FMatchXPState::CountOf(Match.Eliminations, Other, Player);
        }
        return;
    }
    if (!Has(TargetTags, L"Homebase.Class"))
    {
        return;
    }
    if (Type == DownOrElim)
    {
        if (Player && Other && Player != Other && !Has(TargetTags, L"Quest.Metadata.Player.Finished") && ++FMatchXPState::CountOf(Match.DownsAndEliminations, Player, Other) == 2)
        {
            SendCustomXPEvent(QuestManager, PlayerController, ContextTags, L"Splash_StayDown");
        }
        return;
    }
    if (Has(SourceTags, L"Weapon.Meta.Scoped") && !Has(SourceTags, L"Gameplay.Status.IsTargeting"))
    {
        SendCustomXPEvent(QuestManager, PlayerController, ContextTags, L"Splash_NoScope");
    }
    if (Has(SourceTags, L"Gameplay.Damage.Environment.Falling"))
    {
        SendCustomXPEvent(QuestManager, PlayerController, ContextTags, L"Splash_WatchYourStep");
    }
    if (Player && Other && FMatchXPState::CountOf(Match.Eliminations, Other, Player) > 0)
    {
        SendCustomXPEvent(QuestManager, PlayerController, ContextTags, L"Splash_Payback");
    }
}

// The player's pet reacts to the stat events its StimuliBanks name (#903), each through its stat row. The quest system
// had this (FPetResponseFromQuestSystem), and it went with the stripped SendStatEventWithTags: 11.01 calls
// ServerTriggerResponse only to pet the pet, 6.00 nowhere. 21.40's UFortQuestManagerComponent_Athena::UpdatePetResponses
// (0x14AD22600), called from HandleSendStatEvent (0x14AD080A0); no build restored here has the component.
static void UpdatePetResponses(AFortPlayerController* PlayerController, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags)
{
    if (!AFortPlayerPawn::HasPetState() || !AFortPlayerPetRepState::IsAvailable())
    {
        return;
    }
    // Logged here, not in Hook(): on an exe without a packer (1.1 to 1.9) that runs before the exe's static
    // initialisers, where any reflection lookup (StaticFindObject) crashes.
    static const bool bLogged = []
    {
        UE_LOG(LogFortQuest, Log, TEXT("Pets: the equipped pet's responses to stat events are restored (UFortPetStimuliBank::QuestTriggers)"));
        return true;
    }();
    (void)bLogged;
    AFortPlayerPawn* Pawn = PlayerController ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<AFortPawn*>(PlayerController->MyFortPawn))) : nullptr;
    AFortPlayerPetRepState* PetState = Pawn ? static_cast<AFortPlayerPetRepState*>(Pawn->PetState) : nullptr;
    UAthenaPetItemDefinition* PetItemDef = PetState ? static_cast<UAthenaPetItemDefinition*>(PetState->PetItemDef) : nullptr;
    if (!PetItemDef)
    {
        return;
    }
    const TArray<UFortPetStimuliBank*>& StimuliBanks = PetItemDef->StimuliBanks;
    for (UFortPetStimuliBank* StimuliBank : StimuliBanks)
    {
        if (!StimuliBank)
        {
            continue;
        }
        TStructArray<FPetResponseFromQuestSystem>& QuestTriggers = StimuliBank->QuestTriggers;
        for (int32_t Index = 0; Index < QuestTriggers.Num(); ++Index)
        {
            FPetResponseFromQuestSystem& Response = QuestTriggers[Index];
            const FFortQuestObjectiveStatTableRow* Row = StatRowOf(Response.ObjectiveStatHandle, L"PetStimuliBank");
            if (!RowMatches(Row, Type, TargetTags, SourceTags, ContextTags))
            {
                continue;
            }
            // "Athena.Rank == 1" for the win, "Item.Rarity >= 4" for the chameleon's collected items.
            const FString& Condition = Row->Condition;
            if (Condition.Len() > 0)
            {
                FConditionContext Conditions;
                MakeConditionContext(Conditions, TargetObject, PlayerController, SourceTags, TargetTags, &ContextTags);
                if (!FConditionEvaluator(Condition, Conditions).Evaluate().Get(false))
                {
                    continue;
                }
            }
            PetState->ServerTriggerResponse(Response);
            static bool bLoggedFirstUse = false;
            if (!bLoggedFirstUse)
            {
                bLoggedFirstUse = true;
                UE_LOG(LogFortQuest, Log, TEXT("Pets: %s had response %s triggered for %g s (first of the server)"), *PetItemDef->GetName(),
                    *static_cast<FGameplayTag&>(Response.ResponseTag).TagName.ToString(), static_cast<float>(Response.ResponseDuration));
            }
        }
    }
}

static void ReportTransientQuest(UFortQuestManager* QuestManager, const UFortItemDefinition* Definition, const TCHAR* What, const FString& Counts)
{
    const FString AccountId = AthenaAccountIdOf(QuestManager);
    if (!AccountId.IsEmpty())
    {
        const FGuid Id = FGuid::NewGuid();
        AFortGameModeAthena::SendPlayerProgress(What, FString::Printf(TEXT("/fortnite/api/game/v2/profile/%s/dedicated_server/UpdateQuests?profileId=athena&rvn=-1"), *AccountId),
            FString::Printf(TEXT("{\"build\":%u,\"reportId\":\"%08X%08X%08X%08X\",\"advance\":[],\"grantedTransientQuests\":[{\"templateId\":\"Quest:%s\",\"objectives\":[%s]}]%s}"), Packed::Changelist(), Id.A, Id.B, Id.C, Id.D,
                *EscapeJsonString(Definition->GetName()), *Counts, *AFortGameModeAthena::MatchSourceJson()));
    }
}

// A quest given in the match that no match can do: its objectives listen to none of the gameplay's events (16.10's
// quest_s16_tower_q07pre, which counts the quests the profile completes). The profile goes on with it.
void UFortQuestManager::HandleTransientQuestGranted(const UFortItemDefinition* QuestDefinition)
{
    UFortQuestItemDefinitionObjectives* const Definition = Cast<UFortQuestItemDefinitionObjectives>(const_cast<UFortItemDefinition*>(QuestDefinition));
    if (!Definition || !FFortMcpQuestObjectiveInfo::HasInlineObjectiveStats())
    {
        return;
    }
    const uint8_t NumGameplayEvents = EFortQuestObjectiveStatEvent::GetNumGameplayEvents();
    bool bHasStats = false;
    bool bHasGameplayStat = false;
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
    {
        ForEachInlineStatType(Objectives[Index], [&](uint8_t Type)
        {
            bHasStats = true;
            bHasGameplayStat |= Type < NumGameplayEvents;
        });
    }
    if (bHasStats && !bHasGameplayStat)
    {
        UE_LOG(LogFortQuest, Log, TEXT("Quests: %s goes on in the profile"), *Definition->GetName());
        ReportTransientQuest(this, Definition, TEXT("A quest given for the profile"), FString());
    }
}

// As the build's own reading (16.10 CL-15913292 0x4B110A4, UFortControllerRequirement_HasQuestToTurnIn's): every objective but
// the one of the event is done.
static bool IsReadyToTurnIn(UFortQuestItem* Quest, UFortQuestItemDefinitionObjectives* Definition)
{
    const int32_t CompletionCount = UFortQuestItemDefinitionObjectives::HasObjectiveCompletionCount() ? static_cast<int32_t>(Definition->ObjectiveCompletionCount) : 0;
    const TArray<UFortQuestObjectiveInfo*>& Objectives = Quest->Objectives;
    int32_t Completed = 0;
    for (const UFortQuestObjectiveInfo* const Objective : Objectives)
    {
        Completed += Objective && Objective->AchievedCount >= Objective->RequiredCount ? 1 : 0;
    }
    return Completed >= (CompletionCount > 0 ? CompletionCount : Objectives.Num()) - 1;
}

// An objective of a quest given in the match is done. With the quest done too, its reward is paid and the backend told: what the
// quest counts for in the profile (its hidden token) is the backend's. Best guess at the place, as Epic's end of such a quest
// (UFortMcpProfileAthena::EndBattleRoyaleGameV2's GrantedTransientQuests) has no caller in the build.
static void HandleTransientQuestObjectiveCompleted(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, UFortQuestItem* Quest)
{
    UFortQuestItemDefinitionObjectives* const Definition = Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition());
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    const int32_t CompletionCount = UFortQuestItemDefinitionObjectives::HasObjectiveCompletionCount() ? static_cast<int32_t>(Definition->ObjectiveCompletionCount) : 0;
    int32_t Completed = 0;
    FString Counts;
    for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
    {
        const FString StatName = static_cast<FName>(Objectives[Index].BackendName).ToString();
        const FFortQuestObjectiveCompletion* const Entry = FindPending(QuestManager, StatName);
        const int32_t Required = Objectives[Index].Count;
        const int32_t Count = Entry ? FMath::Min<int32_t>(Entry->Count, Required) : 0;
        Completed += Count >= Required ? 1 : 0;
        Counts += FString::Printf(TEXT("%s{\"statName\":\"%s\",\"count\":%d}"), Counts.IsEmpty() ? TEXT("") : TEXT(","), *EscapeJsonString(StatName), Count);
    }
    if (Completed < (CompletionCount > 0 ? CompletionCount : Objectives.Num()))
    {
        return;
    }
    Quest->quest_state = EFortQuestState::GetCompleted();
    // The same quest may be given again.
    FStatCounts Held;
    HoldStatsOfQuest(QuestManager, Definition, Held);

    const UFortResourceItemDefinition* const Currency = UFortControllerComponent_InventoryService::GetDefaultGlobalCurrencyItemDefinition();
    const FString CurrencyId = Currency ? L"WorldItem:" + Currency->GetName() : FString();
    int32_t Bars = 0;
    if (UDataTable* const RewardsTable = Currency ? static_cast<UDataTable*>(Definition->RewardsTable) : nullptr)
    {
        for (const TPair<FName, uint8_t*>& Row : RewardsTable->GetRowMap())
        {
            const FFortQuestRewardTableRow* const Reward = reinterpret_cast<const FFortQuestRewardTableRow*>(Row.Value);
            Bars += Reward && static_cast<FName>(Reward->TemplateId).ToString().Equals(CurrencyId, ESearchCase::IgnoreCase) ? static_cast<int32_t>(Reward->Quantity) : 0;
        }
    }
    UE_LOG(LogFortQuest, Log, TEXT("Quests: %s completed %s, given in the match, for %d bars"), *PlayerController->GetName(), *Definition->GetName(), Bars);
    // Best guess: only the build's grant (0x2C386F0) still reaches SavePlayerQuestUpdate, with QuestGiven.
    if (const UFortTandemCharacterData* const Character = UFortControllerComponent_TransientQuests::GetCharacterOf(Definition))
    {
        UFortMcpCollectableCharacter::SavePlayerQuestUpdate(PlayerController, Character->GameplayTag, ESavePlayerQuestUpdate::GetQuestCompleted());
    }
    if (UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(PlayerController))
    {
        InventoryService->PayGlobalCurrency(Bars);
    }
    ReportTransientQuest(QuestManager, Definition, TEXT("A quest given in the match"), Counts);
}

// 1.9.1 0x8CAC40 (SendStatEventWithTags): every active quest's objectives of its current stage that listen to the
// event (its stat row or an alternative, an item event's item, or the custom stat itself, and the row's condition)
// add the event's count to the quest manager's pending progress for their BackendName, once per name; the player's
// client is shown each objective's new count. An event that asked for a flush, or completed an objective, saves the
// progress, except for Battle Royale's controllers (UFortQuestManager::SendStatEventWithTagsHK saves theirs).
// Party Assist (SendStatEventToPartyAssistedQuests): the event is AssistingController's, a member of the squad of This's
// player, and only AssistedQuest, the quest This's player pinned, listens to it. The event's XP is its sender's alone.
static void SendStatEventToQuests(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush,
    UFortQuestItem* AssistedQuest, AFortPlayerController* AssistingController)
{
    UFortRegisteredPlayerInfo* PlayerInfo = This ? Cast<UFortRegisteredPlayerInfo>(This->GetOuter()) : nullptr;
    AFortPlayerController* PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
    AFortPlayerState* const AssistingPlayer = AssistedQuest && AssistingController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(AssistingController->PlayerState))) : nullptr;
    if (AssistedQuest && !AssistingPlayer)
    {
        return;
    }
    const FDataTableRowHandle* CustomStat = static_cast<const FDataTableRowHandle*>(CustomStatName);
    UFortQuestItem* const DirectQuest = Type == EFortQuestObjectiveStatEvent::GetCustom() ? DirectStatQuest : nullptr;
    const bool bCustom = DirectQuest || (CustomStat && (static_cast<UDataTable*>(CustomStat->DataTable) || !static_cast<FName>(CustomStat->RowName).IsNone()));
    // The killer's elimination streak counts this one (AFortPlayerStateAthena::IncrementKillStreak) before the XP table's
    // rows ask for it (Athena.KillStreak). Not a pawn whose death gives no elimination credit (12.00 on: the henchmen's
    // and bosses' bShouldPawnAwardPoints false, as AFortAthenaAIBotController's death handling takes it): 12.60's
    // Splash_UltraElimination and Splash_MonsterElimination rows ("Athena.KillStreak == 5", "== 6") name no target tags,
    // unlike the rows for 2 to 4 (Homebase.Class), so five henchmen in a row gave AccoladeId_005_PentaKill. Best guess
    // at the caller: nothing in 21.40 calls IncrementKillStreak (server code), so Epic's call site is unknown; it is
    // likely with the eliminations, which this filter follows.
    AFortPlayerPawnAthena* const KilledAthenaPawn = Cast<AFortPlayerPawnAthena>(TargetObject);
    const bool bAwardsPoints = !KilledAthenaPawn || !AFortPlayerPawnAthena::HasShouldPawnAwardPoints() || KilledAthenaPawn->bShouldPawnAwardPoints;
    if (PlayerController && !AssistedQuest && !bCustom && Type == EFortQuestObjectiveStatEvent::GetKill() && Natives::AFortPlayerStateAthena_KillStreak > 0 && Cast<AFortPlayerPawn>(TargetObject)
        && bAwardsPoints)
    {
        if (AFortPlayerStateAthena* KillerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))))
        {
            KillerState->IncrementKillStreak();
        }
    }
    if (!PlayerController || !UFortQuestManager::HasCurrentQuests())
    {
        TraceQuestDamage(This, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, PlayerController ? L"no current quest list" : L"no player controller");
        return;
    }

    const uint8_t NumGameplayEvents = EFortQuestObjectiveStatEvent::GetNumGameplayEvents();
    if (!bCustom && Type >= NumGameplayEvents)
    {
        UE_LOG(LogFortQuest, Warning, TEXT("SendStatEventWithTags: Cannot be called with stat type %s!"), *EFortQuestObjectiveStatEvent{ Type }.ToString());
        return;
    }

    UFortItemDefinition* TargetItem = Cast<UFortItemDefinition>(TargetObject);
    const uint8_t NoItemEvent = EFortQuestObjectiveItemEvent::GetMax_None();
    const uint8_t ItemEvent = Type == EFortQuestObjectiveStatEvent::GetCraft() ? static_cast<uint8_t>(EFortQuestObjectiveItemEvent::GetCraft())
        : Type == EFortQuestObjectiveStatEvent::GetCollect() ? static_cast<uint8_t>(EFortQuestObjectiveItemEvent::GetCollect()) : NoItemEvent;
    FConditionContext Conditions;
    bool bConditionsMade = false;
    static FCaseSensitiveStringSet ReportedConditions;
    static const uint8_t TimeElapsed = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"TimeElapsed");
    static const uint8_t TurnInQuest = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"AthenaTurnInQuest");
    const bool bTurnInQuest = !bCustom && TurnInQuest != Reflection::InvalidEnumValue && Type == TurnInQuest;
    TArray<FName>* UpdatedThisMatch = nullptr;

    TArray<FName> Processed;
    TArray<UFortQuestItem*> TransientQuests;
    bool bMatchedObjective = false;
    const TArray<UFortQuestItem*>& Quests = This->CurrentQuests;
    for (int32_t QuestIndex = 0; QuestIndex < Quests.Num(); ++QuestIndex)
    {
        UFortQuestItem* Quest = Quests[QuestIndex];
        if ((AssistedQuest && Quest != AssistedQuest) || (DirectQuest && Quest != DirectQuest))
        {
            continue;
        }
        const uint8_t State = Quest ? static_cast<uint8_t>(Quest->quest_state) : static_cast<uint8_t>(EFortQuestState::GetCompleted());
        UFortQuestItemDefinitionObjectives* Definition = State == static_cast<uint8_t>(EFortQuestState::GetCompleted()) || State == static_cast<uint8_t>(EFortQuestState::GetClaimed()) ? nullptr
            : Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition());
        if (!Definition || (bTurnInQuest && !IsReadyToTurnIn(Quest, Definition)))
        {
            continue;
        }
        const FString DefinitionName = Definition->GetName();
        const int32_t CurrentStage = Quest->CurrentStage;
        // 5.40's "... in different matches" challenges (bAthenaUpdateObjectiveOncePerMatch, 6.00's "Pickup a Legendary
        // Item in different matches"): the quest moves by one the first time an event matches one of its objectives in a
        // match, and no further in that match. Epic's check isn't in any build on hand (SendStatEventWithTags and
        // SaveStatEvents are stripped from 6.00, 7.00 and 8.30 alike), so this follows the flag's name. Epic's server held
        // a match's Battle Royale progress until the match's end; Core saves it during the match
        // (SendStatEventWithTagsHK), so it keeps which quests the quest manager moved in this match, by quest rather
        // than by objective: 7.40's Quest_BR_OT_RegainHealth_Campfire_DifferentMatches has one count-1 objective per
        // stage (1-3) on the same stat row, and the stage moves on as soon as the profile answers, so the next heal tick
        // of the same match would otherwise complete the next stage (#717).
        const bool bOncePerMatch = UFortQuestItemDefinitionObjectives::HasUpdateObjectiveOncePerMatch() && static_cast<bool>(Definition->bAthenaUpdateObjectiveOncePerMatch);
        TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
        for (int32_t ObjectiveIndex = 0; ObjectiveIndex < Objectives.Num(); ++ObjectiveIndex)
        {
            FFortMcpQuestObjectiveInfo& Objective = Objectives[ObjectiveIndex];
            const int32_t Stage = Objective.Stage;
            if (Stage != -1 && Stage != CurrentStage)
            {
                continue;
            }
            const FName BackendName = Objective.BackendName;
            const bool bProcessed = Processed.Contains(BackendName);
            const FFortQuestObjectiveStatTableRow* Row = StatRowOf(Objective.ObjectiveStatHandle, *DefinitionName);
            // 12.50 on: the inline stat that took the event when no row did (its condition is then the one evaluated).
            const FFortQuestObjectiveStat* InlineStat = nullptr;
            if (!bProcessed)
            {
                bool bMatches = false;
                if (DirectQuest)
                {
                    bMatches = BackendName == DirectStatObjective;
                }
                else if (bCustom)
                {
                    FDataTableRowHandle& Handle = Objective.ObjectiveStatHandle;
                    bMatches = static_cast<UDataTable*>(Handle.DataTable) == static_cast<UDataTable*>(CustomStat->DataTable) && static_cast<FName>(Handle.RowName) == static_cast<FName>(CustomStat->RowName);
                }
                else if (static_cast<uint8_t>(Objective.ItemEvent) == NoItemEvent)
                {
                    bMatches = !bSendingBuildingDamage && !bSendingSocialMatchEvent && ObjectiveMatches(Objective, Type, TargetTags, SourceTags, ContextTags, *DefinitionName);
                    // 12.50 on, an objective can hold its stats itself (Storm the Agency's "Land at The Agency" has no row).
                    // One with both moves once: the inline stats are only asked when no row took the event.
                    if (!bMatches)
                    {
                        InlineStat = MatchingInlineStat(Objective, Type, TargetObject, TargetTags, SourceTags, ContextTags);
                        bMatches = InlineStat != nullptr;
                    }
                }
                else if (ItemEvent != NoItemEvent && static_cast<uint8_t>(Objective.ItemEvent) == ItemEvent && TargetItem)
                {
                    TAssetPtr<UFortItemDefinition>& Reference = Objective.ItemReference;
                    UFortItemDefinition* Item = Reference.Get();
                    if (!Item && Reference.ToStringReference().ToString().Len() > 0)
                    {
                        Item = FindObject<UFortItemDefinition>(nullptr, *Reference.ToStringReference().ToString());
                    }
                    bMatches = Item == TargetItem;
                }

                // The row's condition is evaluated against the event's target, the player and the zone, also for an
                // event without a target: the player's AthenaRank holds complete_athena_friend ("SquadFriend.Count > 0",
                // "Play matches with a friend") and the win rows ("Athena.Rank == 1"), which counted every match while
                // a target-less event skipped its condition. 11.00 CL-9562734's UFortQuestManager::
                // CanProgressQuestInCurrentZone (0x1BB5170) builds the condition context (0x1B7B4B0) with no target
                // object and evaluates the rows' conditions, as the XP events' do here.
                const FString Condition = InlineStat ? static_cast<FString&>(InlineStat->Condition) : Row ? static_cast<FString&>(Row->Condition) : FString();
                if (bMatches && (Row || InlineStat) && Condition.Len() > 0)
                {
                    if (!bConditionsMade)
                    {
                        // 11.10's Creative event (CL-9901083, eliminate_fiends_hyena_z): "Context.Tags HasTag Creative.LTM.Hyena_Z || ...".
                        // An assisted event's player is the one who did it.
                        MakeConditionContext(Conditions, TargetObject, AssistedQuest ? AssistingController : PlayerController, SourceTags, TargetTags, &ContextTags);
                        bConditionsMade = true;
                    }
                    FConditionEvaluator Evaluator(Condition, Conditions);
                    const TOptional<bool> Holds = Evaluator.Evaluate();
                    if (!Holds && !ReportedConditions.Contains(Condition))
                    {
                        ReportedConditions.Add(Condition);
                        UE_LOG(LogFortQuest, Warning, TEXT("Failed to evaluate quest condition %s: %s!"), *Condition, *Evaluator.GetError());
                    }
                    // A target-less event whose condition names a variable the context lacks still counts, as before
                    // target-less events had their conditions evaluated, so no older build's objective stops counting.
                    bMatches = Holds.Get(!TargetObject);
                }
                if (!bMatches)
                {
                    continue;
                }
                // "Survive for 30 minutes in the Week 1 Frostnite Challenge 3 times": once a mission, though the mission's
                // event comes again each minute after its 30th (UFortMissionTimerComponent::SendQuestTimeElapsed).
                if (Type == TimeElapsed && TargetObject && !NoteTimeElapsedCounted(This, TargetObject, BackendName))
                {
                    continue;
                }
                bLastEventMatchedObjective = true;
                bMatchedObjective = true;
                if (bOncePerMatch)
                {
                    if (!UpdatedThisMatch)
                    {
                        UWorld* World = PlayerController->GetWorld();
                        UpdatedThisMatch = &QuestsUpdatedThisMatchOf(This, World ? reinterpret_cast<UObject*>(World->GetAuthGameMode()) : nullptr);
                    }
                    if (UpdatedThisMatch->Contains(Definition->GetFName()))
                    {
                        UE_LOG(LogFortQuest, Log, TEXT("SendStatEvent for %s: %s already moved this match, %s waits for the next (bAthenaUpdateObjectiveOncePerMatch)"), *This->GetName(), *DefinitionName,
                            *BackendName.ToString());
                        continue;
                    }
                }
            }

            // The objective's count: the profile's, the requests not yet answered, and the progress pending.
            const FString StatName = BackendName.ToString();
            const int32_t Required = Objective.Count;
            const int32_t Saved = Quest->GetCompletionCount(BackendName) + CountInFlight(This, StatName);
            if (Saved >= Required)
            {
                continue;
            }
            FFortQuestObjectiveCompletion* Entry = bProcessed ? FindPending(This, StatName) : nullptr;
            if (!bProcessed)
            {
                Processed.Add(BackendName);
                Entry = &AddPending(This, StatName);
                const int32_t Added = bOncePerMatch ? 1 : Count;
                Entry->Count = Entry->Count + Added;
                if (bOncePerMatch && UpdatedThisMatch)
                {
                    UpdatedThisMatch->Add(Definition->GetFName());
                }
                if (Cast<AFortPlayerControllerAthena>(PlayerController))
                {
                    UWorld* World = PlayerController->GetWorld();
                    NoteObjectiveCompletionThisMatch(This, World ? reinterpret_cast<UObject*>(World->GetAuthGameMode()) : nullptr, StatName, Added);
                }
            }
            if (!Entry)
            {
                continue;
            }
            int32_t NewCount = Entry->Count + Saved;
            if (NewCount >= Required)
            {
                bFlush = true;
                NewCount = Required;
                bLastEventCompletedObjective = true;
                if (Definition->IsAthenaTransientQuest())
                {
                    TransientQuests.AddUnique(Quest);
                }
            }
            if (Cast<AFortPlayerControllerAthena>(PlayerController))
            {
                RaiseAchievedCount(Quest, BackendName, NewCount);
            }
            ShowObjectiveCount(This, PlayerController, Quest, BackendName, NewCount, AssistingPlayer);
        }
    }
    This->UpdateQuestDisplay(Cast<AFortPlayerControllerAthena>(PlayerController));

    TraceQuestDamage(This, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bMatchedObjective ? L"matched" : L"no matching objective");
    if (Processed.Num() > 0)
    {
        UE_LOG(LogFortQuest, Log, TEXT("SendStatEvent for %s: %d objective(s) listening to event %s%s%s%s"), *This->GetName(), Processed.Num(),
            DirectQuest ? *DirectStatObjective.ToString() : bCustom ? *static_cast<FName>(CustomStat->RowName).ToString() : *EFortQuestObjectiveStatEvent{ Type }.ToString(), bFlush ? L" (flushed)" : L"",
            AssistedQuest ? L", Party Assist from " : L"", AssistedQuest ? *AssistingController->GetName() : L"");
    }
    // Last: what they pay is an event of its own.
    for (UFortQuestItem* const Quest : TransientQuests)
    {
        HandleTransientQuestObjectiveCompleted(This, PlayerController, Quest);
        bLastEventMatchedObjective = true;
        bLastEventCompletedObjective = true;
    }
    bLastEventFlushed = bFlush && Processed.Num() > 0;
    if (bLastEventFlushed && !Cast<AFortPlayerControllerAthena>(PlayerController))
    {
        SaveStatEvents(This);
    }
}

void UFortQuestManager::UpdateQuestDisplay(AFortPlayerControllerAthena* PlayerController)
{
    if (PlayerController && Natives::UFortQuestManager_UpdateQuestDisplay)
    {
        Natives::UFortQuestManager_UpdateQuestDisplay(this, PlayerController);
    }
}

static void SendStatEventWithTagsCore(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush)
{
    SendStatEventToQuests(This, CustomStatName, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush, nullptr, nullptr);
    // After the quests, as 21.40's UFortQuestManagerComponent_Athena::HandleSendStatEvent (0x14AD080A0): the client is told of
    // the challenge's progress first, then of the XP.
    const FDataTableRowHandle* const CustomStat = static_cast<const FDataTableRowHandle*>(CustomStatName);
    const bool bCustom = (Type == EFortQuestObjectiveStatEvent::GetCustom() && DirectStatQuest)
        || (CustomStat && (static_cast<UDataTable*>(CustomStat->DataTable) || !static_cast<FName>(CustomStat->RowName).IsNone()));
    UFortRegisteredPlayerInfo* const PlayerInfo = This ? Cast<UFortRegisteredPlayerInfo>(This->GetOuter()) : nullptr;
    AFortPlayerController* const PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
    if (PlayerController && !bCustom && !bSendingBuildingDamage && !bSendingRecordedBuildingDamage && !bSendingSocialMatchEvent)
    {
        CheckForXPTriggerOnStatEvent(This, PlayerController, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count);
        CheckForTakedownXPEvents(This, PlayerController, Type, TargetObject, TargetTags, SourceTags, ContextTags);
    }
}
#endif

void UFortQuestManager::RegisterQuest(UFortQuestItem* Quest)
{
#if WITH_SERVER_CODE
    const ptrdiff_t ListsOffset = Natives::UFortQuestManager_StatEventQuestsOffset;
    const uint8_t State = Quest && ListsOffset >= 0 ? static_cast<uint8_t>(Quest->quest_state) : static_cast<uint8_t>(EFortQuestState::GetCompleted());
    UFortQuestItemDefinitionObjectives* Definition = State == static_cast<uint8_t>(EFortQuestState::GetCompleted()) || State == static_cast<uint8_t>(EFortQuestState::GetClaimed()) ? nullptr
        : Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition());
    if (!Definition)
    {
        return;
    }
    TArray<UFortQuestItem*>* Lists = reinterpret_cast<TArray<UFortQuestItem*>*>(reinterpret_cast<uintptr_t>(this) + ListsOffset);
    const uint8_t NumLists = EFortQuestObjectiveStatEvent::GetMax_None();
    const auto Listen = [Lists, NumLists, Quest](uint8_t Type)
    {
        if (Type < NumLists)
        {
            Lists[Type].AddUnique(Quest);
        }
    };
    const FString DefinitionName = Definition->GetName();
    const int32_t CurrentStage = Quest->CurrentStage;
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    for (int32_t ObjectiveIndex = 0; ObjectiveIndex < Objectives.Num(); ++ObjectiveIndex)
    {
        FFortMcpQuestObjectiveInfo& Objective = Objectives[ObjectiveIndex];
        const int32_t Stage = Objective.Stage;
        if (Stage != -1 && Stage != CurrentStage)
        {
            continue;
        }
        const uint8_t ItemEvent = static_cast<uint8_t>(Objective.ItemEvent);
        if (ItemEvent == static_cast<uint8_t>(EFortQuestObjectiveItemEvent::GetCraft()))
        {
            Listen(static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetCraft()));
        }
        else if (ItemEvent == static_cast<uint8_t>(EFortQuestObjectiveItemEvent::GetCollect()))
        {
            Listen(static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetCollect()));
        }
        if (const FFortQuestObjectiveStatTableRow* Row = StatRowOf(Objective.ObjectiveStatHandle, *DefinitionName))
        {
            Listen(static_cast<uint8_t>(Row->Type));
        }
        TStructArray<FDataTableRowHandle>& Alternatives = Objective.AlternativeStatHandles;
        for (int32_t Index = 0; Index < Alternatives.Num(); ++Index)
        {
            if (const FFortQuestObjectiveStatTableRow* Row = StatRowOf(Alternatives[Index], *DefinitionName))
            {
                Listen(static_cast<uint8_t>(Row->Type));
            }
        }
        // 12.50 on: an objective's inline stats, or the native senders' check skips their events (12.60's Land).
        ForEachInlineStatType(Objective, Listen);
    }
#endif
}

static void RegisterCurrentQuests(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    const ptrdiff_t ListsOffset = Natives::UFortQuestManager_StatEventQuestsOffset;
    if (ListsOffset < 0 || !UFortQuestManager::HasCurrentQuests())
    {
        return;
    }
    TArray<UFortQuestItem*>* Lists = reinterpret_cast<TArray<UFortQuestItem*>*>(reinterpret_cast<uintptr_t>(QuestManager) + ListsOffset);
    const uint8_t NumLists = EFortQuestObjectiveStatEvent::GetMax_None();
    for (uint8_t Type = 0; Type < NumLists; ++Type)
    {
        Lists[Type].Reset();
    }
    const TArray<UFortQuestItem*>& Quests = QuestManager->CurrentQuests;
    for (int32_t QuestIndex = 0; QuestIndex < Quests.Num(); ++QuestIndex)
    {
        QuestManager->RegisterQuest(Quests[QuestIndex]);
    }
    // Party Assist: the quests the squad's other members pinned listen to this player's events too
    // (SendStatEventToPartyAssistedQuests), so the native senders' check has to let their event types through. The lists
    // aren't the quests' owner: only their Num is read (Finder::ResolveQuestStatEventListenersLive), no item of theirs.
    for (const TPair<UFortQuestManager*, UFortQuestItem*>& Assisted : PartyAssistedQuestsOf(QuestManager))
    {
        QuestManager->RegisterQuest(Assisted.Value);
    }
    if (bTraceQuestDamage)
    {
        const uint8_t Damage = static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetDamage());
        UE_LOG(LogFortQuest, Log, TEXT("Quest Damage: %s registered %d current quest(s), %d listening to Damage"), *QuestManager->GetName(), Quests.Num(), Damage < NumLists ? Lists[Damage].Num() : 0);
    }
#endif
}

static UFortQuestManager* AthenaQuestManagerOf(AFortPlayerController* PlayerController)
{
    UFortRegisteredPlayerInfo* const PlayerInfo = PlayerController ? static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) : nullptr;
    return PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr;
}

// Party Assist: the other players of PlayerController's party.
// Core's: Epic's test went with the server code, and the server keeps no party. The player's squad (their team's members
// with their SquadId) is the nearest it has: a party is matched into one squad, and in the large team modes it bounds
// the help to the four the HUD's squad list shows instead of the whole team.
static TArray<AFortPlayerControllerAthena*> PartyAssistMembersOf(AFortPlayerController* PlayerController)
{
    TArray<AFortPlayerControllerAthena*> Members;
#if WITH_SERVER_CODE
    AFortPlayerStateAthena* const PlayerState = PlayerController && UFortQuestManager::HasPartyAssist()
        ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    AFortTeamInfo* const Team = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
    if (!Team)
    {
        return Members;
    }
    const bool bSquads = AFortPlayerStateAthena::HasSquadId();
    const TArray<AController*>& TeamMembers = Team->TeamMembers;
    for (int32_t Index = 0; Index < TeamMembers.Num(); ++Index)
    {
        AFortPlayerControllerAthena* const Member = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(TeamMembers[Index]));
        AFortPlayerStateAthena* const MemberState = Member && static_cast<AFortPlayerController*>(Member) != PlayerController
            ? Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Member->PlayerState))) : nullptr;
        if (MemberState && (!bSquads || static_cast<uint8_t>(MemberState->SquadId) == static_cast<uint8_t>(PlayerState->SquadId)))
        {
            Members.Add(Member);
        }
    }
#endif
    return Members;
}

// Party Assist: the pinned quests QuestManager's player helps with, each with its owner's quest manager, as the
// player's PartyAssistedMemberData lists them.
static TArray<TPair<UFortQuestManager*, UFortQuestItem*>> PartyAssistedQuestsOf(UFortQuestManager* QuestManager)
{
    TArray<TPair<UFortQuestManager*, UFortQuestItem*>> Assisted;
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* const PlayerInfo = QuestManager && UFortQuestManager::HasPartyAssist() ? Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter()) : nullptr;
    AFortPlayerControllerAthena* const PlayerController = PlayerInfo && PlayerInfo->GetAthenaQuestManager() == QuestManager
        ? Cast<AFortPlayerControllerAthena>(PlayerControllerOf(PlayerInfo)) : nullptr;
    if (!PlayerController)
    {
        return Assisted;
    }
    TStructArray<FPartyAssistQuestData>& MemberData = PlayerController->PartyAssistedMemberData;
    for (int32_t Index = 0; Index < MemberData.Num(); ++Index)
    {
        AFortPlayerState* const AssistedPlayer = MemberData[Index].AssistedPlayer;
        UFortQuestManager* const AssistedManager = AssistedPlayer ? AthenaQuestManagerOf(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(AssistedPlayer->GetOwner()))) : nullptr;
        UFortQuestItem* const AssistedQuest = AssistedManager && AssistedManager != QuestManager ? AssistedManager->GetPartyAssistedQuest() : nullptr;
        if (AssistedQuest && AssistedQuest->GetQuestDefinition() == static_cast<UFortItemDefinition*>(MemberData[Index].AssistedQuestDef))
        {
            Assisted.Emplace(AssistedManager, AssistedQuest);
        }
    }
#endif
    return Assisted;
}

// Party Assist: Quest, which QuestManager's player (AssistedPlayer) pinned, as an entry of a squad member's
// PartyAssistedMemberData: the objectives of the quest's stage with their counts so far (the profile's, the saves not
// yet answered and the progress pending).
static void WritePartyAssistQuestData(FPartyAssistQuestData& Data, UFortQuestManager* QuestManager, UFortQuestItem* Quest, AFortPlayerState* AssistedPlayer)
{
#if WITH_SERVER_CODE
    UFortQuestItemDefinitionObjectives* const Definition = Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition());
    const int32_t CurrentStage = Quest->CurrentStage;
    Data.AssistedQuestDef = Definition;
    Data.AssistedPlayer = AssistedPlayer;
    Data.CurrentQuestStage = CurrentStage;
    Data.QuestCompleted = false;
    TStructArray<FPartyAssistObjectiveData>& Written = Data.Objectives;
    TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
    for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
    {
        FFortMcpQuestObjectiveInfo& Objective = Objectives[Index];
        const int32_t Stage = Objective.Stage;
        if (Stage != -1 && Stage != CurrentStage)
        {
            continue;
        }
        const FName BackendName = Objective.BackendName;
        const FString StatName = BackendName.ToString();
        const FFortQuestObjectiveCompletion* const Pending = FindPending(QuestManager, StatName);
        const int32_t Required = Objective.Count;
        const int32_t Count = FMath::Min(Required, Quest->GetCompletionCount(BackendName) + CountInFlight(QuestManager, StatName) + (Pending ? static_cast<int32_t>(Pending->Count) : 0));
        FPartyAssistObjectiveData& ObjectiveData = Written.AddDefaulted();
        ObjectiveData.BackEndName = BackendName;
        ObjectiveData.Count = Count;
        ObjectiveData.bCompleted = Count >= Required;
    }
#endif
}

// Party Assist. Core's: the count QuestOwner's own event gave an objective of the quest they pinned goes into the squad's
// entries of it, so a helper's challenge list and IsQuestObjectivePartyAssisted follow the owner's progress too. The
// build writes an entry only from AssistedPlayerUpdatedQuest, which the assist delegate alone reaches (a helper's event).
static void UpdatePartyAssistObjective(AFortPlayerController* QuestOwner, const UFortItemDefinition* QuestDef, FName BackendName, int32_t Count, bool bCompleted)
{
#if WITH_SERVER_CODE
    if (!AFortPlayerControllerAthena::HasPartyAssistedMemberData() || !QuestOwner || !QuestDef)
    {
        return;
    }
    const APlayerState* const OwnerState = QuestOwner->PlayerState;
    for (AFortPlayerControllerAthena* Member : PartyAssistMembersOf(QuestOwner))
    {
        TStructArray<FPartyAssistQuestData>& MemberData = Member->PartyAssistedMemberData;
        for (int32_t Index = 0; Index < MemberData.Num(); ++Index)
        {
            FPartyAssistQuestData& Data = MemberData[Index];
            if (static_cast<UFortItemDefinition*>(Data.AssistedQuestDef) != QuestDef || reinterpret_cast<const APlayerState*>(static_cast<AFortPlayerState*>(Data.AssistedPlayer)) != OwnerState)
            {
                continue;
            }
            TStructArray<FPartyAssistObjectiveData>& Objectives = Data.Objectives;
            for (int32_t ObjectiveIndex = 0; ObjectiveIndex < Objectives.Num(); ++ObjectiveIndex)
            {
                if (static_cast<FName>(Objectives[ObjectiveIndex].BackEndName) == BackendName)
                {
                    Objectives[ObjectiveIndex].Count = Count;
                    Objectives[ObjectiveIndex].bCompleted = bCompleted;
                    Member->ForceNetUpdate();
                }
            }
        }
    }
#endif
}

bool UFortQuestManager::HasPartyAssist()
{
#if WITH_SERVER_CODE
    return HasCurrentQuests() && AFortPlayerControllerAthena::HasPartyAssistedMemberData() && UFortMcpProfileAthena::StaticClass() && UFortMcpProfileAthena::HasPartyAssistedQuest()
        && AFortPlayerState::HasPlayerTeam() && AFortTeamInfo::HasTeamMembers() && FindStaticFunction_AssistedPlayerUpdatedQuest() && UFortQuestItemDefinitionObjectives::FindStaticFunction_CanPartyAssist();
#else
    return false;
#endif
}

UFortQuestItem* UFortQuestManager::GetPartyAssistedQuest() const
{
#if WITH_SERVER_CODE
    UFortMcpProfileAthena* const Profile = HasPartyAssist() ? Cast<UFortMcpProfileAthena>(static_cast<FWeakObjectPtr&>(BoundProfile).Get()) : nullptr;
    UFortQuestItem* const Quest = Profile ? static_cast<UFortQuestItem*>(Profile->PartyAssistedQuest) : nullptr;
    const TArray<UFortQuestItem*>& Quests = CurrentQuests;
    if (!Quest || !Quests.Contains(Quest) || !(Quest->quest_state == EFortQuestState::GetActive()))
    {
        return nullptr;
    }
    UFortQuestItemDefinitionObjectives* const Definition = Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition());
    return Definition && Definition->CanPartyAssist() ? Quest : nullptr;
#else
    return nullptr;
#endif
}

void UFortQuestManager::UpdatePartyAssistedMemberData()
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* const PlayerInfo = HasPartyAssist() ? Cast<UFortRegisteredPlayerInfo>(GetOuter()) : nullptr;
    AFortPlayerControllerAthena* const PlayerController = PlayerInfo && PlayerInfo->GetAthenaQuestManager() == this ? Cast<AFortPlayerControllerAthena>(PlayerControllerOf(PlayerInfo)) : nullptr;
    AFortPlayerState* const PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    if (!PlayerState)
    {
        return;
    }
    UFortQuestItem* const Pinned = GetPartyAssistedQuest();
    TStructArray<FPartyAssistQuestData>& Own = PlayerController->PartyAssistedMemberData;
    const bool bHadOwn = Own.Num() > 0;
    Own.Empty();
    int32_t Helpers = 0;
    for (AFortPlayerControllerAthena* Member : PartyAssistMembersOf(PlayerController))
    {
        UFortQuestManager* const MemberManager = AthenaQuestManagerOf(Member);
        AFortPlayerState* const MemberState = MemberManager ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Member->PlayerState))) : nullptr;
        if (!MemberState)
        {
            continue;
        }
        if (UFortQuestItem* const MemberPinned = MemberManager->GetPartyAssistedQuest())
        {
            WritePartyAssistQuestData(Own.AddDefaulted(), MemberManager, MemberPinned, MemberState);
        }
        TStructArray<FPartyAssistQuestData>& Theirs = Member->PartyAssistedMemberData;
        bool bHadTheirs = false;
        for (int32_t Index = Theirs.Num() - 1; Index >= 0; --Index)
        {
            // An entry whose player has gone (the reference is cleared with the player state) goes too.
            AFortPlayerState* const AssistedPlayer = Theirs[Index].AssistedPlayer;
            if (!AssistedPlayer || AssistedPlayer == PlayerState)
            {
                bHadTheirs |= AssistedPlayer == PlayerState;
                Theirs.RemoveAt(Index);
            }
        }
        if (Pinned)
        {
            WritePartyAssistQuestData(Theirs.AddDefaulted(), this, Pinned, PlayerState);
            Helpers += bHadTheirs ? 0 : 1;
        }
        if (Pinned || bHadTheirs)
        {
            Member->ForceNetUpdate();
            RegisterCurrentQuests(MemberManager);
        }
    }
    if (bHadOwn || Own.Num() > 0)
    {
        PlayerController->ForceNetUpdate();
    }
    if (Helpers > 0)
    {
        UE_LOG(LogFortQuest, Log, TEXT("Party Assist: %s's %s is with %d more squad member(s) (PartyAssistedMemberData), their events move it too"), *PlayerController->GetName(),
            *Pinned->GetQuestDefinition()->GetName(), Helpers);
    }
#endif
}

void UFortQuestManager::AssistedPlayerUpdatedQuest(const AFortPlayerController* QuestOwner, const UFortItemDefinition* QuestDef, FName BackendName, int32_t CompletionCount, int32_t DeltaChange,
    const AFortPlayerState* AssistingPlayer, bool ObjectiveCompleted, bool QuestCompleted)
{
    Reflection::FParams Params(FindStaticFunction_AssistedPlayerUpdatedQuest(), true);
    if (Params.Set(L"QuestOwner", QuestOwner) && Params.Set(L"QuestDef", QuestDef) && Params.Set(L"BackendName", BackendName) && Params.Set(L"CompletionCount", CompletionCount)
        && Params.Set(L"DeltaChange", DeltaChange) && Params.Set(L"AssistingPlayer", AssistingPlayer) && Params.Set(L"ObjectiveCompleted", ObjectiveCompleted) && Params.Set(L"QuestCompleted", QuestCompleted))
    {
        Params.Call(this);
    }
}

// A refresh of the profile in the match (InitQuests) gives the quest items the profile's counts again, without what the
// match holds. A save not yet answered (CountInFlight; only after a reboot does one leave a player still in) is left out on
// purpose: its answer refreshes the quests too, which can be before OnStatEventsSaved takes the request off, and the count
// would have it twice with nothing lowering it again. Without it the count is short only until that answer.
static void RestoreAchievedCounts(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* const PlayerInfo = Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter());
    if (!PlayerInfo || PlayerInfo->GetAthenaQuestManager() != QuestManager || !UFortQuestManager::HasCurrentQuests() || !UFortQuestItem::HasObjectives()
        || QuestManager->PendingChanges.Num() == 0)
    {
        return;
    }
    const TArray<UFortQuestItem*>& Quests = QuestManager->CurrentQuests;
    for (UFortQuestItem* const Quest : Quests)
    {
        if (!Quest)
        {
            continue;
        }
        const TArray<UFortQuestObjectiveInfo*>& Objectives = Quest->Objectives;
        for (UFortQuestObjectiveInfo* const Objective : Objectives)
        {
            const FName BackendName = Objective ? static_cast<FName>(Objective->BackendName) : FName();
            const FFortQuestObjectiveCompletion* const Pending = Objective ? FindPending(QuestManager, BackendName.ToString()) : nullptr;
            if (Pending)
            {
                RaiseAchievedCount(Quest, BackendName, Quest->GetCompletionCount(BackendName) + Pending->Count);
            }
        }
    }
#else
    (void)QuestManager;
#endif
}

DEFINE_FUNCTION(UFortQuestManager::execHandleQuestsUpdated)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortQuestManager* const QuestManager = static_cast<UFortQuestManager*>(Context);
    // Before the lists, which take the squad's pinned quests from the data this fills.
    QuestManager->UpdatePartyAssistedMemberData();
    RegisterCurrentQuests(QuestManager);
    RestoreAchievedCounts(QuestManager);
    QuestManager->EquipNewQuestAbilities();
#if WITH_SERVER_CODE
    UFortControllerComponent_MapDiscoverability::HandleQuestsReady(PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter())));
#endif
    P_NATIVE_END;
}

void UFortQuestManager::BindQuestsUpdated()
{
#if WITH_SERVER_CODE
    if (!HandleQuestsUpdatedFunction)
    {
        return;
    }
    FMulticastScriptDelegate& Delegate = OnQuestsUpdated;
    Delegate.AddUniqueDynamic(this, HandleQuestsUpdatedFunction->GetFName());
    UpdatePartyAssistedMemberData();
    RegisterCurrentQuests(this);
    UFortControllerComponent_MapDiscoverability::HandleQuestsReady(PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(GetOuter())));
    AFortPlayerController* const PlayerController = bInitializeQuestAbilitiesUnbound && AFortPlayerController::HasOnPlayerPawnPossessed() ? PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(GetOuter())) : nullptr;
    if (PlayerController)
    {
        // The possession this runs in broadcasts it next.
        FMulticastScriptDelegate& OnPlayerPawnPossessed = PlayerController->OnPlayerPawnPossessed;
        OnPlayerPawnPossessed.AddUniqueDynamic(this, FindStaticFunction_InitializeQuestAbilities()->GetFName());
    }
#endif
}

TStructArray<FFortAbilitySetHandle>& UFortQuestManager::GetEquippedQuestAbilities()
{
    if (Member_EquippedQuestAbilities.IsAvailable())
    {
        return EquippedQuestAbilities;
    }
    struct FEquippedQuestAbilities
    {
        FWeakObjectPtr QuestManager;
        TStructArray<FFortAbilitySetHandle>* Handles;
    };
    static TArray<FEquippedQuestAbilities> AllEquipped;
    for (int32_t Index = AllEquipped.Num() - 1; Index >= 0; --Index)
    {
        UObject* const QuestManager = AllEquipped[Index].QuestManager.Get();
        if (QuestManager == this)
        {
            return *AllEquipped[Index].Handles;
        }
        if (!QuestManager)
        {
            AllEquipped[Index].Handles->Empty();
            delete AllEquipped[Index].Handles;
            AllEquipped.RemoveAtSwap(Index);
        }
    }
    return *AllEquipped[AllEquipped.Add(FEquippedQuestAbilities{ FWeakObjectPtr(this), new TStructArray<FFortAbilitySetHandle>() })].Handles;
}

// 21.40's UFortQuestManagerComponent_Athena::QuestGABindingData (QuestItems, AbilitySet), of which no build with a restored
// InitializeQuestAbilities has a member: the pawn the manager's sets were equipped on and which sets those are.
struct FQuestGABindingData
{
    FWeakObjectPtr QuestManager;
    TWeakObjectPtr<APawn> Pawn;
    TArray<FString> AbilitySets;
};

static FQuestGABindingData* FindQuestGABindingData(UFortQuestManager* QuestManager, bool bAdd)
{
    static TArray<FQuestGABindingData> QuestGABindingData;
    for (int32_t Index = QuestGABindingData.Num() - 1; Index >= 0; --Index)
    {
        UObject* const Other = QuestGABindingData[Index].QuestManager.Get();
        if (Other == QuestManager)
        {
            return &QuestGABindingData[Index];
        }
        if (!Other)
        {
            QuestGABindingData.RemoveAtSwap(Index);
        }
    }
    if (!bAdd)
    {
        return nullptr;
    }
    const int32_t Added = QuestGABindingData.AddDefaulted();
    QuestGABindingData[Added].QuestManager = FWeakObjectPtr(QuestManager);
    return &QuestGABindingData[Added];
}

void UFortQuestManager::InitializeQuestAbilities(APawn* PlayerPawn)
{
#if WITH_SERVER_CODE
    // Epic's body is compiled out of 11.00; this follows what it has to do with what the build keeps: the handles of the
    // last pawn's sets come off first (the sets go on the player state's ability system, which outlives the pawn), then
    // every active current quest's set goes on. 21.40 hands the sets out through OnInitializeQuestAbilities and
    // QuestGABindingData instead; 11.00 has neither, only EquippedQuestAbilities.
    // A set goes on once for all its quests, as 21.40's QuestGABindingData has it (QuestItems, AbilitySet). A punch card's
    // tiers are active together and share one (14.00's four of GAS_Quest_PunchCard_HightowerSoyDistance, five of
    // GAS_Quest_S13_PunchCard_DriveTeammates), and each of its abilities sends an event every tier counts. The equip itself
    // only refuses an ability it already gave for the same source object (14.00 0x1B5A050), here another quest each time.
    if (!HasCurrentQuests() || !UFortQuestItemDefinitionObjectives::HasQuestAbilitySet())
    {
        return;
    }
    TStructArray<FFortAbilitySetHandle>& Equipped = GetEquippedQuestAbilities();
    UFunction* const Unequip = UFortKismetLibrary::FindStaticFunction_UnequipFortAbilitySet();
    for (int32_t Index = Equipped.Num() - 1; Index >= 0; --Index)
    {
        if (Unequip)
        {
            Reflection::FParams Params(Unequip, true);
            if (Params.CopyStruct(L"AbilitySetHandle", &Equipped[Index]))
            {
                Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject());
            }
        }
        Equipped.RemoveAt(Index);
    }
    FQuestGABindingData* const BindingData = FindQuestGABindingData(this, true);
    BindingData->Pawn = PlayerPawn;
    BindingData->AbilitySets.Empty();
    EquipQuestAbilitySets(PlayerPawn, false);
#endif
}

// 10.40's InitQuests (0x1A37570), which every profile change with a quest in it runs (0x1A3D4E0), still gets the player's pawn after
// the bind, but its call of the empty InitializeQuestAbilities is compiled out. OnQuestsUpdated comes right after it. Season
// 10's missions open challenges as others are completed (missionbundle_s10_09's Quest_S10_W009_Q06 after three), and without its
// set such a quest counted nothing until the player's next pawn. 🟡 Only the new sets: whether Epic's body gave all of them
// anew isn't known, and that would restart the abilities that are counting.
// Only where the progress is saved during the match: from 11.00 it is held until the player is out, so no quest opens before.
void UFortQuestManager::EquipNewQuestAbilities()
{
#if WITH_SERVER_CODE
    if (UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress())
    {
        return;
    }
    const FQuestGABindingData* const BindingData = FindQuestGABindingData(this, false);
    APawn* const Pawn = BindingData ? BindingData->Pawn.Get() : nullptr;
    AFortPlayerController* const PlayerController = Pawn ? PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(GetOuter())) : nullptr;
    // Not on a pawn the player has left; the next possession equips them all.
    if (PlayerController && PlayerController->GetPawn() == Pawn)
    {
        EquipQuestAbilitySets(Pawn, true);
    }
#endif
}

void UFortQuestManager::EquipQuestAbilitySets(APawn* PlayerPawn, bool bNewOnly)
{
#if WITH_SERVER_CODE
    static UClass* const AbilitySystemInterface = FindObject<UClass>(nullptr, L"/Script/GameplayAbilities.AbilitySystemInterface");
    UObject* const Pawn = reinterpret_cast<UObject*>(PlayerPawn);
    void* const Interface = Pawn && AbilitySystemInterface && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(Pawn, AbilitySystemInterface) : nullptr;
    if (!Interface)
    {
        return;
    }
    TStructArray<FFortAbilitySetHandle>& Equipped = GetEquippedQuestAbilities();
    TArray<FString>& EquippedSets = FindQuestGABindingData(this, true)->AbilitySets;
    const TArray<UFortQuestItem*>& Quests = CurrentQuests;
    TArray<UFortQuestItemDefinitionObjectives*> TransientQuests;
    for (int32_t QuestIndex = 0; QuestIndex < Quests.Num(); ++QuestIndex)
    {
        UFortQuestItem* Quest = Quests[QuestIndex];
        UFortQuestItemDefinitionObjectives* Definition = Quest && Quest->quest_state == EFortQuestState::GetActive() ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        const FString AbilitySetPath = Definition ? Definition->QuestAbilitySet.ToStringReference().ToString() : FString();
        if (AbilitySetPath.IsEmpty() || EquippedSets.Contains(AbilitySetPath))
        {
            continue;
        }
        if (Definition->IsAthenaTransientQuest() && UFortControllerComponent_TransientQuests::StaticClass())
        {
            // Its component gives and takes these. After the loop, as a bounty that failed leaves the current quests.
            if (!bNewOnly)
            {
                TransientQuests.AddUnique(Definition);
            }
            continue;
        }
        UFortAbilitySet* const AbilitySet = Definition->QuestAbilitySet.LoadSynchronous();
        if (!AbilitySet)
        {
            continue;
        }
        EquippedSets.Add(AbilitySetPath);
        // 🟡 The quest is the source object, so an ability can tell which quest gave it: the first of the set's.
        FFortAbilitySetHandle& Handle = Equipped.AddDefaulted();
        UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface>(Pawn, static_cast<IAbilitySystemInterface*>(Interface)), AbilitySet, reinterpret_cast<UObject*>(Quest), Handle);
        UE_LOG(LogFortQuest, Log, TEXT("Quests: %s equips %s for %s on %s"), *GetName(), *AbilitySet->GetName(), *Definition->GetName(), *Pawn->GetName());
    }
    AFortPlayerPawn* const FortPawn = TransientQuests.Num() > 0 ? Cast<AFortPlayerPawn>(Pawn) : nullptr;
    if (UFortControllerComponent_TransientQuests* const Component = FortPawn ? UFortControllerComponent_TransientQuests::Get(PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(GetOuter()))) : nullptr)
    {
        for (UFortQuestItemDefinitionObjectives* const Definition : TransientQuests)
        {
            Component->RestoreQuestAbility(Definition, Definition->QuestAbilitySet.LoadSynchronous(), FortPawn->AbilitySystemComponent);
        }
    }
    if (!bNewOnly && EquippedSets.Num() == 0)
    {
        UE_LOG(LogFortQuest, Log, TEXT("Quests: %s has no active quest with an ability set for %s"), *GetName(), *Pawn->GetName());
    }
#endif
}

DEFINE_FUNCTION(UFortQuestManager::execInitializeQuestAbilities)
{
    P_GET_OBJECT(APawn, Z_Param_PlayerPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortQuestManager* const QuestManager = static_cast<UFortQuestManager*>(Context);
    QuestManager->InitializeQuestAbilities(Z_Param_PlayerPawn);
    BindPawnDidDamage(QuestManager, Z_Param_PlayerPawn);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortQuestManager::execGiveAthenaXp)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_XpAmount);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    static_cast<UFortQuestManager*>(Context)->GiveAthenaXp(Z_Param_XpAmount);
#else
    (void)Z_Param_XpAmount;
#endif
    P_NATIVE_END;
}

void UFortQuestManager::HookGiveAthenaXp()
{
#if WITH_SERVER_CODE
    // The exec is shared (12.41's with UCaptureComponent::SetProgressDecaySpeed), so only this UFunction gets Core's native.
    // Builds without the UFunction (before 12.21; 7.10, 9.00 and 9.30 have no such name), or whose exec reaches a body, keep theirs.
    UFunction* const Function = FindStaticFunction_GiveAthenaXp();
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec)
    {
        return;
    }
    // Finder's result (std::vector), kept by rule.
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(Exec);
    const uintptr_t Native = Calls.empty() ? 0 : Calls.back().second;
    if ((!Native || !Finder::IsStubFunction(Native)) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFortQuest, Log, TEXT("Finder: UFortQuestManager::GiveAthenaXp is native in this build (exec +0x%llX)"), Exec - Finder::ImageBase());
        return;
    }
    if (!UFortPlayerControllerAthenaXPComponent::IsAvailable() || !HasXPDelegates())
    {
        UE_LOG(LogFortQuest, Log, TEXT("Finder: UFortQuestManager::GiveAthenaXp is stripped (exec +0x%llX) and not restored here: no match XP component"), Exec - Finder::ImageBase());
        return;
    }
    Function->SetNativeFunc(&execGiveAthenaXp);
    bGiveAthenaXpRestored = true;
    UE_LOG(LogFortQuest, Log, TEXT("Hook UFortQuestManager::GiveAthenaXp: native (exec +0x%llX was compiled out)"), Exec - Finder::ImageBase());
#endif
}

// 10.30 on: no Damage stat event is left (none of the stripped wrapper's calls sends one). Core's handler of the pawn's
// OnDidDamage, bound as the pawn is possessed (InitializeQuestAbilities' trigger), sends it.
static void BindPawnDidDamage(UFortQuestManager* QuestManager, APawn* PlayerPawn)
{
#if WITH_SERVER_CODE
    UObject* const Pawn = reinterpret_cast<UObject*>(PlayerPawn);
    const UProperty* Property = HandlePawnDidDamageFunction && Pawn ? Pawn->GetClass()->FindPropertyByName(FName(L"OnDidDamage", FNAME_Find)) : nullptr;
    if (Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty))
    {
        Property->ContainerPtrToValuePtr<FMulticastScriptDelegate>(Pawn)->AddUniqueDynamic(QuestManager, HandlePawnDidDamageFunction->GetFName());
        if (AFortPawn* const FortPawn = Cast<AFortPawn>(Pawn))
        {
            QuestManager->BindDamageDone(FortPawn->AbilitySystemComponent);
        }
    }
#endif
}

// 10.30 (CL-8569414) on send no Damage stat event: the player controller's flush of the pawn's recorded damage, which 10.20
// still has (BindDamageDone), moved into the quest manager (BuildingEventFlushDelaySeconds is new beside it) and went with the
// server code; none of 10.40's 15 or 11.00's 20 calls of the stripped typed wrapper is a Damage one. 🟡 Core sends them at the hit: the dealer's pawn's OnDidDamage, which the game broadcasts
// for every hit the pawn deals, carries what the rows read: the target is the damaged pawn (its owned tags and, for a
// player, their quest manager's source tags, Homebase.Class among them), the source the dealer's source tags, the
// weapon's item tags (Weapon.Ranged.*, Rarity.*) and the places both stand (GetPoiTagsFor), the count the damage. The
// Battle Pass's "Deal damage with ..." challenges (W01a_05, W01a_09, W01b_04, W01b_09, W02_05, W02_10) read these.
void UFortQuestManager::HandlePawnDidDamage(AActor* DamagedActor, float Damage, AActor* DamageCauser)
{
#if WITH_SERVER_CODE
    const int32_t Count = static_cast<int32_t>(Damage + 0.5f);
    if (Count <= 0 || !Cast<APawn>(reinterpret_cast<UObject*>(DamagedActor)))
    {
        return;
    }
    // AFortPawn's damage handling (11.20 CL-10297577 slot 0x140, 0x1BBCFB0) has the dealer's pawn record the hit (slot 0x1A0,
    // 0x1BDBAD0, at 0x1BBD336) before it broadcasts OnDidDamage (0x1BBE7D5), so what the pawn recorded against pawns since the
    // last hit has this one's tags: Gameplay.Damage.Physical.Explosive, Gameplay.Damage.Critical, DamageDone.Above.
    FGameplayTagContainer DamageTags;
    UFortRegisteredPlayerInfo* const PlayerInfo = Cast<UFortRegisteredPlayerInfo>(GetOuter());
    AFortPlayerController* const PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
    // OnDidDamage tells of a hit on the player's own pawn too. The pawn's record, which Epic's events came from, takes neither
    // that nor a teammate (10.40 0x193C5C0, 13.00 0x2783A60: the game state's OnSameTeam, or the same pawn). Without it a
    // rocket at one's own feet counted for "deal damage to opponents" and the Explosives Specialist accolade.
    AActor* const OwnPawn = PlayerController ? reinterpret_cast<AActor*>(PlayerController->GetPawn()) : nullptr;
    if (OwnPawn && (OwnPawn == DamagedActor || UFortKismetLibrary::OnSameTeam(OwnPawn, DamagedActor)))
    {
        return;
    }
    AFortPawn* const Pawn = PlayerController && AFortPawn::HasDamageDoneTrackers() ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
    if (Pawn)
    {
        const FGameplayTag VehicleTag{ FName(L"Athena.Vehicle") };
        const FGameplayTagContainer BuildingTags = RecordedBuildingTags();
        TArray<FDamageDoneTargetInfo>& Trackers = Pawn->TargetDamageDoneTrackers;
        for (int32_t Index = Trackers.Num() - 1; Index >= 0; --Index)
        {
            if (Trackers[Index].TrackedTargetTags.HasTag(VehicleTag) || Trackers[Index].TrackedTargetTags.HasAny(BuildingTags))
            {
                continue;
            }
            for (const FDamageDoneSourceInfo& Source : Trackers[Index].TrackedSourceData)
            {
                DamageTags.AppendTags(Source.TrackedSourceTags);
            }
            Trackers.RemoveAt(Index);
        }
    }
    SendDamageEvent(this, DamagedActor, Count, DamageCauser, DamageTags);
    // Only where the bot controller's own call isn't found (UFortControllerComponent_Collections::HookAttackedCall).
    if (UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::IsToldOfAttacks() ? nullptr : UFortControllerComponent_Collections::Get(PlayerController))
    {
        Collections->OnActorAttacked(DamagedActor);
    }
#endif
}

namespace
{

    // A delegate of a player's ability system a quest manager listens to.
    struct FAbilitySystemBinding
    {
        TWeakObjectPtr<UAbilitySystemComponent> AbilitySystem;
        TWeakObjectPtr<UFortQuestManager> QuestManager;
        FDelegateHandle Handle;
    };
}

// Whether QuestManager has yet to listen to AbilitySystem's Delegate; another quest manager's binding comes off. Battle
// Royale keeps a leaver's player state, its ability system with it (AFortGameModeAthena::AddInactivePlayer, 10.40 0x11B3E40,
// 13.00 0x1D29620), while their registered player info goes once it is saved (OnRegisteredPlayerUnregistrationComplete,
// 14.40 0x262B540) and the next login makes a new one with its own quest manager: with the old binding taken for theirs, a
// player who came back got no Ability and no recorded damage events.
template <typename DelegateType>
static bool NeedsAbilitySystemBinding(TArray<FAbilitySystemBinding>& Bound, UFortQuestManager* QuestManager, UAbilitySystemComponent* AbilitySystem, DelegateType& Delegate)
{
    for (int32_t Index = Bound.Num() - 1; Index >= 0; --Index)
    {
        UAbilitySystemComponent* const Other = Bound[Index].AbilitySystem.Get();
        if (Other && Other != AbilitySystem)
        {
            continue;
        }
        if (Other && Bound[Index].QuestManager.Get() == QuestManager)
        {
            return false;
        }
        if (Other)
        {
            Delegate.Remove(Bound[Index].Handle);
        }
        Bound.RemoveAtSwap(Index);
    }
    return true;
}

// The pawn adds up the damage it deals by tags (AFortPawn's record, 9.00 slot 0x198, 10.40 0x193C5C0) and a flush sends one
// Damage event per entry. Up to 10.20 (CL-8456527) the flush is AFortPlayerController's and whole (9.00 CL-6337466 0x17B45E0),
// but only the pawn's death and end still call it (0x1383CBB, 0x17AF9F9). The quest manager's config
// DamageEventFlushDelaySeconds (7.40 CL-5046157 on, 5 seconds) is the delay of Epic's other call, which nothing reads any
// more: a hit's flush follows it by that long, so "deal damage" challenges move while the player lives. From 10.30 nothing of
// the flush is left and Core's FlushDamageDone runs at once.
// 🟡 Epic's server set its timer where it recorded the hit. Here the ability system's own broadcast after each effect it
// applied does, which the record comes just before.
void UFortQuestManager::BindDamageDone(UAbilitySystemComponent* AbilitySystem)
{
#if WITH_SERVER_CODE
    static TArray<FAbilitySystemBinding> Bound;
    const bool bNativeFlush = Member_DamageEventFlushDelaySeconds.IsAvailable() && AFortPawn::HasDamageDone()
        && Finder::ResolveFlushDamageDoneLive(static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetDamage()));
    if (!AbilitySystem || (!bNativeFlush && (!HandlePawnDidDamageFunction || !AFortPawn::HasDamageDoneTrackers())) || !UAbilitySystemComponent::HasOnGameplayEffectApplied())
    {
        return;
    }
    if (!NeedsAbilitySystemBinding(Bound, this, AbilitySystem, AbilitySystem->OnGameplayEffectAppliedDelegateToTarget))
    {
        return;
    }
    const FDelegateHandle Handle = AbilitySystem->OnGameplayEffectAppliedDelegateToTarget.AddLambda(
        [WeakThis = TWeakObjectPtr<UFortQuestManager>(this), bNativeFlush](UAbilitySystemComponent* Target, const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle)
        {
            UFortQuestManager* const QuestManager = WeakThis.Get();
            UFortRegisteredPlayerInfo* const PlayerInfo = QuestManager ? Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter()) : nullptr;
            AFortPlayerController* const PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
            AFortPawn* const Pawn = PlayerController ? Cast<AFortPawn>(reinterpret_cast<UObject*>(PlayerController->GetPawn())) : nullptr;
            if (!Pawn)
            {
                return;
            }
            if (bNativeFlush)
            {
                FlushDamageDoneWhenDue(QuestManager, PlayerController, Pawn);
                return;
            }
            SendBuildingDamageEvent(QuestManager, Target, Spec);
            FlushDamageDone(QuestManager, Pawn);
        });
    if (Handle.IsValid())
    {
        Bound.Add(FAbilitySystemBinding{ TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem), TWeakObjectPtr<UFortQuestManager>(this), Handle });
    }
#endif
}

// Core's names (21.40 names none). The Damage events of what the player's pawn recorded: from 10.30 Core's flush
// (FlushDamageDone), which leaves out the hits on pawns OnDidDamage tells of, as each effect of the player's ability system
// has been applied; before, the build's own (AFortPlayerController's), DamageEventFlushDelaySeconds after the first hit.
static void FlushDamageDoneWhenDue(UFortQuestManager* QuestManager, AFortPlayerController* PlayerController, AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    static TArray<FWeakObjectPtr> DueFlushes;
    const FWeakObjectPtr WeakController(reinterpret_cast<UObject*>(PlayerController));
    UWorld* const World = PlayerController->GetWorld();
    if (!World || Pawn->DamageDone.Num() == 0 || DueFlushes.Contains(WeakController))
    {
        return;
    }
    DueFlushes.Add(WeakController);
    FTimerHandle FlushTimerHandle;
    World->GetTimerManager().SetTimer(FlushTimerHandle, FTimerDelegate::CreateLambda([WeakController]()
    {
        DueFlushes.RemoveSingle(WeakController);
        if (UObject* const Controller = WeakController.Get())
        {
            bInTimedDamageFlush = true;
            Natives::AFortPlayerController_FlushDamageDone(reinterpret_cast<AFortPlayerController*>(Controller));
            bInTimedDamageFlush = false;
            static bool bLogged = false;
            if (!bLogged)
            {
                bLogged = true;
                UE_LOG(LogFortQuest, Log, TEXT("Quests: the first timed flush of recorded damage, for %s"), *Controller->GetName());
            }
        }
    }), FMath::Max<float>(QuestManager->DamageEventFlushDelaySeconds, 0.1f), false);
#endif
}

static void FlushDamageDone(UFortQuestManager* QuestManager, AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    TArray<FDamageDoneTargetInfo>& Targets = Pawn->TargetDamageDoneTrackers;
    TArray<FDamageDoneSourceInfo>& Totals = Pawn->TotalDamageDoneTrackers;
    if (Targets.Num() == 0 && Totals.Num() == 0)
    {
        return;
    }
    // Copied first: an event can end the match, and the pawn with it.
    struct FDamageEvent
    {
        FGameplayTagContainer TargetTags;
        FGameplayTagContainer SourceTags;
        int32_t Count;
        bool bBuilding = false;
    };
    TArray<FDamageEvent> Events;
    const FGameplayTag VehicleTag{ FName(L"Athena.Vehicle") };
    // A vehicle's entry is only there with an opponent in it (AFortAthenaVehicle's damage handling, 0x1363690). An
    // opponent's building has one of its own (Building.Resource is one of UFortGameData's DamageDoneTargetQuest_AllowedTags),
    // with the hit's tags: Season 10's "structures with a minigun" and Season 11's "with explosives" (rows), Season 15's
    // "explosive damage to structures" and "melee damage to structures" (inline stats). The build records a player's
    // building of another team, not the world's walls or one's own team's (15.00 0x22F6820 calls slot 0xDD0, 0x2AF4A10).
    // So has a falling supply drop: Season 10's Shootout At Sundown mission and Season 11's week 7.
    const FGameplayTagContainer BuildingTags = RecordedBuildingTags();
    for (const FDamageDoneTargetInfo& Target : Targets)
    {
        const bool bBuilding = Target.TrackedTargetTags.HasAny(BuildingTags);
        if (!bBuilding && !Target.TrackedTargetTags.HasTag(VehicleTag))
        {
            continue;
        }
        for (const FDamageDoneSourceInfo& Source : Target.TrackedSourceData)
        {
            Events.Add(FDamageEvent{ Target.TrackedTargetTags, Source.TrackedSourceTags, FMath::RoundToInt(Source.DamageAmount), bBuilding });
        }
    }
    // The groupings (DamageDone.Total, .Player, .AI, .PlayerWithDiamond, .Building, .Vehicle) are events of their own, with the
    // grouping as their only source tag and no target tags, as 10.20's flush (0x1A0C5D5) and those before it send them: "deal
    // damage to opponent's structures", to Fiends, to an opponent with the jewel. A hit's own event has none of these tags, so
    // no objective counts both.
    for (const FDamageDoneSourceInfo& Total : Totals)
    {
        Events.Add(FDamageEvent{ FGameplayTagContainer(), Total.TrackedSourceTags, FMath::RoundToInt(Total.DamageAmount) });
    }
    Targets.Empty();
    Totals.Empty();
    for (const FDamageEvent& Event : Events)
    {
        if (Event.Count <= 0)
        {
            continue;
        }
        FGameplayTagContainer SourceTags;
        FGameplayTagContainer ContextTags;
        QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
        if (Event.TargetTags.Num() == 0)
        {
            SourceTags = Event.SourceTags;
        }
        else
        {
            SourceTags.AppendTags(Event.SourceTags);
            AppendLocationTags(QuestManager, SourceTags);
        }
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            UE_LOG(LogFortQuest, Log, TEXT("Quests: the first recorded damage event for %s: %d against %s"), *QuestManager->GetName(), Event.Count, Event.bBuilding ? L"a building" : Event.TargetTags.Num() > 0 ? L"a vehicle" : *DescribeDamageTags(Event.SourceTags));
        }
        bSendingRecordedBuildingDamage = Event.bBuilding;
        QuestManager->SendStatEvent(EFortQuestObjectiveStatEvent::GetDamage(), nullptr, Event.TargetTags, SourceTags, ContextTags, Event.Count, false);
        bSendingRecordedBuildingDamage = false;
    }
#endif
}

#if WITH_SERVER_CODE
// Whether an open challenge asks for damage to some Building.Type: only then is a hit on a building worth an event (a
// player hits walls all match long). Each definition's answer is kept.
static bool HasQuestsAskingForBuildingDamage(UFortQuestManager* QuestManager)
{
    const uint8_t DamageType = static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetDamage());
    const ptrdiff_t ListsOffset = Natives::UFortQuestManager_StatEventQuestsOffset;
    if (ListsOffset < 0 || DamageType >= EFortQuestObjectiveStatEvent::GetMax_None() || !FFortMcpQuestObjectiveInfo::HasInlineObjectiveStats())
    {
        return false;
    }
    static TMap<FName, bool> Asks;
    for (UFortQuestItem* const Quest : reinterpret_cast<const TArray<UFortQuestItem*>*>(reinterpret_cast<uintptr_t>(QuestManager) + ListsOffset)[DamageType])
    {
        UFortQuestItemDefinitionObjectives* const Definition = Quest ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        if (!Definition)
        {
            continue;
        }
        const bool* Known = Asks.Find(Definition->GetFName());
        if (!Known)
        {
            bool bAsks = false;
            TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
            for (int32_t Index = 0; Index < Objectives.Num() && !bAsks; ++Index)
            {
                TStructArray<FFortQuestObjectiveStat>& Stats = Objectives[Index].InlineObjectiveStats;
                for (int32_t Stat = 0; Stat < Stats.Num() && !bAsks; ++Stat)
                {
                    bAsks = static_cast<uint8_t>(Stats[Stat].Type) == DamageType && AsksForBuildingType(Stats[Stat]);
                }
            }
            Known = &Asks.Add(Definition->GetFName(), bAsks);
        }
        if (*Known)
        {
            return true;
        }
    }
    return false;
}
#endif

// 13.00+: the Damage event of a hit on a building, with the building's own tags. The pawn's record can't give it:
// 13.00's 0x2783A60 keeps only the target tags UFortGameData's DamageDoneTargetQuest_AllowedTags has (no Building.Type or
// Curie one), and OnDidDamage tells of pawns alone. Epic's quest manager has a sender of its own, batched by
// BuildingEventFlushDelaySeconds (10.30 on, 21.40 too), which went with the server code. Best guess: sent as each effect
// of the player's has been applied to the building, the count the damage it did (UFortHealthSet's Damage). A fire's later
// ticks aren't applied anew, so only its first hit counts.
static void SendBuildingDamageEvent(UFortQuestManager* QuestManager, UAbilitySystemComponent* Target, const FGameplayEffectSpec& Spec)
{
#if WITH_SERVER_CODE
    ABuildingActor* const Building = Target ? Cast<ABuildingActor>(Target->GetOuter()) : nullptr;
    if (!Building || !FFortQuestObjectiveStat::HasTagConditions() || !FGameplayEffectSpec::HasModifiedAttributes()
        || !HasQuestsAskingForBuildingDamage(QuestManager))
    {
        return;
    }
    const FName DamageName(L"Damage", FNAME_Find);
    float Damage = 0.0f;
    TStructArray<FGameplayEffectModifiedAttribute>& Modified = Spec.ModifiedAttributes;
    for (int32_t Index = 0; Index < Modified.Num(); ++Index)
    {
        const FGameplayAttribute& Attribute = Modified[Index].Attribute;
        const UProperty* const Property = Attribute.GetUProperty();
        if (Property && Property->GetFName() == DamageName)
        {
            Damage += Modified[Index].TotalMagnitude;
        }
    }
    const int32_t Count = FMath::RoundToInt(Damage);
    if (Count <= 0)
    {
        return;
    }
    FGameplayTagContainer TargetTags;
    UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(Building), TargetTags);
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    AppendLocationTags(QuestManager, SourceTags);
    static bool bLogged = false;
    if (!bLogged)
    {
        bLogged = true;
        UE_LOG(LogFortQuest, Log, TEXT("Quests: the first building damage event for %s: %d against %s (%s)"), *QuestManager->GetName(), Count, *Building->GetName(), *DescribeDamageTags(TargetTags));
    }
    bSendingBuildingDamage = true;
    QuestManager->SendStatEvent(EFortQuestObjectiveStatEvent::GetDamage(), reinterpret_cast<UObject*>(Building), TargetTags, SourceTags, ContextTags, Count, false);
    bSendingBuildingDamage = false;
#endif
}

void UFortQuestManager::SendDamageEventFor(AController* Dealer, AActor* DamagedActor, float Damage, AActor* DamageCauser)
{
#if WITH_SERVER_CODE
    const int32_t Count = static_cast<int32_t>(Damage + 0.5f);
    AFortPlayerController* const PlayerController = HandlePawnDidDamageFunction && DamagedActor && Count > 0 ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Dealer)) : nullptr;
    UFortRegisteredPlayerInfo* const PlayerInfo = PlayerController ? static_cast<UFortRegisteredPlayerInfo*>(PlayerController->MyPlayerInfo) : nullptr;
    if (UFortQuestManager* const QuestManager = PlayerInfo ? PlayerInfo->GetAthenaQuestManager() : nullptr)
    {
        SendDamageEvent(QuestManager, DamagedActor, Count, DamageCauser);
    }
#endif
}

// The creature's kind (Pawn.Athena.NPC.*) out of the tags its pawn owns.
static void AppendCreatureTags(AFortAIPawn* Creature, FGameplayTagContainer& Tags)
{
#if WITH_SERVER_CODE
    const FGameplayTag NPCTag{ FName(L"Pawn.Athena.NPC", FNAME_Find) };
    if (!NPCTag.TagName.IsNone())
    {
        FGameplayTagContainer CreatureTags;
        UFortQuestManager::AppendOwnedGameplayTags(reinterpret_cast<UObject*>(Creature), CreatureTags);
        FGameplayTagContainer NPCTags;
        NPCTags.AddTag(NPCTag);
        Tags.AppendTags(CreatureTags.Filter(NPCTags));
    }
#endif
}

// 13.20: quest_s13_punchcard_elim_shark_01 asks a Kill event for the shark among the source tags
// (Pawn.Athena.NPC.Wildlife.SpicySake). Killed (0x237E9D0) isn't given the causer; the source tags it sends are the killer's
// and the killing hit's (0x237F76C), so a creature's bite shows as Gameplay.Damage.Physical.Creature. A player is the killer
// by a bite only while riding the creature (bUseTetheredPawnAsInstigator, 0x1A5B440), and the health set's death broadcast
// is part of the hit, so the rider is still tethered. The victim's DeathTags are filled only after Killed (0x27FB087).
// Best guess: Epic's stripped SendStatEventWithTags or its caller added the creature. No objective before 13.20 asks for it.
static void AppendRiddenCreatureTags(AFortPlayerController* Killer, FGameplayTagContainer& SourceTags)
{
#if WITH_SERVER_CODE
    if (!Killer || Packed::Changelist() < 13777676)
    {
        return;
    }
    const FGameplayTag CreatureDamage{ FName(L"Gameplay.Damage.Physical.Creature", FNAME_Find) };
    if (CreatureDamage.TagName.IsNone() || !SourceTags.HasTag(CreatureDamage))
    {
        return;
    }
    AFortPlayerPawn* const Rider = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Killer->GetPawn()));
    if (AFortAIPawn* const Creature = Rider ? Cast<AFortAIPawn>(reinterpret_cast<UObject*>(Rider->GetTetherPawn())) : nullptr)
    {
        AppendCreatureTags(Creature, SourceTags);
    }
#endif
}

// The XP table's Splash_Afterlife ("Still Got 'Em": "Elimination after being knocked or eliminated") asks a Kill event for
// Gameplay.DamageDone.Deadshot among the source tags. The native senders add DamageDone.Headshot alone (13.30 0x1EF3D20), so
// the accolade was never earned. Best guess: Epic's stripped SendStatEventWithTags or its caller added it.
static void AppendDeadshotTag(AFortPlayerController* Killer, FGameplayTagContainer& SourceTags)
{
#if WITH_SERVER_CODE
    const FGameplayTag Deadshot{ FName(L"Gameplay.DamageDone.Deadshot", FNAME_Find) };
    if (!Killer || Deadshot.TagName.IsNone() || !UFortPlayerControllerAthenaXPComponent::IsAvailable())
    {
        return;
    }
    const AFortPlayerPawn* const Pawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(Killer->GetPawn()));
    if (!Killer->GetPawn() || (Pawn && (Pawn->bIsDBNO || Pawn->bIsDying)))
    {
        SourceTags.AddTag(Deadshot);
    }
#endif
}

// "Assist teammates with eliminations" (killcontribution_athena_player_teammate, from 10.40 on) and the Assist accolade (11.00+)
// ask a KillContribution event for Quest.Metadata.TeamAssistedKill, and "with a friend" (killcontribution_athena_player_friend,
// from 9.30) for Quest.Metadata.InitiatorIsSquadFriend. AFortGameModeZone::Killed (13.30 0x23E9E40) sends one to each of the dead
// pawn's Damagers and adds only Stat.Source.IsInitiator (the killer) and SingleDamager; both others are loaded by nothing but
// their initializer (0x240498B, 0x24049C7), so neither ever counted. Best guess: Epic's stripped SendStatEventWithTags added
// them: TeamAssistedKill where a teammate of the contributor hurt the pawn too and the killer is of their team. The killer gets
// it as well: 11.50+'s feat_galileo_kayak_teamelim asks for it with IsInitiator, and the accolade itself leaves IsInitiator out.
// 10.30's rows for the same two challenges (killcontribution_athena_player_squadmate) name the squad instead:
// Quest.Metadata.SquadAssistedKill, for a squadmate's damage.

// The killer, which the event doesn't name: from 11.00 AFortPlayerPawnAthena::HandleDeath (13.30 0x1EF3D20) sends the killer's
// DownOrElim before it calls the death (0x2871030) that ends in Killed. A bot sends none; the pawn's Damagers alone decide then.
static FWeakObjectPtr LastEliminatedPawn;
static FWeakObjectPtr LastEliminatorController;
static float LastEliminationTime = -1.0f;

static void NoteEliminator(AFortPlayerController* Eliminator, uint8_t Type, UObject* Target, const FGameplayTagContainer& TargetTags)
{
#if WITH_SERVER_CODE
    static const uint8_t DownOrElim = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"DownOrElim");
    if (DownOrElim == Reflection::InvalidEnumValue || Type != DownOrElim)
    {
        return;
    }
    const FGameplayTag Downed{ FName(L"Quest.Metadata.Player.Downed", FNAME_Find) };
    const UWorld* const World = GWorld;
    const bool bEliminated = World && Eliminator && (Downed.TagName.IsNone() || !TargetTags.HasTag(Downed));
    LastEliminatedPawn = FWeakObjectPtr(bEliminated ? Target : nullptr);
    LastEliminatorController = FWeakObjectPtr(bEliminated ? reinterpret_cast<UObject*>(Eliminator) : nullptr);
    LastEliminationTime = bEliminated ? World->GetTimeSeconds() : -1.0f;
#endif
}

static void AppendAssistTags(AFortPlayerController* Contributor, UObject* Target, FGameplayTagContainer& SourceTags)
{
#if WITH_SERVER_CODE
    const FGameplayTag TeamAssistedKill{ FName(L"Quest.Metadata.TeamAssistedKill", FNAME_Find) };
    const FGameplayTag SquadAssistedKill{ FName(L"Quest.Metadata.SquadAssistedKill", FNAME_Find) };
    const FGameplayTag InitiatorIsSquadFriend{ FName(L"Quest.Metadata.InitiatorIsSquadFriend", FNAME_Find) };
    AFortPawn* const DeadPawn = Contributor && (!TeamAssistedKill.TagName.IsNone() || !SquadAssistedKill.TagName.IsNone() || !InitiatorIsSquadFriend.TagName.IsNone())
        ? Cast<AFortPawn>(Target) : nullptr;
    if (!DeadPawn)
    {
        return;
    }
    const FGameplayTag IsInitiator{ FName(L"Stat.Source.IsInitiator", FNAME_Find) };
    const bool bIsInitiator = !IsInitiator.TagName.IsNone() && SourceTags.HasTag(IsInitiator);
    const UObject* const OwnState = reinterpret_cast<const UObject*>(static_cast<APlayerState*>(Contributor->PlayerState));
    AFortPlayerStateAthena* const AthenaState = Cast<AFortPlayerStateAthena>(const_cast<UObject*>(OwnState));
    const UWorld* const World = GWorld;
    AFortPlayerController* const Eliminator = World && LastEliminatedPawn.Get() == Target && LastEliminationTime == World->GetTimeSeconds()
        ? static_cast<AFortPlayerController*>(LastEliminatorController.Get()) : nullptr;
    const bool bEnemyKill = Eliminator && Eliminator != Contributor && !UFortKismetLibrary::OnSameTeam(reinterpret_cast<AActor*>(Contributor), reinterpret_cast<AActor*>(Eliminator));
    TStructArray<FDamagerInfo>& Damagers = DeadPawn->Damagers;
    for (int32_t Index = 0; Index < Damagers.Num() && !bEnemyKill; ++Index)
    {
        // A controller, a pawn, or a weapon or projectile, whose pawn owns it or is its Instigator.
        AActor* const Causer = Damagers[Index].DamageCauser;
        AController* const CauserController = Causer ? Cast<AController>(reinterpret_cast<UObject*>(Causer)) : nullptr;
        APawn* Damager = CauserController ? CauserController->GetPawn() : nullptr;
        AActor* Owner = CauserController ? nullptr : Causer;
        for (int32_t Depth = 0; Owner && !Damager && Depth < 4; ++Depth)
        {
            Damager = Cast<APawn>(reinterpret_cast<UObject*>(Owner));
            Owner = Owner->GetOwner();
        }
        if (!Damager && Causer && !CauserController)
        {
            Damager = static_cast<APawn*>(Causer->Instigator);
        }
        UObject* const DamagerState = CauserController ? reinterpret_cast<UObject*>(static_cast<APlayerState*>(CauserController->PlayerState))
            : Damager ? reinterpret_cast<UObject*>(static_cast<APlayerState*>(Damager->PlayerState)) : nullptr;
        if (!DamagerState || DamagerState == OwnState || Damager == reinterpret_cast<APawn*>(DeadPawn))
        {
            continue;
        }
        AActor* const DamagerActor = Damager ? reinterpret_cast<AActor*>(Damager) : Causer;
        const bool bTeammate = UFortKismetLibrary::OnSameTeam(reinterpret_cast<AActor*>(Contributor), DamagerActor);
        if (!TeamAssistedKill.TagName.IsNone() && bTeammate)
        {
            SourceTags.AddTag(TeamAssistedKill);
        }
        const AFortPlayerStateAthena* const DamagerAthenaState = Cast<AFortPlayerStateAthena>(DamagerState);
        // Squad 0 is none (a player or bot placed without one): their team is the squad.
        const uint8_t OwnSquad = AthenaState && AFortPlayerStateAthena::HasSquadId() ? static_cast<uint8_t>(AthenaState->SquadId) : 0;
        const uint8_t DamagerSquad = DamagerAthenaState && AFortPlayerStateAthena::HasSquadId() ? static_cast<uint8_t>(DamagerAthenaState->SquadId) : 0;
        if (!SquadAssistedKill.TagName.IsNone() && bTeammate && (OwnSquad == DamagerSquad || OwnSquad == 0 || DamagerSquad == 0))
        {
            SourceTags.AddTag(SquadAssistedKill);
        }
        if (!InitiatorIsSquadFriend.TagName.IsNone() && !bIsInitiator && AthenaState && AFortPlayerStateAthena::HasFriendsInSquad())
        {
            const TArray<AFortPlayerStateAthena*>& Friends = AthenaState->FriendsInSquad;
            const UObject* const EliminatorState = Eliminator ? reinterpret_cast<const UObject*>(static_cast<APlayerState*>(Eliminator->PlayerState)) : nullptr;
            if ((!EliminatorState || EliminatorState == DamagerState) && Friends.Contains(Cast<AFortPlayerStateAthena>(DamagerState)))
            {
                SourceTags.AddTag(InitiatorIsSquadFriend);
            }
        }
    }
#endif
}

// DamageTags: the damage's own tags (explosive, critical, from above), where the pawn recorded them.
static void SendDamageEvent(UFortQuestManager* QuestManager, AActor* DamagedActor, int32_t Count, AActor* DamageCauser, const FGameplayTagContainer& DamageTags)
{
#if WITH_SERVER_CODE
    UObject* const Victim = reinterpret_cast<UObject*>(DamagedActor);
    APawn* const VictimPawn = Cast<APawn>(Victim);
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    SourceTags.AppendTags(DamageTags);
    FGameplayTagContainer TargetTags;
    UFortQuestManager::AppendOwnedGameplayTags(Victim, TargetTags);
    AFortPlayerController* const VictimController = VictimPawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(VictimPawn->Controller))) : nullptr;
    UFortRegisteredPlayerInfo* const VictimInfo = VictimController ? static_cast<UFortRegisteredPlayerInfo*>(VictimController->MyPlayerInfo) : nullptr;
    if (UFortQuestManager* const VictimQuests = VictimInfo ? VictimInfo->GetAthenaQuestManager() : nullptr)
    {
        FGameplayTagContainer VictimSource;
        FGameplayTagContainer VictimContext;
        VictimQuests->GetSourceAndContextTags(VictimSource, VictimContext);
        TargetTags.AppendTags(VictimSource);
    }
    UFortRegisteredPlayerInfo* const PlayerInfo = Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter());
    AFortPlayerController* const PlayerController = PlayerInfo ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerControllerOf(PlayerInfo))) : nullptr;
    // Core's bots: their outfit's hero class, as their kills read it.
    FCoreAthenaBotManager::AddKillEventTags(Victim, reinterpret_cast<AController*>(PlayerController), TargetTags, SourceTags);
    AFortWeapon* const Weapon = Cast<AFortWeapon>(reinterpret_cast<UObject*>(DamageCauser));
    if (UFortWeaponItemDefinition* WeaponData = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr)
    {
        SourceTags.AppendTags(static_cast<FGameplayTagContainer&>(reinterpret_cast<UFortItemDefinition*>(WeaponData)->GameplayTags));
    }
    // 13.00+: a ridden Loot Shark's bite is its rider's damage (bUseTetheredPawnAsInstigator: 13.00's 0x19FC180 and 13.20's
    // 0x1A5B440 name the shark's TetheredFollower as the instigator and the shark as the causer). 13.20's
    // quest_s13_feat_damage_opponents_lootshark asks for the shark among the source tags (Pawn.Athena.NPC.Wildlife.SpicySake);
    // 13.00's asks for the bite's own Gameplay.Damage.Physical.Creature, which DamageTags has.
    else if (AFortAIPawn* const Creature = Cast<AFortAIPawn>(reinterpret_cast<UObject*>(DamageCauser)))
    {
        AppendCreatureTags(Creature, SourceTags);
    }
    UWorld* const World = PlayerController ? PlayerController->GetWorld() : nullptr;
    if (AFortGameModeAthena* GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr)
    {
        FGameplayTagContainer DealerLocation;
        FGameplayTagContainer VictimLocation;
        GameMode->GetPoiTagsFor(reinterpret_cast<AActor*>(static_cast<APawn*>(PlayerController->Pawn)), DealerLocation);
        GameMode->GetPoiTagsFor(DamagedActor, VictimLocation);
        SourceTags.AppendTags(DealerLocation);
        TargetTags.AppendTags(VictimLocation);
    }
    QuestManager->SendStatEvent(EFortQuestObjectiveStatEvent::GetDamage(), Victim, TargetTags, SourceTags, ContextTags, Count, false);

    // 10.30 (CL-8569414, in Damage_OLD's place) on: "Deal combined damage with your squad or duo" (squaddamage_squad_duo) counts
    // everyone's hits for each of them. 🟡 No sender is left; it went with Damage's. To the team, as the build's other team
    // events: 10.30's row asks for more than one on the team only, and 10.31 had to keep Team Rumble out ("Athena.MaxTeamSize <5").
    static const uint8_t SquadDamage = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"SquadDamage");
    if (SquadDamage != Reflection::InvalidEnumValue && Cast<AFortPlayerPawn>(Victim))
    {
        UFortQuestManager::SendTeamStatEvent(SquadDamage, PlayerController, Victim, TargetTags, SourceTags, ContextTags, Count, false);
    }
#endif
}

bool UFortQuestManager::HasQuestsListeningTo(uint8_t Type) const
{
    const ptrdiff_t ListsOffset = Natives::UFortQuestManager_StatEventQuestsOffset;
    if (ListsOffset >= 0)
    {
        return Type < EFortQuestObjectiveStatEvent::GetMax_None()
            && reinterpret_cast<const TArray<UFortQuestItem*>*>(reinterpret_cast<uintptr_t>(this) + ListsOffset)[Type].Num() > 0;
    }
#if WITH_SERVER_CODE
    // Before 7.40 there are no lists: the current quests' rows, each definition's answer kept.
    if (!HasCurrentQuests() || Type == Reflection::InvalidEnumValue)
    {
        return false;
    }
    static TMap<FName, uint64_t> ListensTo;
    const TArray<UFortQuestItem*>& Quests = const_cast<UFortQuestManager*>(this)->CurrentQuests;
    for (UFortQuestItem* const Quest : Quests)
    {
        UFortQuestItemDefinitionObjectives* const Definition = Quest && Quest->quest_state == EFortQuestState::GetActive() ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        if (!Definition)
        {
            continue;
        }
        uint64_t* Types = ListensTo.Find(Definition->GetFName());
        if (!Types)
        {
            uint64_t Found = 0;
            TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
            for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
            {
                if (const FFortQuestObjectiveStatTableRow* const Row = StatRowOf(Objectives[Index].ObjectiveStatHandle, L"UFortQuestManager::HasQuestsListeningTo"))
                {
                    Found |= uint64_t{ 1 } << (static_cast<uint8_t>(Row->Type) & 63);
                }
                TStructArray<FDataTableRowHandle>& Alternatives = Objectives[Index].AlternativeStatHandles;
                for (int32_t Alternative = 0; Alternative < Alternatives.Num(); ++Alternative)
                {
                    if (const FFortQuestObjectiveStatTableRow* const Row = StatRowOf(Alternatives[Alternative], L"UFortQuestManager::HasQuestsListeningTo"))
                    {
                        Found |= uint64_t{ 1 } << (static_cast<uint8_t>(Row->Type) & 63);
                    }
                }
                ForEachInlineStatType(Objectives[Index], [&Found](uint8_t StatType) { Found |= uint64_t{ 1 } << (StatType & 63); });
            }
            Types = &ListensTo.Add(Definition->GetFName(), Found);
        }
        if (*Types >> (Type & 63) & 1)
        {
            return true;
        }
    }
#endif
    return false;
}

// The Ability event: "use throwable items", "use a Storm Flip" and the like (8.20 to 11.11's ability_athena_thrown_*, target
// Athena.Quests.Ability.Thrown.*, which the throwing abilities have among their AbilityTags; 11.20's Blueprints send a
// ComplexCustom one themselves), and in Save the World Stonewood's "Ride your Hoverboard" (Gameplay.Action.Player.PersonalVehicle,
// GA_Hoverboard's tag) and the hero class quests' Bull Rush, B.A.S.E., Throwing Stars, Mantis Leap and fragments
// (Abilities.Constructor.BullRush and the like, each the ability's own tag). No build has a sender of it, not even 1.8.2 (CL-3741772),
// whose other senders are whole: it was the server's alone. 🟡 Sent as the ability commits, which a throw does once, as the
// item leaves the hand (GA_ThrowConsumable, GA_Athena_Grenade_WithTrajectory): a throw that is cancelled doesn't count.
void UFortQuestManager::BindAbilityCommitted(UAbilitySystemComponent* AbilitySystem)
{
#if WITH_SERVER_CODE
    static TArray<FAbilitySystemBinding> Bound;
    if (!AbilitySystem || !Finder::ResolveAbilityCommittedCallbacksLive())
    {
        return;
    }
    if (!NeedsAbilitySystemBinding(Bound, this, AbilitySystem, AbilitySystem->AbilityCommittedCallbacks))
    {
        return;
    }
    const FDelegateHandle Handle = AbilitySystem->AbilityCommittedCallbacks.AddLambda([WeakThis = TWeakObjectPtr<UFortQuestManager>(this)](UGameplayAbility* Ability)
    {
        UFortQuestManager* const QuestManager = WeakThis.Get();
        const EFortQuestObjectiveStatEvent Type{ EFortQuestObjectiveStatEvent::GetAbility() };
        if (!QuestManager || !Ability || !QuestManager->HasQuestsListeningTo(static_cast<uint8_t>(Type)))
        {
            return;
        }
        FGameplayTagContainer SourceTags;
        FGameplayTagContainer ContextTags;
        QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
        const FGameplayTagContainer TargetTags = Ability->AbilityTags;
        QuestManager->SendStatEvent(Type, reinterpret_cast<UObject*>(Ability), TargetTags, SourceTags, ContextTags, 1, false);
    });
    if (Handle.IsValid())
    {
        Bound.Add(FAbilitySystemBinding{ TWeakObjectPtr<UAbilitySystemComponent>(AbilitySystem), TWeakObjectPtr<UFortQuestManager>(this), Handle });
    }
#endif
}

DEFINE_FUNCTION(UFortQuestManager::execHandlePawnDidDamage)
{
    P_GET_OBJECT(AActor, Z_Param_DamagedActor);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Damage);
    P_GET_OBJECT(AController, Z_Param_InstigatedBy);
    P_GET_OBJECT(AActor, Z_Param_DamageCauser);
    P_GET_STRUCT(FVector, Z_Param_HitLocation);
    P_GET_OBJECT(UObject, Z_Param_HitComponent);
    P_GET_PROPERTY(UNameProperty, Z_Param_BoneName);
    P_GET_STRUCT(FVector, Z_Param_Momentum);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortQuestManager*>(Context)->HandlePawnDidDamage(Z_Param_DamagedActor, Z_Param_Damage, Z_Param_DamageCauser);
    P_NATIVE_END;
}

void UFortQuestManager::HookInitializeQuestAbilities()
{
#if WITH_SERVER_CODE
    // 11.00's exec (CL-9603448 +0x1E45FB0) is folded with the other stripped one-object execs: it reads the pawn and calls
    // the shared empty function. Builds without the UFunction, or whose exec calls a real body, keep theirs.
    UFunction* const Function = FindStaticFunction_InitializeQuestAbilities();
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    if (!Exec)
    {
        return;
    }
    // Finder's result (std::vector), kept by rule.
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = Finder::DecodedDirectCalls(Exec);
    const uintptr_t Native = Calls.empty() ? 0 : Calls.back().second;
    if ((!Native || !Finder::IsStubFunction(Native)) && !Finder::ExecHasNoBody(Function))
    {
        UE_LOG(LogFortQuest, Log, TEXT("Finder: UFortQuestManager::InitializeQuestAbilities is native in this build (exec +0x%llX)"), Exec - Finder::ImageBase());
        return;
    }
    if (!UFortQuestItemDefinitionObjectives::HasQuestAbilitySet() || !UFortKismetLibrary::FindStaticFunction_EquipFortAbilitySet() || !Natives::UObject_GetInterfaceAddress)
    {
        UE_LOG(LogFortQuest, Log, TEXT("Finder: UFortQuestManager::InitializeQuestAbilities is stripped (exec +0x%llX) and not restored here: the build's quests have no ability sets"), Exec - Finder::ImageBase());
        return;
    }
    Function->SetNativeFunc(&execInitializeQuestAbilities);
    bInitializeQuestAbilitiesUnbound = Finder::StringRefs(L"&ThisClass::InitializeQuestAbilities").empty();
    // The pawn's OnDidDamage handler: only where none of the stripped sender calls sends Damage itself.
    UFunction* DidDamageSignature = AFortPawn::StaticClass()->FindDelegateSignature(L"OnDidDamage");
    if (DidDamageSignature && !Finder::StrippedQuestStatEventCallsSend(static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetDamage())))
    {
        // 10.30 (CL-8569414) on: 10.20's flush of the pawn's recorded damage (AFortPlayerController's, see BindDamageDone) is gone.
        HandlePawnDidDamageFunction = StaticClass()->AddNativeFunction(L"HandlePawnDidDamage", &execHandlePawnDidDamage, DidDamageSignature);
    }
    UE_LOG(LogFortQuest, Log, TEXT("Hook UFortQuestManager::InitializeQuestAbilities: native (the build's exec +0x%llX calls the shared empty function +0x%llX); Damage events from the pawn's OnDidDamage: %s"),
        Exec - Finder::ImageBase(), Native - Finder::ImageBase(), HandlePawnDidDamageFunction ? L"yes" : L"no");
#endif
}

void UFortQuestManager::HookNatives()
{
#if WITH_SERVER_CODE
    HookInitializeQuestAbilities();
    HookGiveAthenaXp();
    if (FindStaticFunction_HandleQuestUpdated())
    {
        Finder::ResolveUpdateQuestDisplayLive();
    }
    // Looked up here, so the boot log says it (BindDamageDone uses it from the first player on).
    if (Member_DamageEventFlushDelaySeconds.IsAvailable())
    {
        Finder::ResolveFlushDamageDoneLive(static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetDamage()));
    }
    // InitQuests' register step is compiled out of the client builds with no call left in its place, so Core's runs from
    // the delegate UpdateQuests broadcasts right after it: 7.40 0x149EA96 (profile changed) and 0x148572E call
    // InitQuests (0x14994C0) then UpdateQuests (0x1483260, which broadcasts OnQuestsUpdated at its end, 0x14838F0);
    // 9.20 0x1932136 and 0x191AE2E the same (0x192C4D0, then 0x19188F0).
    const uint8_t NumLists = static_cast<uint8_t>(EFortQuestObjectiveStatEvent::GetMax_None());
    if (!Member_OnQuestsUpdated.IsAvailable() || NumLists == Reflection::InvalidEnumValue || !Finder::ResolveQuestStatEventListenersLive(NumLists))
    {
        return;
    }
    const UFunction* Signature = StaticClass()->FindDelegateSignature(L"OnQuestsUpdated");
    HandleQuestsUpdatedFunction = Signature ? StaticClass()->AddNativeFunction(L"HandleQuestsUpdated", &execHandleQuestsUpdated, Signature) : nullptr;
    if (!HandleQuestsUpdatedFunction)
    {
        UE_LOG(LogFortQuest, Error, TEXT("Quests: OnQuestsUpdated can't call Core's HandleQuestsUpdated, so damage challenges get no events"));
    }
#endif
}

// 11.00 (CL-9603448): the server's registration of the XP component with its player's quest manager went with the build's
// server code. Nothing binds the quest manager's XP delegates (the build has no AddDynamic name for OnXPEvent or
// OnXpUpdated) and nothing writes bRegisteredWithQuestManager (+0x21C, read only by its getter 0x1391F50). That flag is
// what starts the client's in-match XP bar: OnRep_bRegisteredWithQuestManager (0x139EAD0) reads the athena profile's level
// and XP (OnProfileReady 0x13991A0) and broadcasts the delegate (+0xD0) that UAthenaXPBarWidget's construct (0x3B3B080,
// behind UFortRuntimeOptions::bShowXPWidgets, true by default) binds; its handler (0x3B40F70) calls HUD_XP_Bar's
// InitilizeBar, the only place the bar (Collapsed by default) is made visible.
void UFortPlayerControllerAthenaXPComponent::RegisterWithQuestManager(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    UFunction* const XPEventFunction = FindStaticFunction_OnXPEvent();
    UFunction* const XpUpdatedFunction = FindStaticFunction_OnXpUpdated();
    if (!QuestManager || !UFortQuestManager::HasXPDelegates() || !XPEventFunction || !XpUpdatedFunction)
    {
        return;
    }
    FMulticastScriptDelegate& XPGranted = QuestManager->OnObjectiveStatXPGranted;
    XPGranted.AddUniqueDynamic(this, XPEventFunction->GetFName());
    FMulticastScriptDelegate& XpDeltas = QuestManager->OnXpValueDeltasUpdate;
    XpDeltas.AddUniqueDynamic(this, XpUpdatedFunction->GetFName());
    // The controller's quest updates (BroadcastQuestObjectiveStateChanged): a quest completed in the match adds its XP event.
    UFunction* const QuestObjectiveUpdatedFunction = FindStaticFunction_QuestObjectiveUpdated();
    UObject* const Owner = GetOuter();
    if (QuestObjectiveUpdatedFunction && AFortPlayerControllerQuests::HasQuestObjectiveStateChanged() && Owner && Owner->IsA(AFortPlayerControllerQuests::StaticClass()))
    {
        FMulticastScriptDelegate& QuestObjectiveStateChanged = static_cast<AFortPlayerControllerQuests*>(Owner)->OnQuestObjectiveStateChanged;
        QuestObjectiveStateChanged.AddUniqueDynamic(this, QuestObjectiveUpdatedFunction->GetFName());
    }
    if (!bRegisteredWithQuestManager)
    {
        bRegisteredWithQuestManager = true;
        // 11.00's InitRestedXp (0x1394DA0, intact; only its UFunction refers to it) sets RestXP from the server's athena
        // profile (UFortMcpProfileAthena +0x7DC, rested_xp). Its caller went with the server code; the registration is
        // where the match's XP starts.
        UFunction* const InitRestedXpFunction = HasRestXP() ? FindStaticFunction_InitRestedXp() : nullptr;
        float Multiplier = 1.0f;
        if (InitRestedXpFunction)
        {
            ProcessEvent(InitRestedXpFunction, nullptr);
            // The multiplier the quest manager took from the bound profile's season (FRestedXPState).
            UFortMcpProfileAthena* Profile = UAthenaSeasonItemDefinition::HasRestedXpMultiplier()
                ? Cast<UFortMcpProfileAthena>(static_cast<FWeakObjectPtr&>(QuestManager->BoundProfile).Get()) : nullptr;
            UAthenaSeasonItemDefinition* Season = Profile ? Profile->GetActiveSeasonDefinition() : nullptr;
            Multiplier = Season ? static_cast<float>(Season->RestedXpMultiplier) : 1.0f;
            ForgetGoneXPComponents();
            if (!FindRestedXPState(this))
            {
                RestedXPStates.Add(FRestedXPState{ FWeakObjectPtr(this), Multiplier, 0 });
            }
        }
        UE_LOG(LogFortQuest, Log, TEXT("XP events: %s registered with %s%s"), GetOuter() ? *GetOuter()->GetName() : L"", *QuestManager->GetName(),
            *(InitRestedXpFunction ? FString::Printf(L", %d Supercharged XP (x%g)", static_cast<int32_t>(RestXP), Multiplier) : FString()));

        // 11.00+: Epic's server binds OnProfileUpdated (intact, 12.00 0x...418A90: SeasonLevelUIDisplay = max(itself, the
        // AthenaProfile's level stat)) to the athena profile's changes; the binding went with the server code (12.00 has no
        // "&UFortPlayerControllerAthenaXPComponent::OnProfileUpdated" AddDynamic name, and nothing else sets the level on a
        // player's state). Without it the squad banner keeps its designer text, 300000. Bound here, where the server's XP
        // component starts, to the delegate Core has for the profile's stats (the level is one); an answer already in is
        // read now.
        UFunction* const ProfileUpdatedFunction = FindStaticFunction_OnProfileUpdated();
        AFortPlayerController* const Controller = Owner && AFortPlayerController::HasAthenaProfile() ? Cast<AFortPlayerController>(Owner) : nullptr;
        UObject* const ProfileObject = Controller ? static_cast<UObject*>(Controller->AthenaProfile) : nullptr;
        UMcpProfile* const Profile = ProfileObject && UMcpProfile::StaticClass() && ProfileObject->IsA(UMcpProfile::StaticClass()) ? static_cast<UMcpProfile*>(ProfileObject) : nullptr;
        if (ProfileUpdatedFunction && AFortPlayerStateAthena::HasSeasonLevelUIDisplay() && Profile)
        {
            UMcpProfile::FOnItemsUpdated* const StatsUpdated = Profile->GetItemsUpdatedDelegate();
            if (StatsUpdated)
            {
                StatsUpdated->AddUObject(this, &UFortPlayerControllerAthenaXPComponent::HandleAthenaProfileUpdated);
            }
            if (Profile->ProfileRevision >= 0)
            {
                ProcessEvent(ProfileUpdatedFunction, nullptr);
            }
            UE_LOG(LogFortQuest, Log, TEXT("XP events: %s's season level for the squad banner from their athena profile (%s%s)"), *Controller->GetName(),
                Profile->ProfileRevision >= 0 ? L"read now" : L"not in yet", StatsUpdated ? L", and on each stats change" : L"; no stats delegate, so only now");
        }
    }
#endif
}

void UFortPlayerControllerAthenaXPComponent::HandleAthenaProfileUpdated(int64_t UpdateArgument)
{
#if WITH_SERVER_CODE
    if (UFunction* const ProfileUpdatedFunction = FindStaticFunction_OnProfileUpdated())
    {
        ProcessEvent(ProfileUpdatedFunction, nullptr);
    }
#endif
}

int32_t UFortPlayerControllerAthenaXPComponent::GetRestedXPAccum() const
{
#if WITH_SERVER_CODE
    const FRestedXPState* State = FindRestedXPState(this);
    return State ? State->RestedXPAccum : 0;
#else
    return 0;
#endif
}

bool UFortPlayerControllerAthenaXPComponent::HasRestedXPMultiplier() const
{
#if WITH_SERVER_CODE
    const FRestedXPState* State = FindRestedXPState(this);
    return State && State->Multiplier > 1.0f;
#else
    return false;
#endif
}

// 11.00+: the end-of-match screen's medals and quests come from two NetClient RPCs whose sender went with the server code
// (12.00: NAME_ClientMedalsRecived is referenced only by its initializer, no build on hand calls either). Their
// implementations are intact (12.00 vtable +0x438 0x...9040B6B0: each medal into MedalsEarned (+0x360), broadcast +0x238;
// +0x428 0x...9040B7D0: each objective's StatName looked up in the quest manager, its quests into QuestsUpdated (+0x370),
// broadcast +0x250). Their readers are UAthenaPunchCard 0x...932FF020 only at PunchCardLocation EndGame, which places the
// medals on the daily punch card, and UEndOfMatchQuestUpdateWidget 0x...93305010. Epic's call site isn't in any build (21.40's
// PDB has only the two RPCs' _Implementation and _Validate): best guess, the server sent both as the player's match report went to MCP (EndBattleRoyaleGame, whose Medals are the
// medal accolades) with the quest manager's PendingChanges (the parameter is PendingQuestChanges).
//
// The medals have to be there before the client makes its end-of-match screen (#1169, 12.41: a card of 4 medals showed 7).
// UAthenaPunchCard's NativeConstruct at EndGame (12.40 0x4AA9490) leaves out the medals of MedalsEarned the HUD's card placed
// in the match (0x1C24C00), but one that comes later is queued unchecked (0x4AA8600) and takes the next free slot. Core sent
// them all with its backend's answer, 0.4 s after the screen. So they go out as the player's team goes out, in the tick
// before EndGame replicates (OnPawnDied), and later calls send only what was earned since: the First Match medal, which
// comes with the match's results, and the winner's.
// Once per definition: a medal earned again is one more Count on its entry (12.40 0x19928B0), and the client's
// ClientMedalsRecived_Implementation (0x1995A60) reads only AccoladeDef.
struct FMedalsSentThisMatch
{
    FWeakObjectPtr XPComponent;
    TArray<UFortAccoladeItemDefinition*> Medals;
};

static TArray<FMedalsSentThisMatch> MedalsSentThisMatch;

static TArray<UFortAccoladeItemDefinition*>& MedalsSentOf(UFortPlayerControllerAthenaXPComponent* XPComponent)
{
    const FWeakObjectPtr Weak(XPComponent);
    for (int32_t Index = MedalsSentThisMatch.Num() - 1; Index >= 0; --Index)
    {
        if (!MedalsSentThisMatch[Index].XPComponent.Get())
        {
            MedalsSentThisMatch.RemoveAtSwap(Index);
        }
        else if (MedalsSentThisMatch[Index].XPComponent == Weak)
        {
            return MedalsSentThisMatch[Index].Medals;
        }
    }
    FMedalsSentThisMatch& Sent = MedalsSentThisMatch[MedalsSentThisMatch.AddDefaulted()];
    Sent.XPComponent = Weak;
    return Sent.Medals;
}

void UFortPlayerControllerAthenaXPComponent::SendEndOfMatchMedals()
{
#if WITH_SERVER_CODE
    if (FindStaticFunction_ClientMedalsRecived() && FAthenaAccolades::StaticStruct() && EFortAccoladeType::StaticEnum())
    {
        const uint8_t Medal = EFortAccoladeType::GetMedal();
        TArray<UFortAccoladeItemDefinition*>& Sent = MedalsSentOf(this);
        TStructArray<FAthenaAccolades> Medals;
        const TStructArray<FAthenaAccolades>& Accolades = PlayerAccolades;
        for (int32_t Index = 0; Index < Accolades.Num(); ++Index)
        {
            UFortAccoladeItemDefinition* Definition = Accolades[Index].AccoladeDef;
            if (Definition && Definition->GetAccoladeType() == Medal && !Sent.Contains(Definition))
            {
                Sent.Add(Definition);
                FAthenaAccolades::StaticStruct()->CopyScriptStruct(&Medals.AddDefaulted(), &Accolades[Index]);
            }
        }
        if (Medals.Num() > 0)
        {
            ClientMedalsRecived(Medals);
            UE_LOG(LogFortQuest, Log, TEXT("XP events: %s is sent %d medal(s) for the end of its match, %d in all (ClientMedalsRecived)"), GetOuter() ? *GetOuter()->GetName() : L"", Medals.Num(), Sent.Num());
        }
        Medals.Empty();
    }
#endif
}

void UFortPlayerControllerAthenaXPComponent::SendEndOfMatchMedalsAndQuests(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    SendEndOfMatchMedals();
    SendEndOfMatchQuests(QuestManager);
#endif
}

// 12.30's end-of-match quest list (UEndOfMatchQuestUpdateWidget::QuestUpdated 0x...23039E90, for each quest
// ClientQuestsUpdated put in QuestsUpdated) shows a quest only when its objectives' AchievedCount (+0x98) adds up to
// more than their LastKnownMCPCount (+0xA4). In the match the client moves AchievedCount alone, from UpdatedObjectiveStats
// (OnRep 0x...20882A80 -> 0x...2092EB60(qm, 0, 0)); every refresh of its athena profile sets both (0x...209328F0 ->
// 0x...2092EB60(qm, 1, 1) -> 0x...20901100), and it refreshes whenever the server's copy changes in the match (the XP
// component's InMatchProfileVer, OnRep 0x...1FF487A0 queries the profile). So the player's progress is held while
// they're in the match, as Epic's server held it to the match's end: saved every few seconds, the list came up empty
// (#1128). It goes out as the player's match ends, right after ClientQuestsUpdated: the client has the list before its
// refresh, which waits for MCP's answer and InMatchProfileVer's replication and then its own query (the widget reads
// QuestsUpdated as it's built and as the RPC broadcasts). Not delayed: the client of a player who is out may leave
// within seconds, taking the quest manager with it (#274).
bool UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress()
{
    return IsAvailable() && FindStaticFunction_ClientQuestsUpdated() && FFortQuestObjectiveCompletion::StaticStruct();
}

void UFortPlayerControllerAthenaXPComponent::SendEndOfMatchQuests(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = GetOuter() ? AFortGameModeAthena::GetCurrent(GetOuter()) : nullptr;
    if (!GameMode || !HoldsMatchQuestProgress())
    {
        return;
    }
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(GetOuter());
    UFortControllerComponent_Collections* const Collections = UFortControllerComponent_Collections::Get(Controller);
    if (!QuestManager)
    {
        // No quest progress to save, but the match report still needs to know they were out before leaving.
        if (Controller && !Controller->IsDisconnecting())
        {
            GameMode->NotePlayerOut(Controller);
            if (Collections)
            {
                Collections->FlushPending();
            }
        }
        return;
    }
    FQuestsUpdatedThisMatch& Match = MatchQuestUpdatesOf(QuestManager, reinterpret_cast<UObject*>(GameMode));
    // A player who leaves the match alive loses its progress (owner's rule), however the build ends them: 13.00's
    // PawnLeavingGame (0x1DE0360) gives the pawn to an AFortDisconnectedAIController only between the bus and the end game,
    // and otherwise kills it, which comes here from OnPawnDied. One who was out before had it saved then (bQuestsReported),
    // the winner (place 1) has won, and a Creative match only ends by leaving (SendCreativeRankStatEvent).
    if (!Match.bQuestsReported && Controller && Controller->IsDisconnecting() && !AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        AFortPlayerStateAthena* const PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
        if (!PlayerState || PlayerState->Place != 1)
        {
            UE_LOG(LogFortQuest, Log, TEXT("XP events: %s left the match alive, its quest progress isn't saved"), *Controller->GetName());
            return;
        }
    }
    GameMode->NotePlayerOut(Controller);
    if (Collections)
    {
        Collections->FlushPending();
    }
    if (!Match.bQuestsReported)
    {
        Match.bQuestsReported = true;
        TStructArray<FFortQuestObjectiveCompletion> PendingQuestChanges;
        for (const TPair<FString, int32_t>& Completion : Match.ObjectiveCompletions)
        {
            FFortQuestObjectiveCompletion& Change = PendingQuestChanges.AddDefaulted();
            Change.StatName = Completion.Key;
            Change.Count = Completion.Value;
        }
        if (PendingQuestChanges.Num() > 0)
        {
            ClientQuestsUpdated(PendingQuestChanges);
        }
        UE_LOG(LogFortQuest, Log, TEXT("XP events: %s moved %d objective(s) this match (ClientQuestsUpdated), its progress is saved"), GetOuter() ? *GetOuter()->GetName() : L"", PendingQuestChanges.Num());
        PendingQuestChanges.Empty();
    }
    SaveProgress(QuestManager);
#endif
}

// Their elimination noted them as out and saved what the match had moved. Both start again: leaving alive from here loses
// the match's XP and the progress made since (owner's rule), and the next end sends ClientQuestsUpdated once more, whose
// client adds a quest it already lists only once (12.61 0x19FDF60).
void UFortPlayerControllerAthenaXPComponent::ResumeMatchAfterReboot(UFortQuestManager* QuestManager)
{
#if WITH_SERVER_CODE
    AFortGameModeAthena* GameMode = GetOuter() ? AFortGameModeAthena::GetCurrent(GetOuter()) : nullptr;
    if (!GameMode || !HoldsMatchQuestProgress())
    {
        return;
    }
    GameMode->NotePlayerOut(Cast<AFortPlayerControllerAthena>(GetOuter()), false);
    if (QuestManager)
    {
        MatchQuestUpdatesOf(QuestManager, reinterpret_cast<UObject*>(GameMode)).bQuestsReported = false;
    }
#endif
}

void UFortPlayerControllerAthenaXPComponent::ClientMedalsRecived(const TStructArray<FAthenaAccolades>& Medals)
{
    Reflection::FParams Params(FindStaticFunction_ClientMedalsRecived(), true);
    TStructArray<FAthenaAccolades>* Parameter = static_cast<TStructArray<FAthenaAccolades>*>(Params.GetAddress(L"Medals"));
    if (!Parameter)
    {
        return;
    }
    for (int32_t Index = 0; Index < Medals.Num(); ++Index)
    {
        FAthenaAccolades::StaticStruct()->CopyScriptStruct(&Parameter->AddDefaulted(), &Medals[Index]);
    }
    Params.Call(this);
}

void UFortPlayerControllerAthenaXPComponent::ClientQuestsUpdated(const TStructArray<FFortQuestObjectiveCompletion>& PendingQuestChanges)
{
    Reflection::FParams Params(FindStaticFunction_ClientQuestsUpdated(), true);
    TStructArray<FFortQuestObjectiveCompletion>* Parameter = static_cast<TStructArray<FFortQuestObjectiveCompletion>*>(Params.GetAddress(L"PendingQuestChanges"));
    if (!Parameter)
    {
        return;
    }
    for (int32_t Index = 0; Index < PendingQuestChanges.Num(); ++Index)
    {
        FFortQuestObjectiveCompletion::StaticStruct()->CopyScriptStruct(&Parameter->AddDefaulted(), &PendingQuestChanges[Index]);
    }
    Params.Call(this);
}

UFortItemDefinition* UFortQuestItem::GetQuestDefinition() const
{
    return reinterpret_cast<const UFortItem*>(this)->GetItemDefinitionBP();
}

int32_t UFortQuestManager::AdvanceObjective(AFortPlayerController* PlayerController, UFortQuestItem* Quest, UFortQuestObjectiveInfo* Objective, int32_t Count)
{
#if WITH_SERVER_CODE
    // The flush is only looked for on servers at startup (Hook); Save the World's is the same function. Builds that strip
    // it save through Core's SaveStatEvents.
    if (!HasCurrentQuests() || !Quest || !Objective || Count <= 0 || (!Natives::UFortQuestManager_FlushStatEvents && !Finder::ResolveQuestStatEvents()))
    {
        return -1;
    }

    // SendStatEventWithTags adds the event's count to the pending entry of the objective's BackendName, or a new one
    // (1.9 0x8A69D4-0x8A6A7B); the entry's own list of the quests it moved stays empty here, as the flush reads only
    // the name and the count.
    const FString StatName = Objective->BackendName.ToString();
    TStructArray<FFortQuestObjectiveCompletion>& Pending = PendingChanges;
    FFortQuestObjectiveCompletion* Entry = nullptr;
    for (int32_t Index = 0; Index < Pending.Num() && !Entry; ++Index)
    {
        if (static_cast<FString&>(Pending[Index].StatName).Equals(StatName))
        {
            Entry = &Pending[Index];
        }
    }
    if (!Entry)
    {
        Entry = &Pending.AddDefaulted();
        Entry->StatName = StatName;
        Entry->Count = 0;
    }
    Entry->Count = Entry->Count + Count;

    const int32_t Required = Objective->RequiredCount;
    const int32_t NewCount = FMath::Min(Objective->AchievedCount + Count, FMath::Max(Required, 0));
    Objective->AchievedCount = NewCount;
    SaveProgress(this);

    // The objective's new count for the client.
    ShowObjectiveCount(this, PlayerController, Quest, Objective->BackendName, NewCount);
    UpdateQuestDisplay(Cast<AFortPlayerControllerAthena>(PlayerController));
    return NewCount;
#else
    return -1;
#endif
}

void UFortQuestManager::GetSourceAndContextTags(FGameplayTagContainer& OutSourceTags, FGameplayTagContainer& OutContextTags)
{
    Reflection::FParams Params(StaticFunction_GetSourceAndContextTags(), true);
    if (Params.Call(this))
    {
        OutSourceTags = Params.Take<FGameplayTagContainer>(L"OutSourceTags");
        OutContextTags = Params.Take<FGameplayTagContainer>(L"OutContextTags");
    }
}

bool UFortQuestManager::HasCompletedTransientQuest(const UFortItemDefinition* Definition)
{
    Reflection::FParams Params(FindStaticFunction_HasCompletedTransientQuest(), true);
    return Definition && FindStaticFunction_HasCompletedTransientQuest() && Params.Set(L"Definition", const_cast<UFortItemDefinition*>(Definition)) && Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

UFortQuestItem* UFortQuestManager::GetQuestWithDefinition(UFortQuestItemDefinition* Definition)
{
    Reflection::FParams Params(StaticFunction_GetQuestWithDefinition());
    Params.Set(L"Definition", Definition);
    return Params.Call(this) ? Params.Take<UFortQuestItem*>(L"ReturnValue") : nullptr;
}

bool UFortQuestManager::HasActiveQuest(UFortQuestItemDefinition* Definition)
{
    UFortQuestItem* Quest = Definition ? GetQuestWithDefinition(Definition) : nullptr;
    return Quest && Quest->quest_state == EFortQuestState::GetActive();
}

// Battle Royale's challenges don't move while the match is on its warmup island. 21.40 gates them in the Athena quest
// manager component's CanMakeQuestProgression (UFortQuestManagerComponent_Athena, which the quest manager asks through
// OnCanMakeQuestProgression), and its Blueprints wait for progression on the game state's phase
// (UFortAsyncAction_WaitQuestProgressionEnabled::HandleGamePhaseChanged, an EAthenaGamePhase). Only a quest whose
// definition allows it moves there (UFortQuestItemDefinition::CanProgressInBRWarmup), and no build Core supports has that.
// 7.00's quest manager has no components and its SendStatEventWithTags is stripped (Core's SendStatEventWithTagsCore), and
// the stat rows don't keep the warmup out by themselves: collect_common_rarity_item (Collect, target Rarity.Common, source
// Homebase.Class, context Athena.Playlist) matches a pickup on the island, because the game mode's GameContextTags hold
// the playlist's tags from its load (the game state's GetAthenaPlaylistContextTags, 0xC4CB90, reads no phase). So every
// weapon picked up there counted (#475). 1.8.2's own SendStatEventWithTags (0x8984E0) reads no game phase (its tests are
// the authority, the event type and the quests' states): Epic took Battle Royale's challenges from the match's stats then.
bool UFortQuestManager::CanMakeQuestProgression() const
{
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(GWorld);
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    AFortGameStateAthena* GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return !GameState || static_cast<uint8_t>(GameState->GamePhase) > EAthenaGamePhase::GetWarmup();
}

void UFortQuestManager::SendStatEvent(EFortQuestObjectiveStatEvent Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush)
{
    // Builds that strip the stat events (1.10) have the shared empty function as the typed wrapper.
    if (Natives::UFortQuestManager_bStatEventsStripped)
    {
        SendStatEventCall(this, static_cast<uint8_t>(Type), TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
        return;
    }
    if (Natives::UFortQuestManager_SendStatEvent)
    {
        Natives::UFortQuestManager_SendStatEvent(this, static_cast<uint8_t>(Type), TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
    }
}

// The places the player's pawn stands in (Athena.Location.*), as the game's senders give the source's.
static void AppendLocationTags(const UFortQuestManager* QuestManager, FGameplayTagContainer& Tags)
{
#if WITH_SERVER_CODE
    UFortRegisteredPlayerInfo* const PlayerInfo = Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter());
    AFortPlayerController* const PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
    APawn* const Pawn = PlayerController ? PlayerController->GetPawn() : nullptr;
    UWorld* const World = Pawn ? PlayerController->GetWorld() : nullptr;
    if (AFortGameModeAthena* GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr)
    {
        FGameplayTagContainer Location;
        GameMode->GetPoiTagsFor(reinterpret_cast<AActor*>(Pawn), Location);
        Tags.AppendTags(Location);
    }
#endif
}

// The events whose senders give no places although objectives ask for one among the source tags. The Interact, Land, Visit
// and Kill senders call GetPoiTagsFor themselves; Destroy's (ScoreBuildingEvent, 13.00 0x22F940F, 13.20 0x1DD55A0) and Heal's
// (13.00 0x1E192DC) don't, nor do Core's Collect, Emote and Spray. 13.20: quest_s13_w4_q06 (Collect metal,
// Athena.Location.POI.OilrigIslands), quest_s13_w3_q04 (Emote, Athena.Quests.DanceLocation.Crane), quest_s13_w3_q06 (Destroy
// cars, Athena.Location.POI.RetailRow). Best guess: Epic's stripped SendStatEventWithTags added them for every event.
// The source tags have no named place on the older builds either (GetSourceAndContextTags 6.00 0x1295510, 7.40 0x14958B0, 10.40
// 0x1A33590), whose dance_location_*, spray_location_* and 9.30's collect_building_resources_specificlocation_* ask for one.
// Builds before 6.00 need nothing here: their dance and spray rows (3.0's DiscoFloor and Forbidden, 4.x's FilmCamera and
// HeroPoster, 5.10's BirthdayCake) ask only for small volumes, whose tags AFortPoiVolume::CheckPawnOverlap (4.1 0xA83600,
// 5.41 0xC49640, 6.00 0xC7F260) puts on the player's ability system component as loose tags, and GetSourceAndContextTags
// (4.1 0xFF3F70, 5.41 0x12452E0) gives that component's tags. The large volumes, the named places, are never on it.
// Destroy from 6.21 (CL-4526925), whose Battle Royale ScoreBuildingEvent sends it to the player alone (7.40 0xD55DB8, 10.40
// 0x11DCE39); 6.00 to 6.20 send it to the player's whole team (SendsDestroyToTeam). No objective before Chapter 2 asks a
// Heal event for a place.
static bool NeedsLocationTags(uint8_t Type)
{
#if WITH_SERVER_CODE
    static const TArray<uint8_t> Types = []
    {
        TArray<uint8_t> Found;
        const auto AddFrom = [&Found](const wchar_t* Name, uint32_t FirstChangelist)
        {
            const uint8_t Value = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(Name);
            if (Value != Reflection::InvalidEnumValue && Packed::Changelist() >= FirstChangelist)
            {
                Found.Add(Value);
            }
        };
        AddFrom(L"Collect", 4395664);
        AddFrom(L"Emote", 4395664);
        AddFrom(L"Spray", 4395664);
        AddFrom(L"Destroy", 4526925);
        AddFrom(L"Heal", 9562734);
        return Found;
    }();
    return Types.Contains(Type);
#else
    return false;
#endif
}

#if WITH_SERVER_CODE
// 6.00 to 6.20: the Battle Royale game mode's Destroy event goes to every teammate with the source tags of the player who
// destroyed the building (6.00 0xE88B30, its send at 0xE88D20), without their named place, which 6.20's
// destroy_fortnitemares_ghostdeco_* rows ask for (Athena.Location.POI.DustyDivot).
static bool SendsDestroyToTeam(uint8_t Type)
{
    static const uint8_t Destroy = EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Destroy");
    return Destroy != Reflection::InvalidEnumValue && Type == Destroy && Packed::Changelist() >= 4395664 && Packed::Changelist() < 4526925;
}

// The place such an event happened at. The event doesn't say who destroyed the building, and GetPoiTagsFor takes only a
// player's pawn (6.00 0xC214F0), so it is asked for the team's pawn nearest to the building (Core's best guess).
static void AppendDestroyLocationTags(const UFortQuestManager* QuestManager, UObject* Building, FGameplayTagContainer& Tags)
{
    AActor* const BuildingActor = Building ? Cast<AActor>(Building) : nullptr;
    UFortRegisteredPlayerInfo* const PlayerInfo = Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter());
    AFortPlayerController* const PlayerController = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
    AFortPlayerState* const PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    AFortTeamInfo* const Team = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(GWorld);
    if (!BuildingActor || !GameMode || !Team || !AFortTeamInfo::HasTeamMembers())
    {
        return;
    }
    const FVector Location = BuildingActor->GetTransform().Translation;
    APawn* Nearest = nullptr;
    float NearestSquared = 0.0f;
    const TArray<AController*>& Members = Team->TeamMembers;
    for (AController* Member : Members)
    {
        APawn* const Pawn = Member ? Member->GetPawn() : nullptr;
        if (!Pawn)
        {
            continue;
        }
        const float DistanceSquared = (reinterpret_cast<AActor*>(Pawn)->GetTransform().Translation - Location).SizeSquared();
        if (!Nearest || DistanceSquared < NearestSquared)
        {
            Nearest = Pawn;
            NearestSquared = DistanceSquared;
        }
    }
    if (Nearest)
    {
        FGameplayTagContainer Places;
        GameMode->GetPoiTagsFor(reinterpret_cast<AActor*>(Nearest), Places);
        Tags.AppendTags(Places);
    }
}
#endif

#if WITH_SERVER_CODE
// The completion of a quest given in the match, sent once more: the component's CompleteQuest (15.00 CL-14835335 0x1FB69C0) sends
// the last objective's tags at itself whether or not the quest is still active. The quest's own objective doesn't take the second
// one, but the challenges that count such quests did: "Complete Bounties" moved by two for one bounty. Best guess: Epic's test is in
// the stripped send. Each grant is a quest item of its own (0x2C386F0), so the same quest given again counts again.
static bool IsGivenQuestCompletedBefore(UFortQuestManager* This, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags)
{
    if (!UFortControllerComponent_TransientQuests::StaticClass() || !Cast<UFortControllerComponent_TransientQuests>(TargetObject) || !UFortQuestManager::HasCurrentQuests())
    {
        return false;
    }
    bool bCompletedBefore = false;
    const TArray<UFortQuestItem*>& Quests = This->CurrentQuests;
    for (UFortQuestItem* const Quest : Quests)
    {
        UFortQuestItemDefinitionObjectives* const Definition = Quest ? Cast<UFortQuestItemDefinitionObjectives>(Quest->GetQuestDefinition()) : nullptr;
        if (!Definition || !Definition->IsAthenaTransientQuest())
        {
            continue;
        }
        const bool bActive = Quest->quest_state == EFortQuestState::GetActive();
        TStructArray<FFortMcpQuestObjectiveInfo>& Objectives = Definition->Objectives;
        for (int32_t Index = 0; Index < Objectives.Num(); ++Index)
        {
            if (!MatchingInlineStat(Objectives[Index], EFortQuestObjectiveStatEvent::GetComplexCustom(), TargetObject, TargetTags, SourceTags, ContextTags))
            {
                continue;
            }
            if (bActive)
            {
                return false;
            }
            bCompletedBefore |= Quest->quest_state == EFortQuestState::GetCompleted();
        }
    }
    return bCompletedBefore;
}
#endif

void UFortQuestManager::SendComplexCustomStatEvent(UObject* TargetObject, const FGameplayTagContainer& AdditionalSourceTags, const FGameplayTagContainer& TargetTags, bool& QuestActive, bool& QuestCompleted,
    int32_t Count)
{
#if WITH_SERVER_CODE
    // What the build's native keeps (7.10 0x1372BD0, 7.20 0x1457270, 7.40 0x14A7B50): the player's source and context tags
    // (GetSourceAndContextTags, its first call) and AdditionalSourceTags appended to the source tags. The event itself
    // went with the stripped SendStatEventWithTags: a ComplexCustom one at TargetObject with TargetTags, which the
    // challenges' ComplexCustom objectives listen to (7.20's destroy_biplanes_in_air and use_zipline, 7.30's
    // complete_timed_trial_biplane_0N and destroy_athena_golden_balloon_NN by their Athena.Quests.* tags, 7.40's
    // collect_creative_coin_custom).
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    GetSourceAndContextTags(SourceTags, ContextTags);
    SourceTags.AppendTags(AdditionalSourceTags);
    // 11.20 (CL-10297577): the daily challenges' catch_item_fishing_lazy, _slurpy and _sweaty (Athena.Location.* as a source tag)
    // and the feat catch_fish_sunnyshores are sent by BGA_Athena_FlopperSpawn_Parent with FlopperSpawn's tags alone, so the
    // places came with the stripped send. Older chapters' events are left as they were.
    if (Packed::Changelist() >= 9562734)
    {
        AppendLocationTags(this, SourceTags);
    }
    if (IsGivenQuestCompletedBefore(this, TargetObject, TargetTags, SourceTags, ContextTags))
    {
        QuestActive = false;
        QuestCompleted = false;
        UE_LOG(LogFortQuest, Log, TEXT("Quests: %s is told again that a quest given in the match is completed, it counts once"), *GetName());
        return;
    }
    bLastEventMatchedObjective = false;
    bLastEventCompletedObjective = false;
    bSendingComplexCustomStatEvent = true;
    SendStatEvent(EFortQuestObjectiveStatEvent::GetComplexCustom(), TargetObject, TargetTags, SourceTags, ContextTags, Count, false);
    bSendingComplexCustomStatEvent = false;
    // Core's: 7.30's QuestActive and QuestCompleted (the build's native never writes them) are whether the event matched
    // an objective of one of the player's active quests, and whether it brought one to its count.
    QuestActive = bLastEventMatchedObjective;
    QuestCompleted = bLastEventCompletedObjective;
    static bool bLoggedFirstUse = false;
    if (!bLoggedFirstUse)
    {
        bLoggedFirstUse = true;
        UE_LOG(LogFortQuest, Log, TEXT("UFortQuestManager::SendComplexCustomStatEvent: first event for %s (target %s, %d target tags; an active quest's objective %s%s)"), *GetName(),
            TargetObject ? *TargetObject->GetName() : L"none", TargetTags.Num(), QuestActive ? L"matched" : L"didn't match", QuestCompleted ? L", completed" : L"");
    }
#endif
}

// The managers a Blueprint has sent a zipline ride's event to that no ride has taken yet (TakeZipliningStatEvent).
static TArray<FWeakObjectPtr> ZipliningStatEvents;

static void NoteZipliningStatEvent(UFortQuestManager* QuestManager, const FGameplayTagContainer& AdditionalSourceTags)
{
    const FName ZipliningTag(L"Gameplay.Action.Player.Ziplining", FNAME_Find);
    if (ZipliningTag.IsNone() || !AdditionalSourceTags.HasTag(FGameplayTag{ ZipliningTag }))
    {
        return;
    }
    for (int32_t Index = ZipliningStatEvents.Num() - 1; Index >= 0; --Index)
    {
        UObject* const Noted = ZipliningStatEvents[Index].Get();
        if (!Noted || Noted == QuestManager)
        {
            ZipliningStatEvents.RemoveAt(Index);
        }
    }
    ZipliningStatEvents.Add(FWeakObjectPtr(QuestManager));
}

bool UFortQuestManager::TakeZipliningStatEvent()
{
    for (int32_t Index = 0; Index < ZipliningStatEvents.Num(); ++Index)
    {
        if (ZipliningStatEvents[Index].Get() == this)
        {
            ZipliningStatEvents.RemoveAt(Index);
            return true;
        }
    }
    return false;
}

// The native (the containers by value, which the callee destroys, as the build's native does):
// 7.10's and 7.20's five arguments, and 7.30's with the out parameters' addresses.
static void SendComplexCustomStatEventHK(UFortQuestManager* This, UObject* TargetObject, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags, int32_t Count)
{
    NoteZipliningStatEvent(This, AdditionalSourceTags);
    bool QuestActive = false;
    bool QuestCompleted = false;
    This->SendComplexCustomStatEvent(TargetObject, AdditionalSourceTags, TargetTags, QuestActive, QuestCompleted, Count);
}

static void SendComplexCustomStatEventWithResultsHK(UFortQuestManager* This, UObject* TargetObject, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags, bool* QuestActive,
    bool* QuestCompleted, int32_t Count)
{
    NoteZipliningStatEvent(This, AdditionalSourceTags);
    bool Active = false;
    bool Completed = false;
    This->SendComplexCustomStatEvent(TargetObject, AdditionalSourceTags, TargetTags, Active, Completed, Count);
    if (QuestActive)
    {
        *QuestActive = Active;
    }
    if (QuestCompleted)
    {
        *QuestCompleted = Completed;
    }
}

// 16.00 (CL-15685441, 0x4A1E3C8): the stripped native ignores TargetObject, the results and Count, and its callers no longer
// pass them: rdx and the stack hold whatever was there (0x4322DC8, thanking the bus driver). Only the containers are read; the
// exec, which has them all, is Core's own (execSendComplexCustomStatEvent).
static void SendComplexCustomStatEventTagsHK(UFortQuestManager* This, [[maybe_unused]] void* NotPassed, FGameplayTagContainer AdditionalSourceTags, FGameplayTagContainer TargetTags)
{
    SendComplexCustomStatEventHK(This, nullptr, AdditionalSourceTags, TargetTags, 1);
}

// Collect and Craft events name the item definition, which item-event objectives (ItemReference) and stat rows with
// Item.* conditions are matched against.
void UFortQuestManager::SendNamedStatEvent(const wchar_t* Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& AdditionalSourceTags, int32_t Count, bool bFlush)
{
    const EFortQuestObjectiveStatEvent Event{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(Type) };
    if (static_cast<uint8_t>(Event) == Reflection::InvalidEnumValue)
    {
        return;
    }
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    GetSourceAndContextTags(SourceTags, ContextTags);
    SourceTags.AppendTags(AdditionalSourceTags);
    SendStatEvent(Event, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
}

void UFortQuestManager::AppendOwnedGameplayTags(UObject* Actor, FGameplayTagContainer& Tags)
{
    static UFunction* Function = FindObject<UFunction>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface:GetOwnedGameplayTags");
    // Calling an interface's function on an object without the interface crashes (UFunction::Invoke passes its null address).
    static UClass* const Interface = FindObject<UClass>(nullptr, L"/Script/GameplayTags.GameplayTagAssetInterface");
    if (Actor && Interface && Natives::UObject_GetInterfaceAddress && !Natives::UObject_GetInterfaceAddress(Actor, Interface))
    {
        return;
    }
    Reflection::FParams Params(Function, true);
    if (Actor && Function && Params.Call(Actor))
    {
        Tags.AppendTags(Params.Take<FGameplayTagContainer>(L"TagContainer"));
    }
}

void UFortQuestManager::SendItemStatEvent(EFortQuestObjectiveStatEvent Type, UFortItemDefinition* ItemDefinition, int32_t Count)
{
#if WITH_SERVER_CODE
    if (!ItemDefinition || Count <= 0)
    {
        return;
    }

    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    GetSourceAndContextTags(SourceTags, ContextTags);
    SendStatEvent(Type, ItemDefinition, ItemDefinition->GameplayTags, SourceTags, ContextTags, Count, false);
#endif
}

void UFortQuestManager::ProcessPendingStatEvents()
{
#if WITH_SERVER_CODE
    if (!HasCurrentQuests() || PendingChanges.Num() == 0)
    {
        return;
    }
    if (!Natives::UFortQuestManager_FlushStatEvents)
    {
        SaveStatEvents(this);
        return;
    }
    alignas(16) uint8_t OnComplete[0x40] = {};
    Natives::UFortQuestManager_FlushStatEvents(this, OnComplete);
#endif
}

void UFortQuestManager::SendEndPrimaryMission(const FString& MatchmakingSessionId, const FString& MissionName, const FString& MissionStatus, TStructArray<FFortQuestEarnedBadgeData>& EarnedBadges, const TArray<FString>& EarnedItemCaches, int32_t DifficultyIncreaseTier, int32_t NumMissionPoints, bool bCriticalMatchBonus)
{
    if (Natives::UFortQuestManager_SendEndPrimaryMission)
    {
        // The builds that still have it (to 1.9.1) predate the BluGlo Difficulty Pylon and item caches, so there is no
        // tier or cache to send.
        Natives::UFortQuestManager_SendEndPrimaryMission(this, MatchmakingSessionId, MissionName, MissionStatus, EarnedBadges, NumMissionPoints, bCriticalMatchBonus);
        return;
    }

#if WITH_SERVER_CODE
    // 1.10 strips it (Finder::ResolveZoneEndLive). As 1.9.1's does (0x8BA710), the quest manager's bound account profile
    // sends EndPrimaryMission with the objective progress not yet saved, through the dedicated server's command URL.
    UFortMcpProfileCampaign* Account = Cast<UFortMcpProfileCampaign>(static_cast<FWeakObjectPtr&>(BoundProfile).Get());
    FScriptArray& Pending = PendingChanges;
    if (!Account || !Account->EndPrimaryMission(Pending, MatchmakingSessionId, MissionName, MissionStatus, EarnedBadges, EarnedItemCaches, DifficultyIncreaseTier, NumMissionPoints, bCriticalMatchBonus))
    {
        UE_LOG(LogFortQuest, Error, TEXT("EndPrimaryMission: %s has no campaign profile to send it to, or the build has no such command"), *GetName());
    }
#endif
}

void UFortQuestManager::SendEndMatch(const FString& MatchmakingSessionId, const FString& MissionName, const FString& MissionStatus, const FString& AccountId, TStructArray<FFortQuestEarnedBadgeData>& EarnedBadges, const TArray<FString>& EarnedItemCaches, int32_t DifficultyIncreaseTier, int32_t NumMissionPoints, int32_t TotalScore, bool bCriticalMatchBonus)
{
#if WITH_SERVER_CODE
    // EndMatch's PlayersAndMatchEndData can carry every player, but a response's notifications reach only the player
    // whose profile sent the command (5.21's parser, 0x8D8E00, reads only a notification's type and primary, as 1.x's
    // 0x3903DB0 did), and each player's earnScore notification is what finalizes their results screen's XP. So each
    // player's entry goes through their own account profile, as their EndPrimaryMission did.
    UFortMcpProfileCampaign* Account = Cast<UFortMcpProfileCampaign>(static_cast<FWeakObjectPtr&>(BoundProfile).Get());
    UScriptStruct* const BadgeStruct = FFortQuestEarnedBadgeData::StaticStruct();
    if (!Account || !FAccountIdAndMatchEndData::StaticStruct() || !BadgeStruct)
    {
        UE_LOG(LogFortQuest, Error, TEXT("EndMatch: %s has no campaign profile to send it to"), *GetName());
        return;
    }

    TStructArray<FAccountIdAndMatchEndData> PlayersAndMatchEndData;
    FAccountIdAndMatchEndData& Entry = PlayersAndMatchEndData.AddDefaulted();
    Entry.AccountId = AccountId;
    // The objective progress not yet saved moves in, as EndPrimaryMission's Advance did.
    FScriptArray& Pending = PendingChanges;
    Swap(Entry.GetMember_Advance(), Pending);
    TStructArray<FFortQuestEarnedBadgeData>& Badges = static_cast<TStructArray<FFortQuestEarnedBadgeData>&>(Entry.GetMember_EarnedBadgeData());
    for (int32_t Index = 0; Index < EarnedBadges.Num(); ++Index)
    {
        BadgeStruct->CopyScriptStruct(&Badges.AddDefaulted(), &EarnedBadges[Index]);
    }
    TArray<FString>& ItemCaches = Entry.GetMember_EarnedItemCaches();
    for (const FString& ItemCache : EarnedItemCaches)
    {
        ItemCaches.Add(ItemCache);
    }
    Entry.TotalScore = TotalScore;
    Entry.bCriticalMatchBonus = bCriticalMatchBonus;
    Entry.NumMissionPoints = NumMissionPoints;
    if (FAccountIdAndMatchEndData::HasMissionLeechScaling())
    {
        Entry.MissionLeechScaling = 1.0f;
    }
    if (Account->EndMatch(PlayersAndMatchEndData, MatchmakingSessionId, MissionName, MissionStatus, DifficultyIncreaseTier))
    {
        UE_LOG(LogFortQuest, Log, TEXT("EndMatch: %s %s for %s: total score %d, critical match bonus %s, %d mission points, %d badge type(s), %d item cache(s), difficulty increase tier %d"), *MissionName, *MissionStatus,
            *AccountId, TotalScore, bCriticalMatchBonus ? TEXT("true") : TEXT("false"), NumMissionPoints, EarnedBadges.Num(), EarnedItemCaches.Num(), DifficultyIncreaseTier);
    }
    else
    {
        UE_LOG(LogFortQuest, Error, TEXT("EndMatch: %s has no EndMatch command, %s gets no mission rewards"), *Account->GetClass()->GetName(), *AccountId);
    }
    // Empty once EndMatch took the entry; otherwise its strings and arrays are freed here.
    PlayersAndMatchEndData.Empty();
#endif
}

#if WITH_SERVER_CODE
// 16.00 on: what the senders with the wrapper inlined into nothing sent (Finder::InlinedStatEventSites). The quest manager an
// event's tags are gathered of isn't kept by its sender, so it is remembered by where the source tags are.
static TMap<const void*, UFortQuestManager*> GatheringQuestManagers;
static void (*GetSourceAndContextTagsOG)(UFortQuestManager* This, FGameplayTagContainer& SourceTags, FGameplayTagContainer& ContextTags) = nullptr;
static void (*DestroyTagsOG)(FGameplayTagContainer* This) = nullptr;
static void* (*AppendInteractTagsOG)(void* This, FGameplayTagContainer& TargetTags) = nullptr;

static uint8_t* AddressOf(const Finder::FSenderLocal& Local, const CONTEXT& Registers)
{
    return Local.bFound ? reinterpret_cast<uint8_t*>(Local.bFrame ? Registers.Rbp : Registers.Rsp) + Local.Displacement : nullptr;
}

// Logs each sender's first event and every tenfold after it: a player's distance alone is an event a second.
static void SendInlinedStatEvent(UFortQuestManager* QuestManager, Finder::EStatEventSender Sender, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer* TargetTags, const FGameplayTagContainer* SourceTags, const FGameplayTagContainer* ContextTags, int32_t Count = 1, bool bFlush = false)
{
    static int32_t Sent[static_cast<int32_t>(Finder::EStatEventSender::Max)] = {};
    const FGameplayTagContainer NoTags;
    int32_t Number = ++Sent[static_cast<int32_t>(Sender)];
    const int32_t Total = Number;
    while (Number >= 10 && Number % 10 == 0)
    {
        Number /= 10;
    }
    if (Number == 1)
    {
        UE_LOG(LogFortQuest, Log, TEXT("Stat event sender %d: event type %d number %d, target %s, count %d, quest manager %s"), static_cast<int32_t>(Sender), static_cast<int32_t>(Type), Total, *GetNameSafe(TargetObject), Count,
            *GetNameSafe(QuestManager));
    }
    if (QuestManager)
    {
        SendStatEventCall(QuestManager, Type, TargetObject, TargetTags ? *TargetTags : NoTags, SourceTags ? *SourceTags : NoTags, ContextTags ? *ContextTags : NoTags, Count, bFlush);
    }
}

// The metres since the last event. 15.50's sender (0x2E59800) counts the distance it has just added to the player state's running
// total; 16.00's (0x4986E64) keeps the total alone.
static int32_t TraveledSinceLastEvent(APawn* Pawn, int32_t TotalOffset)
{
    static TMap<const void*, float> LastTotals;
    const uint8_t* const PlayerState = Pawn ? reinterpret_cast<const uint8_t*>(static_cast<APlayerState*>(Pawn->PlayerState)) : nullptr;
    if (!PlayerState)
    {
        return 0;
    }
    const float Total = *reinterpret_cast<const float*>(PlayerState + TotalOffset);
    float& Last = LastTotals.FindOrAdd(PlayerState);
    const float Traveled = Total >= Last ? Total - Last : Total;
    Last = Total;
    return static_cast<int32_t>(Traveled);
}

static void SendInlinedStatEvents(const Finder::FInlinedStatEventSite& Site, const CONTEXT& Registers, const FGameplayTagContainer* InteractTargetTags)
{
    using ESender = Finder::EStatEventSender;
    using EEvent = EFortQuestObjectiveStatEvent;
    const FGameplayTagContainer* SourceTags = reinterpret_cast<const FGameplayTagContainer*>(AddressOf(Site.SourceTags, Registers));
    const FGameplayTagContainer* const ContextTags = reinterpret_cast<const FGameplayTagContainer*>(AddressOf(Site.ContextTags, Registers));
    const FGameplayTagContainer* const TargetTags = InteractTargetTags ? InteractTargetTags : reinterpret_cast<const FGameplayTagContainer*>(AddressOf(Site.TargetTags, Registers));
    const auto Object = [](DWORD64 Register) { return reinterpret_cast<UObject*>(Register); };
    const auto TargetOr = [&Site, &Registers](DWORD64 Register) { return reinterpret_cast<UObject*>(Site.TargetRegister >= 0 ? (&Registers.Rax)[Site.TargetRegister] : Register); };
    const auto FlagOr = [&Site, &Registers](DWORD64 Register) { return Site.FlagRegister >= 0 ? (&Registers.Rax)[Site.FlagRegister] : Register; };
    const auto QuestManagerOf = [](DWORD64 Controller) -> UFortQuestManager*
    {
        using FGetQuestManager = UFortQuestManager* (*)(void*, uint8_t);
        void* const This = reinterpret_cast<void*>(Controller);
        return This ? reinterpret_cast<FGetQuestManager>((*static_cast<void***>(This))[Finder::StrippedStatEventsQuestManagerSlot()])(This, static_cast<uint8_t>(ESubGame::GetInvalid())) : nullptr;
    };
    UFortQuestManager* QuestManager = nullptr;
    if (Site.Gather)
    {
        UFortQuestManager** const Gathering = GatheringQuestManagers.Find(SourceTags);
        QuestManager = Gathering ? *Gathering : nullptr;
        GatheringQuestManagers.Remove(SourceTags);
    }
    const auto Send = [&](uint8_t Type, UObject* Target, int32_t Count = 1, bool bFlush = false)
    {
        SendInlinedStatEvent(QuestManager, Site.Sender, Type, Target, TargetTags, SourceTags, ContextTags, Count, bFlush);
    };

    // Counts and flushes as 15.50's senders pass them.
    switch (Site.Sender)
    {
    case ESender::Land:
        Send(EEvent::GetLand(), Object(Registers.Rdi));
        // A pawn that lands off the POI manager's map. On it the manager has just been told (0x434AF1C) and sends the visit.
        if ((FlagOr(Registers.R13) & 8) && !Registers.Rsi)
        {
            Send(EEvent::GetVisit(), Object(Registers.Rdi));
        }
        break;
    case ESender::StormPhase:
    {
        using FGetPawn = UObject* (*)(void*);
        void* const Controller = reinterpret_cast<void*>(Registers.Rdi);
        Send(EEvent::GetStormPhase(), reinterpret_cast<FGetPawn>((*static_cast<void***>(Controller))[Site.Member / 8])(Controller));
        break;
    }
    case ESender::LauncherInteract:
        Send(EEvent::GetInteract(), TargetOr(Registers.Rsi), 1, true);
        break;
    case ESender::PlaceTrap:
        Send(EEvent::GetPlaceTrap(), Object(Registers.Rsi));
        break;
    case ESender::DownOrElim:
        Send(EEvent::GetDownOrElim(), Object(Registers.Rdi));
        break;
    case ESender::HealSelf:
    case ESender::HealOther:
        Send(EEvent::GetHeal(), Object(Registers.Rsi), static_cast<int32_t>(Registers.R14));
        break;
    case ESender::Visit:
    {
        UObject* const Place = *reinterpret_cast<UObject**>(AddressOf(Site.Object, Registers));
        Send(EEvent::GetVisit(), Place);
        if (Site.Flag.bFound ? *AddressOf(Site.Flag, Registers) != 0 : (Registers.R13 & 0xFF) != 0)
        {
            Send(EEvent::GetVisitDiscoverPOI(), Place, 100);
        }
        break;
    }
    case ESender::WeakSpot:
        Send(EEvent::GetComplexCustom(), TargetOr(Registers.Rbx));
        break;
    case ESender::BattleLabSpawn:
        Send(EEvent::GetComplexCustom(), nullptr);
        break;
    case ESender::Interact:
    {
        Send(EEvent::GetInteract(), Object(Registers.Rbx), 1, true);
        // 15.21 (0x24E0CE9) also sends the team TeamInteract, unless the instigator's controller is an
        // AFortPlayerControllerAthena: Save the World's quests. 16.20 keeps the cast after the gathering (0x47B165E).
        static const uint8_t TeamInteract = EEvent::StaticEnumInfo().FindValue(L"TeamInteract");
        UFortRegisteredPlayerInfo* const PlayerInfo = QuestManager ? Cast<UFortRegisteredPlayerInfo>(QuestManager->GetOuter()) : nullptr;
        AFortPlayerController* const Instigator = PlayerInfo ? PlayerControllerOf(PlayerInfo) : nullptr;
        if (Instigator && TeamInteract != Reflection::InvalidEnumValue && !Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(Instigator)))
        {
            const FGameplayTagContainer NoTags;
            UFortQuestManager::SendTeamStatEvent(TeamInteract, Instigator, Object(Registers.Rbx), TargetTags ? *TargetTags : NoTags, SourceTags ? *SourceTags : NoTags, ContextTags ? *ContextTags : NoTags, 1, true);
        }
        break;
    }
    case ESender::WaveComplete:
        Send(EEvent::GetWaveComplete(), Object(Registers.Rsi), 1, true);
        break;
    case ESender::DistanceTraveled:
        Send(EEvent::GetDistanceTraveled(), Object(Registers.Rdi), TraveledSinceLastEvent(reinterpret_cast<APawn*>(Registers.Rdi), Site.Member));
        break;
    case ESender::VehicleTricks:
    {
        float AirTime = 0.f;
        FMemory::Memcpy(&AirTime, &Registers.Xmm6, sizeof(AirTime));
        Send(EEvent::GetEarnVehicleTrickPoints(), Object(Registers.Rdi), static_cast<int32_t>(Registers.R14));
        Send(EEvent::GetVehicleAirTime(), Object(Registers.Rdi), static_cast<int32_t>(AirTime));
        break;
    }
    case ESender::KillContribution:
        // The entry of the contributors' array the loop is at (mov rdx, [r12]; add rdx, 8; add rdx, r14).
        QuestManager = QuestManagerOf(Registers.Rsi);
        SourceTags = reinterpret_cast<const FGameplayTagContainer*>(*reinterpret_cast<uint8_t**>(Registers.R12) + Registers.R14 + 8);
        Send(EEvent::GetKillContribution(), Object(Registers.Rdi));
        break;
    case ESender::Kill:
        QuestManager = QuestManagerOf(*reinterpret_cast<DWORD64*>(AddressOf(Site.Object, Registers)));
        Send(EEvent::GetKill(), Object(Registers.Rdi));
        break;
    case ESender::ScoreTeamEvent:
        // With the game mode's own context tags.
    {
        const DWORD64 Controller = Site.ControllerRegister >= 0 ? (&Registers.Rax)[Site.ControllerRegister] : Registers.Rdi;
        if ((QuestManager = QuestManagerOf(Controller)) != nullptr)
        {
            UWorld* const World = Object(Controller)->GetWorld();
            AFortGameMode* const GameMode = World ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
            const FGameplayTagContainer* const GameContextTags = GameMode ? &static_cast<const FGameplayTagContainer&>(GameMode->GameContextTags) : nullptr;
            SendInlinedStatEvent(QuestManager, Site.Sender, static_cast<uint8_t>(FlagOr(Registers.Rbx)), Object(Registers.R12), TargetTags, SourceTags, GameContextTags);
        }
        break;
    }
    case ESender::ScoreBuildingEvent:
        QuestManager = QuestManagerOf(Registers.Rdi);
        Send(static_cast<uint8_t>(FlagOr(Registers.R15)), TargetOr(Registers.R14));
        break;
    default:
        break;
    }
}

static const Finder::FInlinedStatEventSite* InlinedSiteBefore(const void* ReturnAddress)
{
    for (const Finder::FInlinedStatEventSite& Site : Finder::InlinedStatEventSites())
    {
        if (Site.Site + 5 == ReturnAddress)
        {
            return &Site;
        }
    }
    return nullptr;
}

// In place of the free of the first tag container.
static void InlinedStatEventCall()
{
    const Finder::FInlinedStatEventSite* const Site = InlinedSiteBefore(_ReturnAddress());
    CONTEXT Registers;
    if (!Site || !Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        UE_LOG(LogFortQuest, Error, TEXT("Stat event sender %d: its registers can't be read, the event is lost"), Site ? static_cast<int32_t>(Site->Sender) : -1);
        return;
    }
    SendInlinedStatEvents(*Site, Registers, nullptr);
    FMemory::Free(*reinterpret_cast<void**>(AddressOf(Site->Freed, Registers)));
}

// In place of the first tag container's destructor (16.30 on).
static void DestroyTagsCall(FGameplayTagContainer* This)
{
    const Finder::FInlinedStatEventSite* const Site = InlinedSiteBefore(_ReturnAddress());
    CONTEXT Registers;
    if (Site && Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        SendInlinedStatEvents(*Site, Registers, nullptr);
    }
    DestroyTagsOG(This);
}

static void GetSourceAndContextTagsCall(UFortQuestManager* This, FGameplayTagContainer& SourceTags, FGameplayTagContainer& ContextTags)
{
    GetSourceAndContextTagsOG(This, SourceTags, ContextTags);
    GatheringQuestManagers.Add(&SourceTags, This);
    // WaveComplete's containers go once, after the last player: its send was right after each gathering.
    const Finder::FInlinedStatEventSite* const Site = InlinedSiteBefore(_ReturnAddress());
    CONTEXT Registers;
    if (Site && Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        SendInlinedStatEvents(*Site, Registers, nullptr);
    }
}

// ServerAttemptInteract_Implementation's last addition to the target's tags, before its send.
static void* AppendInteractTagsCall(void* This, FGameplayTagContainer& TargetTags)
{
    void* const Result = AppendInteractTagsOG(This, TargetTags);
    const Finder::FInlinedStatEventSite* const Site = InlinedSiteBefore(_ReturnAddress());
    CONTEXT Registers;
    if (Site && Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        SendInlinedStatEvents(*Site, Registers, &TargetTags);
    }
    return Result;
}

static void HookInlinedStatEvents()
{
    for (const Finder::FInlinedStatEventSite& Site : Finder::InlinedStatEventSites())
    {
        const auto CalledBy = [](uint8_t* Call) { return reinterpret_cast<void*>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5)); };
        if (Site.Gather)
        {
            GetSourceAndContextTagsOG = GetSourceAndContextTagsOG ? GetSourceAndContextTagsOG : reinterpret_cast<decltype(GetSourceAndContextTagsOG)>(CalledBy(Site.Gather));
            Hooks::RedirectCall(L"UFortQuestManager::GetSourceAndContextTags (a stat event's)", Site.Gather, reinterpret_cast<void*>(&GetSourceAndContextTagsCall));
        }
        if (Site.Resume)
        {
            static constexpr uint8_t NoArguments[1] = {};
            Hooks::InsertCall(L"UFortQuestManager::SendStatEventWithTags (inlined away)", Site.Site, NoArguments, 0, reinterpret_cast<void*>(&InlinedStatEventCall), Site.Resume);
        }
        else if (Site.Freed.bFound)
        {
            DestroyTagsOG = reinterpret_cast<decltype(DestroyTagsOG)>(CalledBy(Site.Site));
            Hooks::RedirectCall(L"UFortQuestManager::SendStatEventWithTags (inlined away, a destructor)", Site.Site, reinterpret_cast<void*>(&DestroyTagsCall));
        }
        else if (Site.Site != Site.Gather)
        {
            AppendInteractTagsOG = reinterpret_cast<decltype(AppendInteractTagsOG)>(CalledBy(Site.Site));
            Hooks::RedirectCall(L"UFortQuestManager::SendStatEventWithTags (inlined away, Interact)", Site.Site, reinterpret_cast<void*>(&AppendInteractTagsCall));
        }
    }
}
#endif

void UFortQuestManager::Hook()
{
#if WITH_SERVER_CODE
    // Battle Royale's challenge progress is saved here (SendStatEventWithTagsHK); Save the World's only needs the stat
    // events of builds that strip them.
    const bool bBattleRoyale = Configuration::Get().IsBattleRoyale();
    if (!Finder::ResolveQuestStatEvents())
    {
        return;
    }
    if (bBattleRoyale)
    {
        Finder::ResolvePlayerStateWeakSpotCount();
        Finder::ResolvePlayerStateKillStreak();
        Finder::ResolvePlayerStateLastKillDistance();
        Finder::ResolveQuestXPEventTable();
    }
    if (!Natives::UFortQuestManager_bStatEventsStripped)
    {
        if (bBattleRoyale)
        {
            Hooks::Detour(L"UFortQuestManager::SendStatEventWithTags", reinterpret_cast<void*>(Natives::UFortQuestManager_SendStatEventWithTags), &SendStatEventWithTagsHK, &SendStatEventWithTagsOG);
        }
        return;
    }

    // 1.10 strips SendStatEventWithTags and SaveStatEvents: the senders' calls in its place come to Core's, and
    // SendCustomStatEvent, which stops after validating the stat, is Core's.
    SendStatEventWithTagsOG = &SendStatEventWithTagsCore;
    bTraceQuestDamage = bBattleRoyale && Configuration::Get().bTraceQuestDamage;
    if (bTraceQuestDamage)
    {
        Log::Info(L"Quest Damage: tracing received Damage events and objective matches");
    }
    for (uint8_t* Call : Finder::StrippedQuestStatEventCalls())
    {
        Hooks::RedirectCall(L"UFortQuestManager::SendStatEventWithTags (stripped)", Call, reinterpret_cast<void*>(&SendStatEventCall));
    }
    for (uint8_t* Call : Finder::StrippedQuestTeamStatEventCalls())
    {
        Hooks::RedirectCall(L"UFortQuestManager::SendTeamStatEvent (stripped)", Call, reinterpret_cast<void*>(&SendTeamStatEvent));
    }
    HookInlinedStatEvents();
    // 16.00 (CL-15685441): only the exec (0x4E80C48, no other UFunction's) calls it (0x4A1E4E4), without the Count and
    // bForceFlush its stripped body ignores: r8 and r9 hold whatever the parameters' steps left there.
    UFunction* const Custom = Finder::HasColdPieces() ? FindStaticFunction_SendCustomStatEvent() : nullptr;
    if (Custom)
    {
        Custom->SetNativeFunc(&execSendCustomStatEvent);
        Log::Info(L"Hook UFortQuestManager::SendCustomStatEvent: native (the build's isn't given the count)");
    }
    else
    {
        Hooks::Detour(L"UFortQuestManager::SendCustomStatEvent (stripped)", reinterpret_cast<void*>(Natives::UFortQuestManager_SendCustomStatEvent), &SendCustomStatEventHK, nullptr);
    }
    // 12.60 on: SendCustomStatEventDirect can send only through the SendStatEventWithTags stripped here, so its UFunction
    // gets Core's native (its exec reads all four parameters and calls the gutted body, no other function shares it).
    if (UFunction* Direct = FindStaticFunction_SendCustomStatEventDirect())
    {
        Direct->SetNativeFunc(&execSendCustomStatEventDirect);
        Log::Info(L"Hook UFortQuestManager::SendCustomStatEventDirect: native (the build's sends nothing)");
    }

    // 7.10 on: SendComplexCustomStatEvent's native gathers the event's tags and sends nothing (its send went with
    // SendStatEventWithTags). The native is Core's, with 7.30's QuestActive and QuestCompleted where the UFunction has
    // them. Its execs call it (7.20 has both execSendComplexCustomStatEvent, 0x1795C60, and 7.10's misspelt
    // execSendComplexCustomStatEven, 0x1795A40), and so does C++:
    // AFortPlayerControllerAthena::ServerThankBusDriver_Implementation (7.10 0xC861E0, 7.20 0xD62E40) sends
    // Gameplay.Action.Player.ThankBusDriver through it, which 14 Days of Fortnite's thank_location_bus_driver counts (#703).
    UFunction* ComplexCustom = FindStaticFunction_SendComplexCustomStatEvent();
    if (!ComplexCustom)
    {
        ComplexCustom = FindStaticFunction_SendComplexCustomStatEven();
    }
    if (ComplexCustom)
    {
        uint8_t* Native = Finder::StrippedComplexCustomStatEvent(ComplexCustom);
        const bool bWithResults = ComplexCustom->FindPropertyByName(FName(L"QuestActive", FNAME_Find)) && ComplexCustom->FindPropertyByName(FName(L"QuestCompleted", FNAME_Find));
        if (!Native)
        {
            Log::Error(L"Finder: UFortQuestManager::SendComplexCustomStatEvent's native not found, so the challenges' ComplexCustom events move nothing");
        }
        else
        {
            const bool bTagsOnly = bWithResults && Finder::HasColdPieces();
            Hooks::Detour(L"UFortQuestManager::SendComplexCustomStatEvent (stripped send)", Native,
                bTagsOnly ? reinterpret_cast<void*>(&SendComplexCustomStatEventTagsHK) : bWithResults ? reinterpret_cast<void*>(&SendComplexCustomStatEventWithResultsHK) : reinterpret_cast<void*>(&SendComplexCustomStatEventHK), nullptr);
            if (bTagsOnly)
            {
                ComplexCustom->SetNativeFunc(&execSendComplexCustomStatEvent);
                Log::Info(L"Hook UFortQuestManager::SendComplexCustomStatEvent: native (its callers pass only the tags in this build)");
            }
        }
    }
#endif
}

// Builds that strip the stat events: the calls the game makes in place of SendStatEventWithTags (the typed wrapper's
// arguments), and SendCustomStatEvent, which validates the stat and then sends nothing.
static void SendStatEventCall(UFortQuestManager* This, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush)
{
#if WITH_SERVER_CODE
    // The typed wrapper (1.9.1 0x8CBE10): no custom stat.
    const FDataTableRowHandle* NoCustomStat = nullptr;
    SendStatEventWithTagsHK(This, NoCustomStat, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
#endif
}

// 6.00 (CL-4395664) adds EFortQuestObjectiveStatEvent::TeamInteract. AFortPlayerController::ServerAttemptInteract_
// Implementation (0x1223EF0) sends the instigator's Interact to their quest manager (0x1224327) and then TeamInteract
// through a static sender for their team (0x1224354), with the same target, the target's tags and the instigator's
// source and context tags, count 1, flushed. 5.41's (0x11D36D0) sends only the Interact. The sender is stripped to the
// shared empty function, so the binary keeps no name for it (this one is Core's). The game mode's own team sender, which
// the build keeps (0xE88B30, its per-member typed call at 0xE88D20), shows the flow: the instigator's team (the team
// info of the team they are on), each member that is a player controller, the instigator included, and that member's
// current sub game quest manager (GetQuestManager(ESubGame::Invalid), [vtable+0x1948] with dl 2).
void UFortQuestManager::SendTeamStatEvent(uint8_t Type, AFortPlayerController* PlayerController, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush)
{
#if WITH_SERVER_CODE
    AFortPlayerState* PlayerState = PlayerController ? Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    AFortTeamInfo* Team = PlayerState ? static_cast<AFortTeamInfo*>(PlayerState->PlayerTeam) : nullptr;
    if (!Team || !AFortTeamInfo::HasTeamMembers())
    {
        return;
    }
    const bool bBattleRoyale = Configuration::Get().IsBattleRoyale();
    const TArray<AController*>& Members = Team->TeamMembers;
    for (int32_t Index = 0; Index < Members.Num(); ++Index)
    {
        AFortPlayerController* Member = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Members[Index]));
        UFortRegisteredPlayerInfo* PlayerInfo = Member ? static_cast<UFortRegisteredPlayerInfo*>(Member->MyPlayerInfo) : nullptr;
        UFortQuestManager* QuestManager = !PlayerInfo ? nullptr : bBattleRoyale ? PlayerInfo->GetAthenaQuestManager() : PlayerInfo->GetCampaignQuestManager();
        if (QuestManager)
        {
            SendStatEventCall(QuestManager, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
        }
    }
#endif
}

static void SendCustomStatEventHK(UFortQuestManager* This, const void* ObjectiveStat, int32_t Count, bool bForceFlush)
{
#if WITH_SERVER_CODE
    // 1.9.1 0x8CA3E0: the stat must be a Custom row; it goes to SendStatEventWithTags without a target or tags.
    const FDataTableRowHandle* Handle = static_cast<const FDataTableRowHandle*>(ObjectiveStat);
    const FFortQuestObjectiveStatTableRow* Row = Handle && This ? StatRowOf(*Handle, *This->GetName()) : nullptr;
    if (!Row || static_cast<uint8_t>(Row->Type) != EFortQuestObjectiveStatEvent::GetCustom())
    {
        UE_LOG(LogFortQuest, Warning, TEXT("SendCustomStatEvent: Called with invalid or non custom stat %s!"), Handle ? *static_cast<FName>(Handle->RowName).ToString() : L"None");
        return;
    }
    const FGameplayTagContainer NoTags;
    SendStatEventWithTagsHK(This, Handle, EFortQuestObjectiveStatEvent::GetCustom(), nullptr, NoTags, NoTags, NoTags, Count, bForceFlush);
#endif
}

// 12.60 +0x244F9C0 (exec +0x2ABA7B0): puts QuestItem in a one-element array, the quests SendStatEventWithTags updates, and
// frees it; the send went with SendStatEventWithTags. 21.40's PDB has no such name, so Core's follows SendCustomStatEvent:
// a Custom event without a target or tags, which only QuestItem's objective ObjectiveBackendName listens to.
void UFortQuestManager::SendCustomStatEventDirect(FName ObjectiveBackendName, UFortQuestItem* QuestItem, int32_t Count, bool bForceFlush)
{
#if WITH_SERVER_CODE
    if (!QuestItem || ObjectiveBackendName.IsNone())
    {
        return;
    }
    const FGameplayTagContainer NoTags;
    DirectStatQuest = QuestItem;
    DirectStatObjective = ObjectiveBackendName;
    SendStatEventWithTagsHK(this, nullptr, EFortQuestObjectiveStatEvent::GetCustom(), nullptr, NoTags, NoTags, NoTags, Count, bForceFlush);
    DirectStatQuest = nullptr;
    DirectStatObjective = FName();
#else
    (void)ObjectiveBackendName; (void)QuestItem; (void)Count; (void)bForceFlush;
#endif
}

DEFINE_FUNCTION(UFortQuestManager::execSendComplexCustomStatEvent)
{
    P_GET_OBJECT(UObject, Z_Param_TargetObject);
    P_GET_STRUCT(FGameplayTagContainer, Z_Param_AdditionalSourceTags);
    P_GET_STRUCT(FGameplayTagContainer, Z_Param_TargetTags);
    P_GET_UBOOL_REF(Z_Param_Out_QuestActive);
    P_GET_UBOOL_REF(Z_Param_Out_QuestCompleted);
    P_GET_PROPERTY(UIntProperty, Z_Param_Count);
    P_FINISH;
    P_NATIVE_BEGIN;
    UFortQuestManager* const This = static_cast<UFortQuestManager*>(Context);
#if WITH_SERVER_CODE
    NoteZipliningStatEvent(This, Z_Param_AdditionalSourceTags);
#endif
    This->SendComplexCustomStatEvent(Z_Param_TargetObject, Z_Param_AdditionalSourceTags, Z_Param_TargetTags, Z_Param_Out_QuestActive, Z_Param_Out_QuestCompleted, Z_Param_Count);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortQuestManager::execSendCustomStatEvent)
{
    // An FDataTableRowHandle, whose reflected members don't give it a size here: 0x10 bytes on 16.00.
    alignas(void*) uint8_t Z_Param_ObjectiveStat[0x10]{};
    P_STACK.StepCompiledIn<UStructProperty>(&Z_Param_ObjectiveStat);
    P_GET_PROPERTY(UIntProperty, Z_Param_Count);
    P_GET_UBOOL(Z_Param_bForceFlush);
    P_FINISH;
    P_NATIVE_BEGIN;
    SendCustomStatEventHK(static_cast<UFortQuestManager*>(Context), &Z_Param_ObjectiveStat, Z_Param_Count, Z_Param_bForceFlush);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortQuestManager::execSendCustomStatEventDirect)
{
    P_GET_PROPERTY(UNameProperty, Z_Param_ObjectiveBackendName);
    P_GET_OBJECT(UFortQuestItem, Z_Param_QuestItem);
    P_GET_PROPERTY(UIntProperty, Z_Param_Count);
    P_GET_UBOOL(Z_Param_bForceFlush);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortQuestManager*>(Context)->SendCustomStatEventDirect(Z_Param_ObjectiveBackendName, Z_Param_QuestItem, Z_Param_Count, Z_Param_bForceFlush);
    P_NATIVE_END;
}

#if WITH_SERVER_CODE
// Battle Royale: what an event's progress does next for its quest manager (SendStatEventWithTagsHK says why): held for the
// end of the match, saved at once, or saved within SaveDelay.
static void SaveProgressAfterStatEvent(UFortQuestManager* This, AFortGameModeAthena* GameMode, uint8_t Type, UObject* TargetObject, bool bFlush)
{
    const AFortPlayerControllerAthena* PlayerController = reinterpret_cast<AFortPlayerControllerAthena*>(PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(This->GetOuter())));
    const bool bPawnDamageDone = !bInTimedDamageFlush && Type == EFortQuestObjectiveStatEvent::GetDamage() && TargetObject && PlayerController
        && TargetObject == reinterpret_cast<UObject*>(PlayerController->GetPawn());
    const TArray<AFortPlayerControllerAthena*>& Alive = GameMode->AlivePlayers;
    bool bInMatch = false;
    for (int32_t Index = 0; Index < Alive.Num() && !bInMatch; ++Index)
    {
        bInMatch = Alive[Index] == PlayerController;
    }
    // 11.00+: held while the player is in the match, then saved after the end-of-match ClientQuestsUpdated
    // (UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress). Only leaving AlivePlayers ends the hold here, not
    // bPawnDamageDone: 11.00+ have no native flush of the pawn's recorded damage at its death (gone from 10.30), so a Damage
    // event about the player's own pawn is Core's HandlePawnDidDamage for a hit on themselves, mid-match. One flushed a
    // living winner's hold at 21:34:39 (#1128, 12.30: mid-match UpdateQuests resumed, the end-of-match list stayed empty).
    // The death itself ends it from OnPawnDied.
    // Not held in Creative (bEnableCreativeMode, Battle Lab too): its match only ends by leaving, whose pawn death OnPawnDied
    // takes for a respawning one, and it has no end-of-match screen. The leave's AthenaRank event is flushed. Nor in Party
    // Royale, for the same reasons: only its places' discovery gets here, saved at once as it completes its objective.
    UFortPlayerControllerAthenaXPComponent* XPComponent = PlayerController && UFortPlayerControllerAthenaXPComponent::HoldsMatchQuestProgress()
        && !AFortPlayerControllerAthena::IsCreativeMatch(GameMode) && !IsSocialMatch(GameMode)
        ? static_cast<UFortPlayerControllerAthenaXPComponent*>(const_cast<AFortPlayerControllerAthena*>(PlayerController)->XPComponent) : nullptr;
    if (XPComponent && !MatchQuestUpdatesOf(This, reinterpret_cast<UObject*>(GameMode)).bQuestsReported)
    {
        if (!bInMatch)
        {
            XPComponent->SendEndOfMatchQuests(This);
        }
        return;
    }
    if (bFlush || bLastEventFlushed || !bInMatch || bPawnDamageDone)
    {
        SaveProgress(This);
        return;
    }
    SaveWhenDue(GameMode->GetWorld(), This);
}

// 8.00's Party Assist: a squad member's event also goes to the quest each other member pinned, as their own event would,
// for that member's quest manager and profile. Epic's sender went with SendStatEventWithTags (stripped since 1.10), so
// which squad members it asked isn't in any build: Core asks the ones the sender's own PartyAssistedMemberData lists,
// the data the sender's client is shown and IsQuestObjectivePartyAssisted answers from.
static void SendStatEventToPartyAssistedQuests(UFortQuestManager* This, AFortGameModeAthena* GameMode, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags,
    const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush)
{
    // Core's: the events every squad member gets for themselves stay their own, or a pinned quest would count one
    // elimination, placement or minute once per member: the team senders' (SendTeamStatEvent and the game mode's), and
    // the match's (each player's own rank, win, outlived players, storm phase and time).
    static const TArray<uint8_t> OwnEvents = []
    {
        TArray<uint8_t> Types;
        for (const wchar_t* Name : { L"TeamKill", L"SquadDamage", L"TeamInteract", L"Win", L"AthenaRank", L"AthenaOutlive", L"PlacementUpdate", L"StormPhase", L"TimeElapsed" })
        {
            Types.Add(EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(Name));
        }
        return Types;
    }();
    if (OwnEvents.Contains(Type))
    {
        return;
    }
    AFortPlayerController* const PlayerController = PlayerControllerOf(Cast<UFortRegisteredPlayerInfo>(This->GetOuter()));
    // The quests are taken first: an assisted quest's update writes PartyAssistedMemberData entries.
    for (const TPair<UFortQuestManager*, UFortQuestItem*>& Pair : PartyAssistedQuestsOf(This))
    {
        bLastEventFlushed = false;
        SendStatEventToQuests(Pair.Key, CustomStatName, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush, Pair.Value, PlayerController);
        SaveProgressAfterStatEvent(Pair.Key, GameMode, Type, TargetObject, bFlush);
    }
}
#endif

static void SendStatEventWithTagsHK(UFortQuestManager* This, const void* CustomStatName, uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags, const FGameplayTagContainer& ContextTags, int32_t Count, bool bFlush)
{
#if WITH_SERVER_CODE
    // Battle Royale's challenges (1.8), Core-Backend #92: a chest search (ServerAttemptInteract, 0x845020: an Interact
    // event with a flush) never reached the athena profile, for two reasons.
    // First, the event's context is the game mode's GameContextTags, which nothing fills in Battle Royale, and the
    // objectives ask for the playlist there (AFortGameModeAthena::AddPlaylistContextTag): the game mode gets it, and so
    // does the event, whose tags were copied from it before. From 4.4 the game mode also holds the playlist's own
    // context tags, which the game state passes it once the playlist has loaded (SetPlaylistContextTags: 6.20's
    // Athena.Playlist.Deimos.Solo for the Fortnitemares Challenges).
    UFortRegisteredPlayerInfo* PlayerInfo = Cast<UFortRegisteredPlayerInfo>(This ? This->GetOuter() : nullptr);
    AFortGameModeAthena* GameMode = PlayerInfo && PlayerInfo->GetAthenaQuestManager() == This ? AFortGameModeAthena::GetCurrent(GWorld) : nullptr;
    if (!GameMode)
    {
        TraceQuestDamage(This, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, L"forwarded outside the Athena quest path");
        SendStatEventWithTagsOG(This, CustomStatName, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
        return;
    }
    // Both issue captures deliver Collect here during warmup. Enable the native listener log before
    // filtering warmup events: a later Damage rejected by the native listener never reaches this sender.
    if (bTraceQuestDamage && UFortQuestManager::HasDoQuestStateLogging() && !This->bDoQuestStateLogging)
    {
        if (UFunction* Enable = UFortQuestManager::FindStaticFunction_EnableQuestStateLogging())
        {
            This->ProcessEvent(Enable, nullptr);
            if (This->bDoQuestStateLogging)
            {
                UE_LOG(LogFortQuest, Log, TEXT("Quest Damage: %s enabled the game's SendStatEvent(Check) log"), *This->GetName());
            }
        }
    }
    // A Battle Royale player bot's elimination carries the bot's tags as a player's would (its class for "Eliminate
    // players", the killer's weapon for "... with a shotgun").
    const bool bKillEvent = Type == EFortQuestObjectiveStatEvent::GetKill() || Type == EFortQuestObjectiveStatEvent::GetKillContribution()
        || Type == EFortQuestObjectiveStatEvent::GetTeamKill();
    const bool bBotKillEvent = bKillEvent && FCoreAthenaBotManager::IsBotPawn(TargetObject);
    FGameplayTagContainer EventTargetTags = TargetTags;
    FGameplayTagContainer EventSourceTags = SourceTags;
    if (bBotKillEvent)
    {
        FCoreAthenaBotManager::NoteNativeKillEvent(TargetObject, Type);
        FCoreAthenaBotManager::AddKillEventTags(TargetObject, reinterpret_cast<AController*>(PlayerControllerOf(PlayerInfo)), EventTargetTags, EventSourceTags);
    }
    NoteEliminator(PlayerControllerOf(PlayerInfo), Type, TargetObject, EventTargetTags);
    if (Type == EFortQuestObjectiveStatEvent::GetKill())
    {
        AppendRiddenCreatureTags(PlayerControllerOf(PlayerInfo), EventSourceTags);
        AppendDeadshotTag(PlayerControllerOf(PlayerInfo), EventSourceTags);
        // Score Royale's points for a boss, a guard or a Loot Shark (15.10's AFortAthenaMutator_Score::OnAIPawnKilled, which
        // nothing calls any more). Best guess at the place: the game mode's Killed, which sends this event once a death.
        AFortAthenaMutator_Score::NotifyAIPawnKilled(Cast<APawn>(TargetObject), reinterpret_cast<AController*>(PlayerControllerOf(PlayerInfo)));
    }
    else if (Type == EFortQuestObjectiveStatEvent::GetKillContribution())
    {
        AppendAssistTags(PlayerControllerOf(PlayerInfo), TargetObject, EventSourceTags);
    }
    if (NeedsLocationTags(Type))
    {
        AppendLocationTags(This, EventSourceTags);
    }
    else if (SendsDestroyToTeam(Type))
    {
        AppendDestroyLocationTags(This, TargetObject, EventSourceTags);
    }
    // Core's choice: before the checks below, which are about quest progress. A pet's response moves none.
    if (Type != EFortQuestObjectiveStatEvent::GetCustom())
    {
        UpdatePetResponses(PlayerControllerOf(PlayerInfo), Type, TargetObject, EventTargetTags, EventSourceTags, ContextTags);
    }
    // Playground (bIgnoreDefaultQuests): the match advances no challenge, so nothing reaches the profile (CoreV2 #344).
    // Creative (Playlist_PlaygroundV2) sets it too, yet has challenges of its own (#676): 7.10's
    // AFortGameStateAthena::GetAthenaPlaylistContextTags (0xC6A870) gives an ignoring playlist its GameplayTagContainer
    // (Athena.Creative) and removes the four team size tags (0xF36970's +0x1028, +0x1030, +0x1038, +0x1050), so the
    // battle pass's Athena.Playlist objectives don't match there while complete_athena_creative_mode and
    // use_tool_creative_mode (context Athena.Creative) do. Creative's events go through with those tags alone.
    // Party Royale (GameType Social) sets it as well, yet its places' discovery is kept in the profile as the main island's
    // is: Apollo_Papaya_Locations' volumes name Quest_S11_Discover_Landmarks' visit_papaya_* objectives (VisitDiscoverPOI,
    // context Athena.Playlist, the parent of its Athena.Playlist.Papaya). Without the event every place was new again in
    // the next match (CoreV2 #1220). No other objective of 12.50 to 14.00 matches a discovery there.
    const bool bIgnoresDefaultQuests = IgnoresDefaultQuests(GameMode);
    const bool bSocialDiscovery = bIgnoresDefaultQuests && Type == EFortQuestObjectiveStatEvent::GetVisitDiscoverPOI() && IsSocialMatch(GameMode);
    // A challenge that asks for Party Royale itself counts there too: 15.00's Quest_Repeatable_BriteBomber_CompleteATVRace, a Quick Challenge
    // (ComplexCustom from BP_RaceTrack, context Athena.Playlist.Papaya). Best guess: Epic's test of the flag is in the stripped
    // SendStatEventWithTags. Only with the tag conditions of 13.00 on.
    const bool bSocialMatchEvent = bIgnoresDefaultQuests && !bSocialDiscovery && Type != EFortQuestObjectiveStatEvent::GetCustom() && FFortMcpQuestObjectiveInfo::HasInlineObjectiveStats()
        && FFortQuestObjectiveStat::HasTagConditions() && IsSocialMatch(GameMode);
    if (bIgnoresDefaultQuests && !bSocialDiscovery && !bSocialMatchEvent && !AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        TraceQuestDamage(This, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, L"ignored by playlist");
        static bool bLoggedIgnored = false;
        if (!bLoggedIgnored)
        {
            bLoggedIgnored = true;
            UE_LOG(LogFortQuest, Log, TEXT("Battle Royale: the match's playlist ignores the default quests (bIgnoreDefaultQuests), its stat events advance no challenge"));
        }
        return;
    }
    // A Battle Royale player bot's elimination counts for quests only when the admin panel says so (CoreV2 #233), and
    // never on the warmup island (the bot comes back there, as players do).
    if (bBotKillEvent && (FCoreAthenaBotManager::IsWarmup() || !FCoreAthenaBotManager::ShouldCountQuestEvent(TargetObject)))
    {
        return;
    }
    // The warmup island moves no challenge (CanMakeQuestProgression, #475): a weapon picked up, a chest opened or a player
    // eliminated there before the aircraft goes nowhere, not to the profile and not to the client's quest display.
    // Custom events are exempt (#700): they name their stat row (SendCustomStatEvent), sent by the Blueprint that owns
    // the challenge, which decides itself when it counts. 7.10's B_Toy_Snowball_Base checks the quest (Athena_CheckQuestAndObjectiveCompletion)
    // and Creative (Athena_CheckCreativeMode) but no game phase, sends hit_player_with_snowball through
    // AthenaQuestFunctionLibrary's Athena_GiveQuestUpdateToPlayers and plays its quest success sound and glow; the
    // 14 Days of Fortnite snowball hit counted on the spawn island in the live game.
    // So are SendComplexCustomStatEvent's (#1127): 9.30's B_Toy_WaterBalloon, on a server hit, checks Creative and
    // Quest_BR_FDS_HitPlayer_Waterballoon (fds_hitplayer_athena_waterballoon) but no game phase and sends Athena.Quests.FDS.
    // WaterBalloonHit through it; a 9.30 stream on Epic's servers shows the toy's hit moving that challenge to 1/3 during
    // "Waiting for players".
    const bool bBlueprintStatEvent = Type == EFortQuestObjectiveStatEvent::GetCustom()
        || (bSendingComplexCustomStatEvent && Type == EFortQuestObjectiveStatEvent::GetComplexCustom());
    // Party Royale has no warmup island, and a place's discovery is sent once a match.
    if (!bBlueprintStatEvent && !bSocialDiscovery && !bSocialMatchEvent && !This->CanMakeQuestProgression())
    {
        TraceQuestDamage(This, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, L"ignored during warmup");
        static FWeakObjectPtr LoggedFor;
        if (!(LoggedFor == FWeakObjectPtr(GameMode)))
        {
            LoggedFor = FWeakObjectPtr(GameMode);
            UE_LOG(LogFortQuest, Log, TEXT("Battle Royale: the match is in its warmup, its stat events advance no challenge until the aircraft (first: %s for %s)"),
                *EFortQuestObjectiveStatEvent{ Type }.ToString(), *This->GetName());
        }
        return;
    }
    FGameplayTagContainer EventContextTags = ContextTags;
    if (!bIgnoresDefaultQuests)
    {
        GameMode->AddPlaylistContextTag(static_cast<FGameplayTagContainer&>(GameMode->GameContextTags));
        GameMode->AddPlaylistContextTag(EventContextTags);
    }
    bLastEventFlushed = false;
    bSendingSocialMatchEvent = bSocialMatchEvent;
    SendStatEventWithTagsOG(This, CustomStatName, Type, TargetObject, EventTargetTags, EventSourceTags, EventContextTags, Count, bFlush);

    // Second, SendStatEventWithTags (0x890730) adds what the event advanced to the quest manager's pending progress
    // (+0x128) and, when the event asked for a flush or completed an objective, saves it, but not for an
    // AFortPlayerControllerAthena (0x891500-0x891565). Nothing else saves it: its flush (0x88E060) has no other caller,
    // and UFortMcpProfileAthena::EndBattleRoyaleGame, which takes the same progress as Advance, has no caller left (its
    // FName, 0x662E1A0, is only made). Epic's servers took Battle Royale's challenges from its stats instead. The
    // athena quest manager's progress is saved here, at once when the event asked for it, as Save the World's is, and
    // within a few seconds otherwise, so bursts (every other player's death is an AthenaOutlive event, 0x599DA0,
    // unflushed) make one UpdateQuests.
    // Saved at once as well: an event that completed an objective, which SendStatEventWithTags flushes (1.9.1 0x8CAC40,
    // Core's on the builds that strip it), and every event of a player who is out of the match (no longer among the game
    // mode's AlivePlayers). The match is over for them, as it was for everyone when Epic's servers saved, and their
    // client goes back to the lobby within seconds, taking the quest manager with it before a delayed save comes round:
    // the Damage events sent at a player's death (DamageDone.Total for "Deal damage to opponents", the weapon ones) and
    // what completed in the last seconds never reached the profile (#274).
    // And the damage the player's pawn did, which the game sends only as the pawn's life ends (#420): the pawn adds up
    // what it deals by tag grouping (AFortPawn::RecordDamage, 6.02 0x11B5A90: DamageDone.Total, DamageDone.Player for a
    // player pawn hit, the weapon's groupings), and the controller's flush of it (0x1203940) sends one Damage event per
    // entry, about the controller's pawn, from AFortGameModeZone::Killed (0xE57EA3) and PawnPendingDestroy
    // (0x11FE48E). Whether the player has left AlivePlayers by then or not, that pawn's match is over.
    // 6.20's Fortnitemares "Damage Cube Fragments" (damage_athena_deimos_monsterspawner, source DamageDone.Deimos.Spawner)
    // has no grouping to come from: RecordDamage (6.20 0x1238690) makes only the five DamageDone groupings (Total,
    // Player, AI, PlayerWithDiamond, Building) and the target and weapon tags UFortGameData allows, no code or data of the
    // build names DamageDone.Deimos.Spawner, and a building's damage reaches RecordDamage only when a player placed the
    // building (0xD1D4B6), which a Cube Fragment (BP_DeimosRift) isn't. Epic's 6.21 (CL-4526925) records a building
    // with the native tag Deimos.Spawner too (0xD27D74), lets Deimos.Spawner through DamageDoneTargetQuest_AllowedTags,
    // and asks for Deimos.Spawner and Gameplay.Damage in the row.
    SaveProgressAfterStatEvent(This, GameMode, Type, TargetObject, bFlush);
    SendStatEventToPartyAssistedQuests(This, GameMode, CustomStatName, Type, TargetObject, EventTargetTags, EventSourceTags, EventContextTags, Count, bFlush);
    bSendingSocialMatchEvent = false;
#else
    SendStatEventWithTagsOG(This, CustomStatName, Type, TargetObject, TargetTags, SourceTags, ContextTags, Count, bFlush);
#endif
}

// 1.8-8.20: TMap<ESubGame, UFortQuestManager*>. 8.30+: UFortQuestManager* QuestManagers[2] indexed by ESubGame (8.40
// 0x40BC000 creates QuestManagers[SubGame] at +0x118, the profile load passes Athena as 1). Read as a map, 8.30's and
// 8.40's array gave no Athena quest manager, so SendStatEventWithTagsHK took Battle Royale's quest manager for another
// sub game's: no warmup gate (#625) and no save to the athena profile (#627). d767f914 read the array but asked
// Member_QuestManagers first, which is declared with the TMap's size (0x50) and so never resolved against the array
// property (ElementSize 8): the manager was still not found (#433, 8.51). The array is read from its property alone.
UFortQuestManager* UFortRegisteredPlayerInfo::FindQuestManager(uint8_t SubGame)
{
    static const UProperty* Property = nullptr;
    if (!Property)
    {
        Property = StaticClass()->FindPropertyByName(FName(L"QuestManagers", FNAME_Find));
        if (!Property)
        {
            return nullptr;
        }
    }
    if (Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMapProperty))
    {
        return Member_QuestManagers.IsAvailable() ? Reflection::AccessMember<FQuestManagers>(this, Member_QuestManagers).FindRef(SubGame) : nullptr;
    }
    return SubGame < Property->ArrayDim ? *Property->ContainerPtrToValuePtr<UFortQuestManager*>(this, SubGame) : nullptr;
}

// Stripped in every build (21.40 0x14A023AB0). KickedFromSessionReason isn't reflected, so its offset is NotifyLogout's.
void UFortRegisteredPlayerInfo::MarkKicked(EFortKickReason Reason)
{
#if WITH_SERVER_CODE
    if (Natives::UFortRegisteredPlayerInfo_KickedFromSessionReasonOffset > 0)
    {
        *reinterpret_cast<EFortKickReason*>(reinterpret_cast<uint8_t*>(this) + Natives::UFortRegisteredPlayerInfo_KickedFromSessionReasonOffset) = Reason;
    }
#endif
}

UAbilitySystemComponent* UFortRegisteredPlayerInfo::GetAbilitySystemComponent() const
{
    Reflection::FParams Params(StaticFunction_GetAbilitySystemComponent());
    return Params.Call(const_cast<UFortRegisteredPlayerInfo*>(this)) ? Params.Take<UAbilitySystemComponent*>(L"ReturnValue") : nullptr;
}
