#pragma once

#include "AI/FortAIEncounterInfo.h"
#include "AIController.h"
#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "FortTeamInfo.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "Math/Vector.h"
#include "ObjectLayout.h"
#include "StructArray.h"
#include "Templates/SharedPointer.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AAIHotSpot;
class AFortAIPawn;
class AFortAIDirectorDataManager;
class UObject;
struct FEnvQueryResult;

class EAssignmentType
{
    DefineUnrealEnum(EAssignmentType, FortniteGame)
    DefineUEnumValue(Invalid)
    DefineUEnumValue(Encounter)
    DefineUEnumValue(World)
    DefineUEnumValue(Enemy)
    DefineUEnumValue(NumAssignmentTypes)
};

class EAssignmentCreationResult
{
    DefineUnrealEnum(EAssignmentCreationResult, FortniteGame)
    DefineUEnumValue(AssignmentNotFoundOrCreated)
    DefineUEnumValue(AssignmentCreated)
    DefineUEnumValue(AssignmentFound)
};

struct FFortAIAssignmentIdentifier
{
    DefineUnrealStruct(FFortAIAssignmentIdentifier, FortniteGame)
    DefineUProperty(EAssignmentType, AssignmentType)
    DefineUProperty(FGameplayTagContainer, AssignmentGameplayTags)
    DefineUProperty(EFortTeam, AssignmentTeam)

    // The same type and tags, and the same team except for an encounter's (15.21 0x1DDFC20).
    bool operator==(const FFortAIAssignmentIdentifier& Other) const;
};

struct FFortAIGoalInfo
{
    DefineUnrealStruct(FFortAIGoalInfo, FortniteGame)
    DefineUProperty(FWeakObjectPtr, Actor)
    DefineUProperty(FVector, Location)

    // 16.00 0x4016BEC: an actor, or a location that is set.
    bool IsValid() const;
    // 16.00 0x400A90C: the same actor and the same location.
    bool operator==(const FFortAIGoalInfo& Other) const;
};

// A goal of an assignment: its FFortAIGoalInfo, then the components of the AI it is assigned to.
struct FFortAIGoal
{
    DefineUnrealStruct(FFortAIGoal, FortniteGame)
    // From 10.20.
    DefineUProperty(TArray<UObject*>, GoalComponentsAssignedToGoal)

    FFortAIGoalInfo& GetGoalInfo() { return *reinterpret_cast<FFortAIGoalInfo*>(this); }
};

struct FAIDiscouragedGoalTimer
{
    DefineUnrealStruct(FAIDiscouragedGoalTimer, FortniteGame)
    DefineUStructProperty(FFortAIGoalInfo, DiscouragedGoalInfo)
    DefineUProperty(double, ExpirationTime)
    DefineUProperty(uint32_t, NumberOfTimesMarkedForDiscouragement)
};

// A goal and the assignment it is of: UFortQueryItemType_Goal's value (21.40's name), FFortAIGoalInfo's 0x18 bytes
// (3.2 to 6.21) and then the assignment.
struct FFortAIAssignmentGoalInfo
{
    uint8_t GoalInfo[0x18];
    FWeakObjectPtr Assignment;
};
static_assert(sizeof(FFortAIAssignmentGoalInfo) == 0x20);

struct FAIAssignmentInfo
{
    DefineUnrealStruct(FAIAssignmentInfo, FortniteGame)
    DefineUProperty(FWeakObjectPtr, CurrentAssignment)
    DefineUProperty(float, TimeCurrentGoalWasChosen)
    // float[EAssignmentType::NumAssignmentTypes], negative for a type the AI never left: element 0.
    DefineUProperty(float, TimeExitedLastAssignmentOfType)
    DefineUStructProperty(FFortAIGoalInfo, CurrentGoal)
    DefineUProperty(bool, bSuppressGoalUpdates)
    DefineUProperty(bool, bWaitingForQueryResponse)
    // The goal query result that came while goal updates were suppressed (unreflected; Finder::ResolveGoalQueryResultLive).
    DefineNativeMember(TSharedPtr<FEnvQueryResult>, LastQueryResult, FAIAssignmentInfo_LastQueryResult)

    static ptrdiff_t WaitingForQueryResponseOffset() { return Member_bWaitingForQueryResponse.IsAvailable() ? Member_bWaitingForQueryResponse.GetOffsetChecked() : -1; }
    static ptrdiff_t SuppressGoalUpdatesOffset() { return Member_bSuppressGoalUpdates.IsAvailable() ? Member_bSuppressGoalUpdates.GetOffsetChecked() : -1; }

    TStructArray<FAIDiscouragedGoalTimer>& GetDiscouragedGoalTimers() const;
    void ClearExpiredFrustrationDiscouragements(double CurrentTime);
};

// The hot spot an AI attacks or works from and its slot there. None of it is reflected (16.00 CL-15685441, 0x18 bytes).
struct FAIHotSpotUseInfo
{
    DefineUnrealStruct(FAIHotSpotUseInfo, FortniteGame)

    // Whether the AI has a place at the hot spot: a slot, or one that takes AI without any (15.21 0x1D6EC70; the name is Core's).
    bool IsUsingHotSpot() const;

private:
    AAIHotSpot* HotSpot;
    int32_t SlotIndex;
};

class AAIHotSpot : public AActor
{
    DefineUnrealClass(AAIHotSpot, FortniteGame)

public:
    DefineBitfieldUProperty(bAllowSlotlessAssignment)
    DefineUProperty(TArray<UObject*>, Slots)
};

class AFortAIController : public AAIController
{
    DefineUnrealClass(AFortAIController, FortniteGame)
    DefineUFunction(GetEncounterInfo)

public:
    DefineUProperty(AFortAIPawn*, MyFortPawn)

    // 10.20 (CL-8456527): the AI takes goals through this component (FFortAIGoal::GoalComponentsAssignedToGoal).
    DefineUProperty(UObject*, AIGoalComponent)

    DefineUStructProperty(FAIHotSpotUseInfo, CurrentHotSpot)

    static bool HasMyFortPawn() { return Member_MyFortPawn.IsAvailable(); }
    UObject* GetEncounterInfo();
    // Who the assignment and goal checks (UFortAIAssignment_CanPawnUse, FFortAIGoal_CanAIUse) take for this AI: its
    // UAIGoalComponent from 10.20 (the goal loop 0x1022B70 passes it to both), else User (the pawn, or the controller).
    UObject* GetGoalUser(UObject* User) { return Member_AIGoalComponent.IsAvailable() ? AIGoalComponent : User; }
};

class UFortAIAssignmentSettings : public UObject
{
    DefineUnrealClass(UFortAIAssignmentSettings, FortniteGame)

public:
    DefineUProperty(float, MaxAIAllowedForAssignment)
    DefineUProperty(float, MaxAIAllowedPerGoal)

    static ptrdiff_t MaxAIAllowedForAssignmentOffset() { return Member_MaxAIAllowedForAssignment.IsAvailable() ? Member_MaxAIAllowedForAssignment.GetOffsetChecked() : -1; }
    static ptrdiff_t MaxAIAllowedPerGoalOffset() { return Member_MaxAIAllowedPerGoal.IsAvailable() ? Member_MaxAIAllowedPerGoal.GetOffsetChecked() : -1; }
};

class UFortAIGoalProvider;

class UFortAIAssignment : public UObject
{
    DefineUnrealClass(UFortAIAssignment, FortniteGame)

public:
    DefineUProperty(UObject*, AssignmentSettings)
    DefineUStructProperty(FFortAIAssignmentIdentifier, AssignmentIdentifier)
    DefineUProperty(UFortAIGoalProvider*, GoalProvider)
    DefineUStructArrayProperty(FFortAIGoal, Goals)
    // From 10.20.
    DefineUProperty(TArray<UObject*>, GoalComponentsOnAssignment)

    static bool HasAssignmentIdentifier() { return Member_AssignmentIdentifier.IsAvailable(); }
    static bool HasGoalProvider() { return Member_GoalProvider.IsAvailable(); }
    static ptrdiff_t GoalsOffset() { return Member_Goals.IsAvailable() ? Member_Goals.GetOffsetChecked() : -1; }

    // False for a goal that isn't valid or that the assignment has (16.00 0x400C4C8).
    bool AddGoal(const FFortAIGoalInfo& GoalInfo);
    // 15.50 0x1F8CCE0.
    void RemoveGoal(const FFortAIGoalInfo& GoalInfo);
    // The goals' locations, their actors' where a goal names none; goals without an actor are left out (16.00 0x4015184).
    void GetGoalLocations(TArray<FVector>& OutGoalLocations);
    // The goals' actors (15.50 0x1F80460; the name is Core's).
    void GetGoalActors(TArray<AActor*>& OutGoalActors);
    static bool HasAssignmentSettings() { return Member_AssignmentSettings.IsAvailable(); }
    UObject* GetAssignmentSettings() const { return Member_AssignmentSettings.IsAvailable() ? AssignmentSettings : nullptr; }

    // The goals AI can take (FFortAIGoal::CanAIUse with the assignment's settings) as goal items of QueryInstance (an
    // FEnvQueryInstance), or added to OutGoals, each with this assignment (6.20 CL-4497486 0xA87D60 / 0xA87B90). Epic has
    // them in FortAIAssignment.cpp; Core defines them beside its EQS goal item helpers, in FortQueryGenerators.cpp and
    // FortQueryContexts.cpp.
    void AddValidGoalsForAIToEQI(AFortAIController* AI, AFortAIPawn* Pawn, void* QueryInstance);
    void AddValidGoalsForAI(AFortAIController* AI, AFortAIPawn* Pawn, TArray<FFortAIAssignmentGoalInfo>& OutGoals);
};

class UFortAIGoalProvider : public UObject
{
    DefineUnrealClass(UFortAIGoalProvider, FortniteGame)
    DefineUFunction(InitializeGoalProvider)

public:
    DefineUProperty(UObject*, EncounterInfo)

    bool InitializeGoalProvider(UWorld* ContextWorld, UFortAIAssignment* Assignment);

    UObject* GetEncounterInfo() const { return EncounterInfo; }
};

class UFortAIGoalProvider_EnvQuery : public UFortAIGoalProvider
{
    DefineUnrealClass(UFortAIGoalProvider_EnvQuery, FortniteGame)

public:
    DefineUStructProperty(FFortAIAssignmentIdentifier, SpecificAssignmentContext)

    const FFortAIAssignmentIdentifier& GetRootAssignmentIdentifier() const { return SpecificAssignmentContext; }
};

class UAIGoalComponent : public UActorComponent
{
    DefineUnrealClass(UAIGoalComponent, FortniteGame)

public:
    void RegisterForGoalDetection();
    void UnregisterForGoalDetection();

    // 16.00: the three virtuals that asked for the goal manager and have nothing after it (Finder::ResolveFoldedGoalManagerLive).
    static void HookVTables();

private:
    static void RegisterForGoalDetectionHK(UAIGoalComponent* This);
    static void UnregisterForGoalDetectionHK(UAIGoalComponent* This);
    static void EndPlayHK(UAIGoalComponent* This, EEndPlayReason::Type EndPlayReason);
    static inline void (*EndPlayOG)(UAIGoalComponent* This, EEndPlayReason::Type EndPlayReason) = nullptr;
};

class AFortAIGoalManager : public AActor
{
    DefineUnrealClass(AFortAIGoalManager, FortniteGame)
    DefineUFunction(SetCurrentGoalDiscouragement)
    DefineUFunction(AddGoalToWorldAssignment)
    DefineUFunction(AddGoalsToWorldAssignment)
    DefineUFunction(CreateWorldAssignment)
    DefineUFunction(RemoveGoalFromWorldAssignment)
    DefineUFunction(RemoveGoalsFromWorldAssignment)
    DefineUFunction(RemoveWorldAssignment)

public:
    DefineUProperty(TArray<UObject*>, WorldAssignments)
    DefineUProperty(TArray<UObject*>, WorldEnemyAssignments)
    DefineUProperty(TArray<UObject*>, CombinedQueries)
    static ptrdiff_t CombinedQueriesOffset() { return Member_CombinedQueries.IsAvailable() ? Member_CombinedQueries.GetOffsetChecked() : -1; }

    // What an assignment gets when its goal query names no settings: an encounter's and the world's, and the enemies'.
    DefineUProperty(UFortAIAssignmentSettings*, DefaultEncounterAssignmentSettings)
    DefineUProperty(UFortAIAssignmentSettings*, DefaultEnemyAssignmentSettings)

    UObject* FindAssignment(const FFortAIAssignmentIdentifier& Identifier, UObject* EncounterInfo);
    // FindAssignment, or a new one with these settings and goal provider (13.00 0x1A82370, 21.40's
    // FindOrCreateAssignmentForGoalComponent 0x153368F70). Only finds on builds whose FindOrCreateAssignment isn't found.
    UObject* FindOrCreateAssignmentForAI(const FFortAIAssignmentIdentifier& Identifier, AFortAIController* AI, UFortAIAssignmentSettings* OptionalAssignmentSettings, UClass* OptionalGoalProvider);
    FAIAssignmentInfo* GetAssignmentInfo(AFortAIController* AI);
    // FindAssignment, or a new one in its list (15.50 0x1FD5420).
    UObject* FindOrCreateAssignment(const FFortAIAssignmentIdentifier& Identifier, UFortAIEncounterInfo* EncounterInfo, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider, EAssignmentCreationResult& OutResult);
    // Whether the build lost every GetCurrent of a goal manager, and Core's own bodies stand in for what went with them (16.00).
    static bool IsFolded();

    // The goals Pawn's AI can take from the assignments Pawn can use: its encounter's, then the world's, as goal items
    // of QueryInstance (6.20 CL-4497486 0xAC6B20, UFortQueryGenerator_AssignmentGoal's) or added to OutGoals (0xAC6A20,
    // UFortQueryContext_AllGoals'). Core's names, after 21.40's per-assignment UFortAIAssignment::AddValidGoalsForAI
    // and AddValidGoalsForAIToEQI, which these walk the assignments for (21.40 names no manager-level function).
    void AddValidGoalsForAIToEQI(AFortAIPawn* Pawn, void* QueryInstance);
    void AddValidGoalsForAI(AFortAIPawn* Pawn, TArray<FFortAIAssignmentGoalInfo>& OutGoals);
    // UFortBTContext_SuppressGoalUpdate's (6.20 0xAD2850, 21.40 0x15338FC40, which takes the UAIGoalComponent): while suppressed, goal query
    // results only wait in the AI's LastQueryResult; lifting it handles the one that came, if the AI still has its
    // pawn.
    void SetSuppressGoalUpdatesForAI(AFortAIController* AI, bool bSuppress);
    // The build's own (Finder::ResolveGoalDetectionLive): adds or removes the AI's FAIAssignmentInfo.
    void RegisterAIForGoalDetection(AFortAIController* AI);
    void UnregisterAIForGoalDetection(AFortAIController* AI);
    // Marks the AI's current goal discouraged for DiscouragementDuration; false without its assignment info.
    bool SetFrustrationDiscouragement(AFortAIController* AI, float DiscouragementDuration);

    static AFortAIGoalManager* GetCurrent(const UObject* WorldContextObject);
    // GetCurrent for 5.0+'s encounter primary assignment lookup, which inlines FindAssignment (Finder::GoalManagerGetCurrentCalls).
    // Logs the encounter's assignments whenever they change, so a mission's spawn queries show what they measure from.
    static AFortAIGoalManager* GetCurrentForEncounterAssignments(const UObject* EncounterInfo);
    static void SetCurrentGoalDiscouragement(UObject* WorldContext, AFortAIController* AI);
    // Core's diagnostics, from the frustration triggers (GAB_Hunting's SetCurrentGoalDiscouragement, BT_HuskBase's
    // FortBTTask_SetFrustrationDiscouragement): the goal the AI gave up on, its perception and movement state and the
    // navigation path to the goal, rate-limited.
    static void LogFrustratedAI(AFortAIController* AI, const wchar_t* Reason);
    static void HookCallSites();
    static void HookNatives();

    // The world's assignments' natives (15.50 CL-15526472): these four only take identifiers of the World type.
    static void AddGoalsToWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const TStructArray<FFortAIGoalInfo>& GoalInfos);
    static void RemoveGoalsFromWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const TStructArray<FFortAIGoalInfo>& GoalInfos);
    static void AddGoalToWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const FFortAIGoalInfo& GoalInfo);
    static void RemoveGoalFromWorldAssignment(const UObject* WorldContextObject, const FFortAIAssignmentIdentifier& AssignmentIdentifier, const FFortAIGoalInfo& GoalInfo);
    // The identifiers are the callers' own copies: their type is set to World.
    static EAssignmentCreationResult CreateWorldAssignment(const UObject* WorldContextObject, FFortAIAssignmentIdentifier& WorldAssignmentIdentifier, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider);
    static void RemoveWorldAssignment(const UObject* WorldContextObject, FFortAIAssignmentIdentifier& AssignmentIdentifier);

    // The AI's assignment info, by its goal component (15.50 0x1FEA270, 0x1FF3BB0).
    void RegisterGoalComponent(UAIGoalComponent* GoalComponent);
    void UnregisterGoalComponent(UAIGoalComponent* GoalComponent);

    DECLARE_FUNCTION(execSetCurrentGoalDiscouragement);
    DECLARE_FUNCTION(execAddGoalToWorldAssignment);
    DECLARE_FUNCTION(execAddGoalsToWorldAssignment);
    DECLARE_FUNCTION(execCreateWorldAssignment);
    DECLARE_FUNCTION(execRemoveGoalFromWorldAssignment);
    DECLARE_FUNCTION(execRemoveGoalsFromWorldAssignment);
    DECLARE_FUNCTION(execRemoveWorldAssignment);

private:
    // Core's names. The encounter's list, the world's or the enemies', by the identifier's type.
    TArray<UObject*>* AssignmentListOf(const FFortAIAssignmentIdentifier& Identifier, UFortAIEncounterInfo* EncounterInfo);
    static UObject* FindAssignmentInList(const FFortAIAssignmentIdentifier& Identifier, const TArray<UObject*>& Assignments);
    UObject* CreateAssignment(const FFortAIAssignmentIdentifier& Identifier, UFortAIEncounterInfo* EncounterInfo, UFortAIAssignmentSettings* AssignmentSettings, UClass* GoalProvider);

    // Core's name: gives an encounter's primary assignment the settings 14.10's encounters no longer do
    // (GetCurrentForEncounterAssignments).
    void SetEncounterAssignmentSettings(UFortAIEncounterInfo* Encounter);
    // One list of assignments' part of AddValidGoalsForAIToEQI / AddValidGoalsForAI (6.20 0xABAEA0 / 0xABADD0).
    void AddValidGoalsForAIToEQI(AFortAIPawn* Pawn, const TArray<UObject*>& Assignments, void* QueryInstance);
    void AddValidGoalsForAI(AFortAIPawn* Pawn, const TArray<UObject*>& Assignments, TArray<FFortAIAssignmentGoalInfo>& OutGoals);
};
