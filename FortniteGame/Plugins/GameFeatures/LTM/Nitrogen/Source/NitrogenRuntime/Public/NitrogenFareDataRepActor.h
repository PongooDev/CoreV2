#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"

class ANitrogenFare;

// The fare a player drives and how it goes. CurrentBonusValue is the build's own count (13.40 0x1231CE0).
struct FNitrogenFareRepData
{
    DefineUnrealStruct(FNitrogenFareRepData, NitrogenRuntime)
    DefineUProperty(ANitrogenFare*, CurrentFare)
    DefineUProperty(int32_t, AwardedPoints)
    DefineUProperty(float, StartTime)
    DefineUProperty(int32_t, CurrentBonusIndex)
    DefineUProperty(int32_t, CurrentBonusValue)

    static bool IsAvailable()
    {
        return Member_CurrentFare.IsAvailable() && Member_AwardedPoints.IsAvailable() && Member_StartTime.IsAvailable() && Member_CurrentBonusIndex.IsAvailable()
            && Member_CurrentBonusValue.IsAvailable();
    }
};

// UNitrogenPlayerComponent's BeginPlay (13.40 0x122A810, intact) makes the player's.
class ANitrogenFareDataRepActor : public AActor
{
    DefineUnrealClass(ANitrogenFareDataRepActor, NitrogenRuntime)

public:
    DefineUStructProperty(FNitrogenFareRepData, FareRepData)

    static bool IsAvailable() { return StaticClass() && Member_FareRepData.IsAvailable() && FNitrogenFareRepData::IsAvailable(); }
};
