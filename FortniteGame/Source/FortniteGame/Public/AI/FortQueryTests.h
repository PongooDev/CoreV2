#pragma once

#include "AI/FortAIGoalManager.h"
#include "EnvironmentQuery/EnvQuery.h"

// Whether an item lies within TestDistance of a goal of an encounter.
class UFortQueryTest_HasNearbyEncounterGoals : public UEnvQueryTest
{
    DefineUnrealClass(UFortQueryTest_HasNearbyEncounterGoals, FortniteGame)

public:
    DefineBitfieldUProperty(bOnlyActiveEncounters)
    DefineUStructProperty(FAIDataProviderFloatValue, TestDistance)

    // 16.00 (CL-15685441, slot 0x51) keeps none of 15.50's (0x20277E0).
    void RunTest(void* QueryInstance) const;

    static void HookVTables();

private:
    static void RunTestHK(UFortQueryTest_HasNearbyEncounterGoals* This, void* QueryInstance);
};

// The tests Save the World's goal queries score an AI's goals with (GoalSelection/EQS: the husks', the defenders' and the
// patrols'). 16.00 (CL-15685441) keeps their owner and controller lookups and then skips every item, so each goal scored the same.
// The bodies follow 15.21 (addresses at each RunTest).
class UFortQueryTest_GoalBase : public UEnvQueryTest
{
    DefineUnrealClass(UFortQueryTest_GoalBase, FortniteGame)

public:
    DefineBitfieldUProperty(bScoreEnemies)
    DefineBitfieldUProperty(bScoreEncounterGoals)
    DefineBitfieldUProperty(bScoreWorldGoals)
    DefineBitfieldUProperty(bScoreSpecificAssignments)
    DefineUStructArrayProperty(FFortAIAssignmentIdentifier, AssignmentIDs)
    DefineUStructArrayProperty(FFortAIAssignmentIdentifier, ProhibitedAssignmentIDs)

    // The ten tests' slots, after UFortQueryTest_HasNearbyEncounterGoals::HookVTables, which finds what they call.
    static void HookVTables();

protected:
    // Whether the test scores goals of this type of assignment.
    bool ScoresAssignmentType(EAssignmentType Type) const;
    // Whether the test scores the goals of an assignment with this identifier.
    bool CanProcessAssignment(const FFortAIAssignmentIdentifier& Identifier) const;
    // Whether the test scores this goal: one without an assignment is an enemy.
    bool CanProcessItem(const FFortAIAssignmentGoalInfo& Item) const;
};

// How much the AI wants goals of the test's types, by how long it has been at them or away from them.
class UFortQueryTest_AssignmentTypeInterest : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_AssignmentTypeInterest, FortniteGame)

public:
    DefineUStructProperty(FAIDataProviderFloatValue, ValidTypeStartInterest)
    DefineUStructProperty(FAIDataProviderFloatValue, ValidTypeEndInterest)
    DefineUStructProperty(FAIDataProviderFloatValue, ValidTypeTimeBeforeLerp)
    DefineUStructProperty(FAIDataProviderFloatValue, ValidTypeLerpDuration)
    DefineUStructProperty(FAIDataProviderFloatValue, InvalidTypeStartInterest)
    DefineUStructProperty(FAIDataProviderFloatValue, InvalidTypeEndInterest)
    DefineUStructProperty(FAIDataProviderFloatValue, InvalidTypeTimeBeforeLerp)
    DefineUStructProperty(FAIDataProviderFloatValue, InvalidTypeLerpDuration)

    void RunTest(void* QueryInstance) const;
};

// How many other AI have the goal, a goal with its actor, or its assignment.
class UFortQueryTest_GoalNumberOfAIAssigned : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_GoalNumberOfAIAssigned, FortniteGame)

public:
    // 0: the goal, 1: its actor, 2: its assignment.
    DefineUProperty(uint8_t, TypeOfMatchToCount)

    void RunTest(void* QueryInstance) const;
};

// How often the AI gave up on the goal lately (AFortAIGoalManager::SetFrustrationDiscouragement).
class UFortQueryTest_GoalFrustrationDiscouragement : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_GoalFrustrationDiscouragement, FortniteGame)

public:
    void RunTest(void* QueryInstance) const;
};

// Whether the goal is another than the AI's current one.
class UFortQueryTest_GoalDiscouragement : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_GoalDiscouragement, FortniteGame)

public:
    DefineUStructProperty(FAIDataProviderBoolValue, DisableDiscouragementWhenUndermining)

    void RunTest(void* QueryInstance) const;
};

// How much the AI holds on to its current goal, by how long it has had it.
class UFortQueryTest_GoalStickiness : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_GoalStickiness, FortniteGame)

public:
    DefineUStructProperty(FAIDataProviderFloatValue, StartValueForGoal)
    DefineUStructProperty(FAIDataProviderFloatValue, EndValueForGoal)
    DefineUStructProperty(FAIDataProviderFloatValue, TimeBeforeValueLerp)
    DefineUStructProperty(FAIDataProviderFloatValue, ValueLerpDuration)
    DefineUStructProperty(FAIDataProviderBoolValue, ApplyStickinessToAllGoalsWithSameActor)

    void RunTest(void* QueryInstance) const;
};

// Whether the goal is one of an assignment's.
class UFortQueryTest_IsGoalForAssignment : public UEnvQueryTest
{
    DefineUnrealClass(UFortQueryTest_IsGoalForAssignment, FortniteGame)

public:
    DefineUProperty(bool, bRetrieveRootAssignmentFromOwner)
    DefineUStructProperty(FFortAIAssignmentIdentifier, RootAssignmentID)

    void RunTest(void* QueryInstance) const;
};

// Whether a player of the pawn's team marked the goal.
class UFortQueryTest_GoalMarkedByPlayer : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_GoalMarkedByPlayer, FortniteGame)

public:
    void RunTest(void* QueryInstance) const;
};

// Whether the goal is in the box the pawn is tethered to.
class UFortQueryTest_GoalWithinTetheredBounds : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_GoalWithinTetheredBounds, FortniteGame)

public:
    void RunTest(void* QueryInstance) const;
};

// Whether a place is in the area of a ward that keeps patrols away.
class UFortQueryTest_IsCloseToPatrolWard : public UEnvQueryTest
{
    DefineUnrealClass(UFortQueryTest_IsCloseToPatrolWard, FortniteGame)

public:
    DefineUProperty(uint8_t, WardEffectTypeFilter)

    void RunTest(void* QueryInstance) const;
};

// How good a building is to attack.
class UFortQueryTest_BuildingCriteria : public UFortQueryTest_GoalBase
{
    DefineUnrealClass(UFortQueryTest_BuildingCriteria, FortniteGame)

public:
    DefineUStructProperty(FAIDataProviderFloatValue, ScoreForGroundSupportedFloor)
    DefineUStructProperty(FAIDataProviderFloatValue, ScoreForBeingGroundSupported)
    DefineUStructProperty(FAIDataProviderFloatValue, ScoreForTraps)
    DefineUStructProperty(FAIDataProviderFloatValue, ScoreForWalls)
    DefineUStructProperty(FAIDataProviderFloatValue, ScoreForNavigableOpening)
    DefineUStructProperty(FFortAIAssignmentIdentifier, RootAssignmentID)
    DefineUStructProperty(FAIDataProviderBoolValue, bPreferCloserToRootAssignment)
    DefineUStructProperty(FAIDataProviderFloatValue, ScoreForDistanceFromClosestRootAssignmentGoal)
    DefineUStructProperty(FAIDataProviderFloatValue, MinDistanceForDistanceScoring)
    DefineUStructProperty(FAIDataProviderFloatValue, MaxDistanceForDistanceScoring)
    DefineUStructProperty(FAIDataProviderFloatValue, MaxHealthScore)
    DefineUStructProperty(FAIDataProviderBoolValue, bPreferHigherHealth)
    DefineUStructProperty(FAIDataProviderFloatValue, ClampMaxHealthValue)
    DefineUStructProperty(FAIDataProviderFloatValue, ClampMinHealthValue)
    DefineUStructProperty(FAIDataProviderBoolValue, bPreferHigherHealthPercentage)
    DefineUStructProperty(FAIDataProviderFloatValue, MaxHealthPercentageScore)

    void RunTest(void* QueryInstance) const;
};
