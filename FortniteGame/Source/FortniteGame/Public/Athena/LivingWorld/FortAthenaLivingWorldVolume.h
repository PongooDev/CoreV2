#pragma once

#include "GameFramework/Volume.h"
#include "GameplayTagContainer.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortPoiVolume;
class UFortAthenaLivingWorldManager;

// Where the living world's creatures may appear (13.00's Lager plugin): a named place's water, valid between two water
// levels. As the playlist loads, OnCurrentPlaylistLoaded checks the level and runs EnvironmentQuery over the volume's
// bounds; OnEnvQueryFinished keeps the query's points and gave the volume to the manager as a point provider.
//
// The build keeps all of it but that last call (13.00 0xFFFF8008C9385940 ends in an unused GetWorld()), and the client
// paks have neither the volume's brush component nor its brush, so it has no place and no size.
class AFortAthenaLivingWorldVolume : public AVolume
{
    DefineUnrealClass(AFortAthenaLivingWorldVolume, LagerRuntime)
    DefineUFunction(OnCurrentPlaylistLoaded)

public:
    DefineUProperty(FGameplayTagContainer, FiltersTags)
    DefineUStructProperty(FScalableFloat, WaterLevelIndexMin)
    DefineUStructProperty(FScalableFloat, WaterLevelIndexMax)

    // Gives the volume the shape its cooked-out brush had, as far as the world tells: the boxes of the POI volumes with
    // its tag (PoiVolumes, the world's, which Core places), those of its own water levels. False when no such volume has a place.
    bool RestoreBrush(const TArray<AFortPoiVolume*>& PoiVolumes);
    void OnEnvQueryFinished(void* Result);

    // The query's points, which GetValidLocation picks from. Unreflected: right after WaterLevelIndexMax (13.00 +0x2C8).
    TArray<FVector>& GetValidPoints() const;

    static bool HookNatives();

private:
    static void OnEnvQueryFinishedHK(AFortAthenaLivingWorldVolume* This, void* Result);
    FBox GetPlaceBox(const TArray<AFortPoiVolume*>& PoiVolumes) const;
    // Points on the water in and around the volume, where Epic's query found none.
    void FindWaterPoints(TArray<FVector>& OutPoints) const;
};
