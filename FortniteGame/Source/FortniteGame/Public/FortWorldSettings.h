#pragma once

#include "Containers/Array.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "StructArray.h"

// One plot of the map, as the world settings list it (3.1+): the foundation actor's name and place, and from 9.00 the
// location tags the map's POIs are tied to (11.00's Apollo_Terrain: LF_Athena_POI_5x14_2 carries
// Athena.Location.Biome.Swamp, BuildingFoundation5x54 Athena.Location.POI.PleasantPark). Names repeat across the
// sublevels the plots are in, so a plot is the name at that place.
struct FBuildingFoundationStreamingData
{
    DefineUnrealStruct(FBuildingFoundationStreamingData, FortniteGame)
    DefineUProperty(FName, FoundationName)
    DefineUProperty(FVector, FoundationLocation)
    DefineUProperty(FGameplayTagContainer, GameplayTags)

public:
    static bool HasGameplayTags() { return StaticStruct() && Member_GameplayTags.IsAvailable(); }
};

class AFortWorldSettings : public AWorldSettings
{
    DefineUnrealClass(AFortWorldSettings, FortniteGame)

public:
    DefineUProperty(TArray<int32_t>, WorldCells)
    DefineUProperty(FVector, WorldCellsOrigin)
    DefineUStructArrayProperty(FBuildingFoundationStreamingData, BuildingFoundationStreamingData)
    // The world units a unit of the in-game map covers, unless the playlist overrides it (AFortInGameMapManager).
    DefineOptionalUProperty(float, MapWorldScale)

    static bool HasBuildingFoundationTags() { return StaticClass() && Member_BuildingFoundationStreamingData.IsAvailable() && FBuildingFoundationStreamingData::HasGameplayTags(); }
};
