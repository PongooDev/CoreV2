#pragma once

#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"

class AFortSquadStart;

// How a mode picks squad starts of its levels (13.40's Joy Ride: its spawns, respawns and cash bags). DistanceMinimum and
// DistanceMaximum are -1 (no limit) in every playlist of 13.40, so Core doesn't read them.
struct FFortSquadStartSearchParamData
{
    DefineUnrealStruct(FFortSquadStartSearchParamData, FortniteGame)
    DefineUProperty(FGameplayTagContainer, FilterTags)
    DefineUStructProperty(FScalableFloat, bShuffle)

    static bool IsAvailable() { return Member_FilterTags.IsAvailable() && Member_bShuffle.IsAvailable(); }
    // Core's name: the world's squad starts with every one of FilterTags, in a random order when bShuffle says so.
    TArray<AFortSquadStart*> FindSquadStarts(const UObject* WorldContextObject) const;
};

// A place for one squad in a mode's level, with a scene component for each of its players (13.40's SquadStart_BP_C has
// four) and tags for what it is and which location it belongs to.
class AFortSquadStart : public AActor
{
    DefineUnrealClass(AFortSquadStart, FortniteGame)

public:
    DefineUProperty(TArray<USceneComponent*>, PlayerStarts)
    DefineUProperty(FGameplayTagContainer, GameplayTags)

    static bool IsAvailable() { return StaticClass() && Member_PlayerStarts.IsAvailable() && Member_GameplayTags.IsAvailable(); }
    // Core's name for the build's own look-up (13.40 0x20CA700): player PlayerIndex's place, the squads' members in turn,
    // or the actor's own without components.
    void GetPlayerStart(int32_t PlayerIndex, FVector& OutLocation, FRotator& OutRotation) const;
};
