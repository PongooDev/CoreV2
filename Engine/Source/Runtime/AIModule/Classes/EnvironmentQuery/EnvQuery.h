#pragma once

#include "Containers/Array.h"
#include "Reflection.h"
#include "UObject/Object.h"

class UEnvQuery : public UObject
{
    DefineUnrealClass(UEnvQuery, AIModule)

public:
    // UEnvQueryOption objects.
    DefineOptionalUProperty(TArray<UObject*>, Options)
};

class UEnvQueryOption : public UObject
{
    DefineUnrealClass(UEnvQueryOption, AIModule)

public:
    DefineOptionalUProperty(UObject*, Generator)
};

struct FAIDataProviderFloatValue
{
    DefineUnrealStruct(FAIDataProviderFloatValue, AIModule)

public:
    DefineOptionalUProperty(float, DefaultValue)
};

struct FAIDataProviderBoolValue
{
    DefineUnrealStruct(FAIDataProviderBoolValue, AIModule)
    DefineUProperty(bool, DefaultValue)
};

class UEnvQueryTest : public UObject
{
    DefineUnrealClass(UEnvQueryTest, AIModule)

public:
    // EEnvTestPurpose: Filter 0, Score 1, FilterAndScore 2.
    DefineUProperty(uint8_t, TestPurpose)
    // EEnvTestFilterType: Minimum 0, Maximum 1, Range 2, Match 3.
    DefineUProperty(uint8_t, FilterType)
    DefineUStructProperty(FAIDataProviderBoolValue, BoolValue)
    DefineUStructProperty(FAIDataProviderFloatValue, FloatValueMin)
    DefineUStructProperty(FAIDataProviderFloatValue, FloatValueMax)
};

class UEnvQueryGenerator_ActorsOfClass : public UObject
{
    DefineUnrealClass(UEnvQueryGenerator_ActorsOfClass, AIModule)

public:
    DefineUProperty(UClass*, SearchCenter)
    static int32_t SearchCenterOffset() { return Member_SearchCenter.IsAvailable() ? static_cast<int32_t>(Member_SearchCenter.GetOffsetChecked()) : -1; }
};

class UEnvQueryGenerator_SimpleGrid : public UObject
{
    DefineUnrealClass(UEnvQueryGenerator_SimpleGrid, AIModule)

public:
    // The distance from the centre to the grid's edge (UE 4.26's GenerateItems doubles it) and between its points.
    DefineUStructProperty(FAIDataProviderFloatValue, GridSize)
    DefineUStructProperty(FAIDataProviderFloatValue, SpaceBetween)
    static bool IsAvailable() { return StaticClass() && Member_GridSize.IsAvailable() && Member_SpaceBetween.IsAvailable(); }
};
