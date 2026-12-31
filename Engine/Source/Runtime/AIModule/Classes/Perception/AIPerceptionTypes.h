#pragma once

#include "Math/Vector.h"
#include "UObject/WeakObjectPtr.h"

class UObject;

// Epic's FPerceptionListener (UAIPerceptionSystem::ListenerContainer's value; 16.00's UAISense_Hearing::Update 0x60EB864
// reads the filter, the location, the team and the id of it).
struct FPerceptionListener
{
    // The UAIPerceptionComponent.
    TWeakObjectPtr<UObject> Listener;
    // FPerceptionChannelWhitelist: a bit per FAISenseID.
    uint32_t Filter = 0;
    FVector CachedLocation;
    FVector CachedDirection;
    uint8_t TeamIdentifier = 0xFF;
    uint32_t bHasStimulusToProcess : 1 = 0;
    // FPerceptionListenerID.
    int32_t ListenerID = -1;
};

static_assert(sizeof(FPerceptionListener) == 0x30 && offsetof(FPerceptionListener, CachedLocation) == 0xC && offsetof(FPerceptionListener, ListenerID) == 0x2C);

// Epic's FAIStimulus, made by the build's own constructor (Natives::FAIStimulus_FAIStimulus).
struct FAIStimulus
{
    float Age;
    float ExpirationAge;
    float Strength;
    FVector StimulusLocation;
    FVector ReceiverLocation;
    // Tag (+0x24, which Core's 8-aligned FName can't hold), Type, bitfields and the affiliation.
    uint8_t Rest[0x18];
};

static_assert(sizeof(FAIStimulus) == 0x3C);
