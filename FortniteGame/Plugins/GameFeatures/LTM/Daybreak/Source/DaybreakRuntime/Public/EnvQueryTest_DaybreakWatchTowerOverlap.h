#pragma once

#include "EnvironmentQuery/EnvQuery.h"
#include "Math/Vector.h"
#include "Reflection.h"

// "Daybreak: WatchTower: Within Regional Volume": which places are in a watch tower's region. The helicopters' query
// (Daybreak_EQS_HoagieRepairableVehicles) asks for those.
class UEnvQueryTest_DaybreakWatchTowerOverlap : public UEnvQueryTest
{
    DefineUnrealClass(UEnvQueryTest_DaybreakWatchTowerOverlap, DaybreakRuntime)

public:
    static bool HookRunTest();

private:
    static FVector* GetItemLocationHK(void* Test, FVector* OutLocation, void* QueryInstance, int32_t ItemIndex);
    static void SetScoreHK(void* Iterator, uintptr_t TestPurpose, uint32_t FilterType, bool bScore, bool bExpected);
};
