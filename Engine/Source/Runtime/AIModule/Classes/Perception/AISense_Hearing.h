#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Vector.h"
#include "Perception/AIPerceptionTypes.h"
#include "UObject/Object.h"

class AActor;

// Epic's FAINoiseEvent, as 16.00 has it (0x30 bytes; Finder::ResolveAthenaHearingUpdate checks the build's size).
struct FAINoiseEvent
{
    float Age;
    FVector NoiseLocation;
    float Loudness;
    float MaxRange;
    AActor* Instigator;
    FName Tag;
    uint8_t TeamIdentifier;
};

static_assert(sizeof(FAINoiseEvent) == 0x30 && offsetof(FAINoiseEvent, Instigator) == 0x18);

class UAISense_Hearing : public UObject
{
    DefineUnrealClass(UAISense_Hearing, AIModule)
    DefineUFunction(ReportNoiseEvent)

public:
    // UAISense_Hearing::FDigestedHearingProperties.
    struct FDigestedHearingProperties
    {
        float HearingRangeSq;
        float LoSHearingRangeSq;
        uint8_t AffiliationFlags;
        uint32_t bUseLoSHearing : 1;
    };

    static_assert(sizeof(FDigestedHearingProperties) == 0x10);

    DefineUProperty(TArray<FAINoiseEvent>, NoiseEvents)
    DefineUProperty(float, SpeedOfSoundSq)
    static bool HasNoiseEvents() { return StaticClass() && Member_NoiseEvents.IsAvailable() && Member_SpeedOfSoundSq.IsAvailable(); }
    // Unreflected, right after SpeedOfSoundSq (16.00 +0x98).
    TMap<int32_t, FDigestedHearingProperties>& GetDigestedProperties() const
    {
        return *reinterpret_cast<TMap<int32_t, FDigestedHearingProperties>*>(reinterpret_cast<uintptr_t>(&GetMember_SpeedOfSoundSq()) + 8);
    }

    static void ReportNoiseEvent(UObject* WorldContextObject, const FVector& NoiseLocation, float Loudness, AActor* Instigator, float MaxRange, FName Tag);
};
