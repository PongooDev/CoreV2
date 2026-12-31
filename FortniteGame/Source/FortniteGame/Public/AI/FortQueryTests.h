#pragma once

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
