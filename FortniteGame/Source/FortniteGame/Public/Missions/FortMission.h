#pragma once

#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "Misc/Guid.h"
#include "GameplayTagContainer.h"
#include "Missions/FortMissionInfo.h"
#include "Missions/FortObjectiveBase.h"
#include "UObject/Stack.h"

class AFortPlayerController;
class UFortBadgeItemDefinition;
class UFortWorldItemDefinition;
class AFortMissionManager;
class UFortMissionInfo;
class EAssignmentCreationResult;
class UFortAIAssignment;
class UFortAIAssignmentSettings;
class UFortAIEncounterInfo;
class UFortAIEncounterSequence;
struct FEncounterEnvironmentQueryInfo;
struct FFortAIAssignmentIdentifier;
struct FFortAIGoalInfo;
struct FFortEncounterSettings;
class UFortMissionTimerComponent;
class EFortRewardType;
struct FActiveGameplayModifierHandle;
struct FTieredModifierSetData;
template <class T>
class TStructArray;

class EFortMissionStatus
{
    DefineUnrealEnum(EFortMissionStatus, FortniteGame)
    DefineUEnumValue(Created)
    DefineUEnumValue(InProgress)
    DefineUEnumValue(Succeeded)
    DefineUEnumValue(Failed)
    DefineUEnumValue(NeutralCompletion)
    DefineUEnumValue(Quit)
    DefineUEnumValue(Max_None)
};

struct FFortMissionEvent
{
    DefineUnrealStruct(FFortMissionEvent, FortniteGame)
    DefineUProperty(FName, EventType)
};

class AFortMission : public AActor
{
    DefineUnrealClass(AFortMission, FortniteGame)
    DefineUFunction(StopMissionAIEncounter)
    DefineUFunction(StopEncounterSequence)
    DefineUFunction(StartMissionAIEncounter)
    DefineUFunction(StartMissionAIEncounterFromGeneratedProfile)
    DefineUFunction(CreateEncounterSequence)
    DefineUFunction(CreateEncounterSequenceByIndex)
    DefineUFunction(GetParticipatingMissionControllers)
    DefineUFunction(GetRewardItemsByTag)
    DefineUFunction(GrantRewardsByTag)
    DefineUFunction(GetAdditionalMissionSuccessBadges)
    DefineUFunction(GetAdditionalMissionCompletionMissionPoints)
    DefineUFunction(BlueprintCustomHandleMissionEvent)
    DefineUFunction(GetDaysRemainingBeforeOverPar)
    DefineUFunction(InitializeActorsForMission)
    DefineUFunction(SpawnAtPlacementActorsAsArray)
    DefineUFunction(AddOrRemoveTimerTime)
    // Frostnite's wave modifiers: AFortGameStateZone::HookApplyWaveBasedModifiers.
    DefineUFunction(ApplyTieredModifierSet)
    DefineUFunction(AddGoalToEncounterAssignment)
    DefineUFunction(AddGoalsToEncounterAssignment)
    DefineUFunction(CreateEncounterAssignment)
    DefineUFunction(FindGoalLocationsForEncounterAssignment)
    DefineUFunction(RemoveGoalFromEncounterAssignment)
    DefineUFunction(RemoveGoalsFromEncounterAssignment)

public:
    DefineUProperty(UFortMissionInfo*, MissionInfo)
    DefineBitfieldUProperty(bFiredParTimeEvent)
    DefineUProperty(TArray<AFortObjectiveBase*>, ActiveObjectives)
    DefineUStructProperty(FFortGeneratedDifficultyOptions, GeneratedMissionOptions)
    DefineUProperty(EFortMissionStatus, MissionStatus)
    DefineUProperty(FGuid, MissionGuid)
    DefineUProperty(FGameplayTagContainer, MissionCompletionTags)
    DefineUProperty(UFortMissionTimerComponent*, TimerComponent)

    static bool HasTimerComponent() { return Member_TimerComponent.IsAvailable(); }
    // 6.20: the timer that counts up (a Blueprint sets it, SetTimerElapsedComponent).
    DefineOptionalUProperty(UFortMissionTimerComponent*, TimerElapsedComponent)
    // The time on TimerElapsedComponent, else on the timer that moves the quests (Core's: 11.20's Mission_Starlight sets no
    // TimerElapsedComponent). False without either.
    bool GetMissionTimeElapsed(float& OutTimeElapsed) const;

    bool IsPrimaryMission() const;
    static ptrdiff_t MissionInfoOffset();
    TArray<AFortPlayerController*> GetParticipatingMissionControllers();

    static ptrdiff_t ActiveObjectivesOffset();
    void ObjectiveStatusUpdated(AFortObjectiveBase* Objective, EFortObjectiveStatus NewStatus);

    TArray<UFortWorldItemDefinition*> GetRewardItemsByTag(const FGameplayTag& RewardTag);
    void GrantRewardsByTag(FGameplayTag RewardTag, EFortRewardType RewardType);
    void GrantBadge(UFortBadgeItemDefinition* Badge, EFortRewardType RewardType);

    DECLARE_FUNCTION(execGrantRewardsByTag);
    static void GrantRewardsByTagCall(AFortMission* This, FGameplayTag RewardTag, EFortRewardType RewardType);
    DECLARE_FUNCTION(execSpawnAtPlacementActorsAsArray);
    static TArray<AActor*>* SpawnAtPlacementActorsAsArrayCall(TArray<AActor*>* Result, AFortMission* Mission, bool* bSucceeded);

    bool GetAdditionalMissionSuccessBadges(TArray<UFortWorldItemDefinition*>& SuccessItems);
    int32_t GetAdditionalMissionCompletionMissionPoints(EFortMissionStatus CompletionStatus);
    void BlueprintCustomHandleMissionEvent(const FFortMissionEvent& MissionEvent);
    void CustomHandleMissionEvent(const FFortMissionEvent& MissionEvent);
    void HandleDeferredMissionEvent(const FFortMissionEvent& MissionEvent);
    int32_t GetDaysRemainingBeforeOverPar();
    bool IsUnderPar();
    // 8.20+: moves the mission's own timer (TimerComponent) by TimeToAdd seconds; Wargames' Time Cheats call it with the
    // wave's WaveTimeToAdd. A BlueprintNativeEvent.
    void AddOrRemoveTimerTime_Implementation(float TimeToAdd);

    // 5.0+: a Frostnite wave's modifiers.
    void ApplyTieredModifierSet(const TStructArray<FTieredModifierSetData>& ModifierSetData, int32_t Tier, int32_t WaveNum, bool bDeferTemporaryModifiers, TArray<FActiveGameplayModifierHandle>& OutAppliedModifiers);

    DECLARE_FUNCTION(execApplyTieredModifierSet);
    DECLARE_FUNCTION(execGetAdditionalMissionSuccessBadges);
    DECLARE_FUNCTION(execGetAdditionalMissionCompletionMissionPoints);
    DECLARE_FUNCTION(execBlueprintCustomHandleMissionEvent);

    UFortAIEncounterInfo* StartMissionAIEncounter(UClass* EncounterTemplate, const TArray<AActor*>& TargetActors, UFortAIAssignmentSettings* AssignmentSettings, const FEncounterEnvironmentQueryInfo& EnvironmentQueryInfo,
        AActor* QueryActor, const FGameplayTagContainer& InjectedTags, const FFortEncounterSettings& EncounterSettings, int32_t ActivationDelay);
    UFortAIEncounterInfo* StartMissionAIEncounterFromGeneratedProfile(int32_t GeneratedEncounterProfileIndex, const TArray<AActor*>& TargetActors, UFortAIAssignmentSettings* AssignmentSettings,
        const FEncounterEnvironmentQueryInfo& EnvironmentQueryInfo, AActor* QueryActor, const FGameplayTagContainer& InjectedTags, const FFortEncounterSettings& EncounterSettings, int32_t ActivationDelay, bool bUseAssignments);
    UFortAIEncounterSequence* CreateEncounterSequence(const FGameplayTagContainer& SequenceTags);
    UFortAIEncounterSequence* CreateEncounterSequenceByIndex(int32_t EncounterSequenceIndex);
    void StopMissionAIEncounter(UFortAIEncounterInfo* EncounterToStop);
    void StopEncounterSequence(UFortAIEncounterSequence* SequenceToStop);

    DECLARE_FUNCTION(execStartMissionAIEncounter);
    DECLARE_FUNCTION(execStartMissionAIEncounterFromGeneratedProfile);
    DECLARE_FUNCTION(execStopEncounterSequence);

    // An encounter's assignments (stripped on 16.00). The identifiers are the callers' own copies: their type is set to
    // Encounter.
    EAssignmentCreationResult CreateEncounterAssignment(const FGameplayTagContainer& AssignmentTags, UFortAIEncounterInfo* Encounter, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider, FFortAIAssignmentIdentifier& AssignmentIdentifier);
    void AddGoalToEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const FFortAIGoalInfo& GoalInfo);
    void AddGoalsToEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const TStructArray<FFortAIGoalInfo>& GoalInfos);
    void RemoveGoalFromEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const FFortAIGoalInfo& GoalInfo);
    void RemoveGoalsFromEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, const TStructArray<FFortAIGoalInfo>& GoalInfos);
    void FindGoalLocationsForEncounterAssignment(const FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter, TArray<FVector>& OutGoalLocations);

    DECLARE_FUNCTION(execCreateEncounterAssignment);
    DECLARE_FUNCTION(execAddGoalToEncounterAssignment);
    DECLARE_FUNCTION(execAddGoalsToEncounterAssignment);
    DECLARE_FUNCTION(execRemoveGoalFromEncounterAssignment);
    DECLARE_FUNCTION(execRemoveGoalsFromEncounterAssignment);
    DECLARE_FUNCTION(execFindGoalLocationsForEncounterAssignment);

    static void HookCallSites();
    static void HookNatives();
    // After AFortAIGoalManager::HookCallSites, which tells whether they are stripped.
    static void HookEncounterAssignmentNatives();
    static void HookVTables();

private:
    static UFortAIAssignment* FindEncounterAssignment(FFortAIAssignmentIdentifier& AssignmentIdentifier, UFortAIEncounterInfo* Encounter);
    // 16.00: the mission encounter functions whose bodies are gone.
    static void HookEncounters();
    void RegisterEncounter(UFortAIEncounterInfo* Encounter);
    static inline void (*StopMissionAIEncounterOG)(AFortMission* This, UFortAIEncounterInfo* EncounterToStop) = nullptr;
    static void StopMissionAIEncounterCall(AFortMission* This, UFortAIEncounterInfo* EncounterToStop);
    static UFortAIEncounterSequence* CreateEncounterSequenceCall(AFortMission* This, const FGameplayTagContainer& SequenceTags);
    static UFortAIEncounterSequence* CreateEncounterSequenceByIndexCall(AFortMission* This, int32_t EncounterSequenceIndex);
    static UFortAIEncounterInfo* StartMissionAIEncounterFromGeneratedProfileCall(AFortMission* This, int32_t GeneratedEncounterProfileIndex, void* Unknown1, void* Unknown2, FEncounterEnvironmentQueryInfo* EnvironmentQueryInfo,
        void* Unknown3, FGameplayTagContainer* InjectedTags, FFortEncounterSettings* EncounterSettings);
    static inline void (*CustomHandleMissionEventOG)(AFortMission* This, const FFortMissionEvent& MissionEvent) = nullptr;
    static void CustomHandleMissionEventHK(AFortMission* This, const FFortMissionEvent& MissionEvent);
    static inline void (*HandleDeferredMissionEventOG)(AFortMission* This, const FFortMissionEvent& MissionEvent) = nullptr;
    static void HandleDeferredMissionEventHK(AFortMission* This, const FFortMissionEvent& MissionEvent);
    static void AddOrRemoveTimerTimeHK(AFortMission* This, float TimeToAdd);
    static void HookAddOrRemoveTimerTime();
};

class AFortAIPawn;
class UFortAIEncounterInfo;

// The Cube Monsters' rift mission (6.20's Fortnitemares, and Creative's creature spawners from 8.00).
class AFortMission_RiftSpawners : public AFortMission
{
    DefineUnrealClass(AFortMission_RiftSpawners, FortniteGame)
    DefineUFunction(HandleAISpawned)

public:
    // Bound to each rift encounter's OnEncounterEnemySpawned (the mission's encounter start, 8.20 0x136AC70).
    void HandleAISpawned(UFortAIEncounterInfo* Encounter, AFortAIPawn* SpawnedEnemy);
    DECLARE_FUNCTION(execHandleAISpawned);

    static void HookNatives();
};
