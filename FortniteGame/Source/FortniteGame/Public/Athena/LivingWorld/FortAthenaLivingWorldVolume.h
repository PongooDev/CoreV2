#pragma once

#include "GameFramework/Volume.h"
#include "GameplayTagContainer.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class ABuildingFoundation;
class AFortPoiVolume;
class UEnvQuery;
class UFortAthenaLivingWorldManager;
struct FFortAthenaLivingWorldPointProviderFilterRules;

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
    DefineUFunction(OnPointProviderRegistered)

public:
    DefineUProperty(FGameplayTagContainer, FiltersTags)
    // From 14.10: no creatures here with a place of these tags this near (14.10's machines by a Quinjet's landing site).
    DefineUProperty(FGameplayTagQuery, DeactivationTagsQuery)
    DefineUProperty(float, DeactivationTagsRange)
    DefineUProperty(UEnvQuery*, EnvironmentQuery)
    // From 14.10: IsEnabled (0x12B91B0) says no without it.
    DefineOptionalUProperty(UObject*, CachedGameState)
    DefineUStructProperty(FScalableFloat, WaterLevelIndexMin)
    DefineUStructProperty(FScalableFloat, WaterLevelIndexMax)

    // Gives the volume the shape its cooked-out brush had, as far as the world tells: the boxes of the POI volumes with
    // its tag (PoiVolumes, the world's, which Core places), those of its own water levels, or in them the plot
    // it is named after (Foundations, the world's). A place without a POI volume: the plot named as its tag, or its tag's
    // row of the quest location table. False when it has no place.
    bool RestoreBrush(const TArray<AFortPoiVolume*>& PoiVolumes, const TArray<ABuildingFoundation*>& Foundations);
    // Epic's binds the game state's OnCurrentPlaylistLoaded (stripped to its Super call). The manager hands that on here
    // (PlaceVolumes), so this tells it of a volume whose level streams in once the playlist has loaded.
    void BeginPlay();
    void OnEnvQueryFinished(void* Result);
    void OnPointProviderRegistered(AActor* PointProvider);
    // IFortAthenaLivingWorldPointProviderInterface's, which has something to say from 14.10 on.
    bool IsEnabled(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter);

    // The query's points, which GetValidLocation picks from. Unreflected: right after the last member (13.00
    // WaterLevelIndexMax, +0x2C8; 14.10 CachedGameState, +0x320).
    TArray<FVector>& GetValidPoints() const;

    bool IsForWater() const;

    static bool HookNatives();

private:
    static int32_t GetValidPointsOffset();
    static void BeginPlayHK(AFortAthenaLivingWorldVolume* This);
    static void OnEnvQueryFinishedHK(AFortAthenaLivingWorldVolume* This, void* Result);
    FBox GetPlaceBox(const TArray<AFortPoiVolume*>& PoiVolumes, const TArray<ABuildingFoundation*>& Foundations) const;
    // Points on the water in and around the volume, where Epic's query found none.
    void FindWaterPoints(TArray<FVector>& OutPoints) const;
};
