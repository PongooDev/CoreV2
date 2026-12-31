#pragma once

#include "GameFramework/Volume.h"
#include "GameplayTagContainer.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class ABuildingFoundation;
class AFortPoiVolume;
class UEnvQuery;
class UEnvQueryInstanceBlueprintWrapper;
class UFortAthenaLivingWorldManager;
struct FFortAthenaLivingWorldPointProviderFilterRules;

// Where the living world's creatures may appear (13.00's Lager plugin): a named place's water, valid between two water
// levels. As the playlist loads, OnCurrentPlaylistLoaded checks the level and runs EnvironmentQuery over the volume's
// bounds; OnEnvQueryFinished keeps the query's points and gave the volume to the manager as a point provider.
//
// The build keeps all of it but that last call (13.00 0xFFFF8008C9385940 ends in an unused GetWorld()), and the client
// paks have neither the volume's brush component nor its brush, so it has no place and no size.
//
// 16.00 stripped the rest: OnCurrentPlaylistLoaded (0x397EB1C) runs no query, OnEnvQueryFinished is gone, and the interface's
// GetValidLocation (0x3979B38) and IsEnabled (0x397A9D4) answer false. Core's follow 15.50's (0xD85E00, 0xD84820, 0xD85A80).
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
    // 21.40's: the volume's query over its bounds, where the build's OnCurrentPlaylistLoaded doesn't run it.
    void RunEQS();
    void OnPointProviderRegistered(AActor* PointProvider);
    // IFortAthenaLivingWorldPointProviderInterface's, which has something to say from 14.10 on.
    bool IsEnabled(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter);

    // The query's points, which GetValidLocation picks from. Unreflected: right after the last member (13.00
    // WaterLevelIndexMax, +0x2C8; 14.10 CachedGameState, +0x320).
    TArray<FVector>& GetValidPoints() const;

    bool IsForWater() const;

    // Whether IsEnabled and GetValidLocation are Core's, which know bCheckForActorDensity (the build's only log it).
    static bool ChecksActorDensity();

    static bool HookNatives();

private:
    static int32_t GetValidPointsOffset();
    static void BeginPlayHK(AFortAthenaLivingWorldVolume* This);
    static void OnEnvQueryFinishedHK(AFortAthenaLivingWorldVolume* This, void* Result);
    DECLARE_FUNCTION(execOnCurrentPlaylistLoaded);
    DECLARE_FUNCTION(execOnEnvQueryFinished);
    static bool GetValidLocationHK(void* Interface, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter, float ActorDensityComputationRadius, FVector& OutPosition, FRotator& OutRotation);
    static bool IsEnabledHK(void* Interface, const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter);
    static bool HookStrippedNatives();
    bool GetValidLocation_Implementation(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter, FVector& OutPosition, FRotator& OutRotation) const;
    bool IsEnabled_Implementation(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter) const;
    // The points PointFilter leaves, or only the first of them.
    TArray<FVector> GetFilteredPoints(const FFortAthenaLivingWorldPointProviderFilterRules& PointFilter, bool bOnlyFirst) const;
    void KeepPoints(const TArray<FVector>& Earlier);
    // Core's, for the areas of 16.00 that Core only places roughly: forest animals stay in the woods, none under water.
    void RemovePointsOutsideCountry(TArray<FVector>& Points) const;
    FBox GetPlaceBox(const TArray<AFortPoiVolume*>& PoiVolumes, const TArray<ABuildingFoundation*>& Foundations) const;
    // Points on the water in and around the volume, where Epic's query found none.
    void FindWaterPoints(TArray<FVector>& OutPoints) const;
};
