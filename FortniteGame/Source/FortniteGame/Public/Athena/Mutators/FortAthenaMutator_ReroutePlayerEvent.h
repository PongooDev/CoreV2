#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"

class AFortPlayerPawnAthena;
class UAbilitySystemComponent;
struct FGameplayEventData;

struct FReroutePlayerEventDefinition
{
    DefineMovedUnrealStruct(FReroutePlayerEventDefinition, FortniteGame, PhosphorusWipeoutRuntime)
    DefineUProperty(FGameplayTagContainer, IncomingEventTags)
    // Of the event's instigator tags: any of these if there are any, and none of those.
    DefineUProperty(FGameplayTagContainer, IncludeTags)
    DefineUProperty(FGameplayTagContainer, ExcludeTags)
    DefineUProperty(FGameplayTag, ImmediateOutgoingEventTag)
    DefineUProperty(FGameplayTag, MergedOutgoingEventTag)

    static bool IsAvailable()
    {
        return StaticStruct() && Member_IncomingEventTags.IsAvailable() && Member_IncludeTags.IsAvailable() && Member_ExcludeTags.IsAvailable() && Member_ImmediateOutgoingEventTag.IsAvailable()
            && Member_MergedOutgoingEventTag.IsAvailable();
    }
};

// Sends a player's gameplay event on under other tags: at once, and once a frame with the frame's magnitudes in one (all
// pellets of a shotgun). Shockwave's knockback waits for the second (15.10; the whole class is stripped, FlushEventQueue
// 0xAB9F20 is the build's empty function). 16.10 moved it from Shockwave's module to the game's, still stripped (0x4D1D44C).
class AFortAthenaMutator_ReroutePlayerEvent : public AFortAthenaMutator
{
    DefineMovedUnrealClass(AFortAthenaMutator_ReroutePlayerEvent, FortniteGame, PhosphorusWipeoutRuntime)
    DefineUStructArrayProperty(FReroutePlayerEventDefinition, RerouteDefinitions)

public:
    static bool IsAvailable();
    // Epic's name.
    void FlushEventQueue();
    // Core's names. A pawn's ability system stays its player's over respawns and is listened to once.
    void ListenToPlayer(AFortPlayerPawnAthena* Pawn);

private:
    void HandlePlayerEvent(UAbilitySystemComponent* AbilitySystem, const FGameplayTag& EventTag, const FGameplayEventData* Payload);
};
