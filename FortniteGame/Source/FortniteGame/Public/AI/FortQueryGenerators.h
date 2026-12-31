#pragma once

#include "AI/FortAIGoalManager.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "UObject/Object.h"

class AActor;

class UFortQueryGenerator_Enemies : public UObject
{
    DefineUnrealClass(UFortQueryGenerator_Enemies, FortniteGame)

public:
    DefineUProperty(bool, bPerceivedEnemiesOnly)
    // True from the constructor (13.00 0x1AAA300, 21.40 0x1533F2BC0): an AI that can sleep only ever picks an enemy it
    // perceives, so a camp with no player near keeps no goal and BT_HuskBase sends it to BT_Sleep.
    DefineUProperty(bool, bSleepCapableAIUsePerceivedEnemiesOnly)
    DefineUProperty(bool, bIgnoreSleepingAIs)
    static bool HasSleepCapableAIUsePerceivedEnemiesOnly() { return StaticClass() && Member_bSleepCapableAIUsePerceivedEnemiesOnly.IsAvailable(); }

    void GenerateItems(void* QueryInstance) const;

    static void HookVTables();

private:
    static void GenerateItemsHK(UFortQueryGenerator_Enemies* This, void* QueryInstance);
};

class UFortQueryGenerator_SpecificAssignmentGoals : public UObject
{
    DefineUnrealClass(UFortQueryGenerator_SpecificAssignmentGoals, FortniteGame)

public:
    DefineUStructProperty(FFortAIAssignmentIdentifier, AssignmentIdentifier)
    // What the assignment is made with when there is none yet: a smasher's buildings around the objective, a taker's
    // circle around it.
    DefineUProperty(UFortAIAssignmentSettings*, AssignmentSettings)
    DefineUProperty(UClass*, GoalProvider)

    void GenerateItems(void* QueryInstance) const;

private:
    friend class UFortQueryGenerator_Enemies;
    static void GenerateItemsHK(UFortQueryGenerator_SpecificAssignmentGoals* This, void* QueryInstance);
};

class UFortQueryGenerator_LootGoalsAthena : public UObject
{
    DefineUnrealClass(UFortQueryGenerator_LootGoalsAthena, FortniteGame)

public:
    // 13.00+: Epic's GenerateItems (the wildlife's "Nearby Loot" goals) is intact but for its stripped
    // UFortServerBotManagerAthena::GetServerBotManager call, the owner of the AI loot octree it searches; Core redirects it.
    static void HookCallSites();

    DefineUStructProperty(FFortAIAssignmentIdentifier, AssignmentIdentifier)
    DefineUProperty(UFortAIAssignmentSettings*, AssignmentSettings)
    // Half the search box's sides.
    DefineUStructProperty(FAIDataProviderFloatValue, HorizontalHalfExtents)
    DefineUStructProperty(FAIDataProviderFloatValue, VerticalHalfExtents)
    DefineUProperty(UClass*, SearchCenter)
    DefineUProperty(bool, bAvailableLootOnly)

    // 16.00 lost all of it; written again from 15.50 0x200BCD0. After UFortQueryTest_HasNearbyEncounterGoals::HookVTables,
    // which finds the data providers' functions.
    void GenerateItems(void* QueryInstance) const;
    static void HookVTables();

private:
    static void GenerateItemsHK(UFortQueryGenerator_LootGoalsAthena* This, void* QueryInstance);
};

class UFortQueryGenerator_AssignmentGoal : public UObject
{
    DefineUnrealClass(UFortQueryGenerator_AssignmentGoal, FortniteGame)

public:
    // The goals of every assignment the querying AI's pawn can use (6.20 CL-4497486 0xAECD20). 6.21 CL-4526925 (0xAE4040)
    // and 3.2 (0x8A04B0) keep only the casts before AFortAIGoalManager::GetCurrent; Core puts this in their slot.
    void GenerateItems(void* QueryInstance) const;

    static void HookVTables();

private:
    static void GenerateItemsHK(UFortQueryGenerator_AssignmentGoal* This, void* QueryInstance);
};
