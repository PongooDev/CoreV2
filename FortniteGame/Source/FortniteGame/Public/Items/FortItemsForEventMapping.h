#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "GameplayEffect.h"
#include "StructArray.h"
#include "UObject/Object.h"

// 9.20+: the named weight an active calendar event flag gives the loot rows naming it in their NamedWeightMult (9.30's
// 14 Days of Summer, 11.31's Winterfest unvaults: EventFlag.Unvaulting.DayN). WeightValue is a float on 9.x and an
// FScalableFloat from 10.0.
struct FEventItemNamedWeight
{
    DefineUnrealStruct(FEventItemNamedWeight, FortniteGame)

public:
    DefineUProperty(FName, WeightName)
    DefineUStructProperty(FScalableFloat, WeightValue)
    static inline Reflection::FMemberInfo Member_WeightValueFloat{ &StaticReflectionOwner, TEXT("WeightValue"), sizeof(float), Reflection::EMemberKind::Value };

    // The weight, whichever type the build gives it; false where it has neither.
    bool GetWeightValue(float& OutWeight) const;
};

struct FItemsForEventData
{
    DefineUnrealStruct(FItemsForEventData, FortniteGame)

public:
    DefineUProperty(FString, RequiredEventName)
    DefineUStructProperty(FEventItemNamedWeight, EventItemNamedWeight)
};

// Balance/ItemsForEventMapping (UFortGameData::FortItemsForEventMapping 9.20-10.0, UGameDataBR's from 10.10).
class UFortItemsForEventMapping : public UObject
{
    DefineUnrealClass(UFortItemsForEventMapping, FortniteGame)

public:
    DefineUStructArrayProperty(FItemsForEventData, ItemsForEventArray)

    static bool HasNamedWeights();

    // 21.40's name. Each event in EventNames gives the first entry requiring it (FString's ==, case ignored), as the
    // intact FindItemsForEvents does (9.30 0x1530A00).
    void FindNamedWeightsForEvents(const TArray<FString>& EventNames, TMap<FName, float>& OutNamedWeights) const;

    // The game data's mapping: UGameDataBR's from 10.10, UFortGameData's before. Null where the build has none.
    static UFortItemsForEventMapping* Get();
};
