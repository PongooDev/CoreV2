#pragma once

#include "GameFramework/Actor.h"
#include "Reflection.h"

// The in-game map (Battle Royale's UIMapManagerApollo_C from 11.00). A world point's place on the map is
// world / (MapWorldScale * MapLayerSize) + 0.5 (UFortControllerComponent_MapDiscoverability, 11.00 IDB 0x...96B7260):
// MapLayerSize is the map's size in map units (896 from the native constructor, 0x...9B70A60), and MapWorldScale, the
// world units a map unit covers, is set at run time (0x...9778AA0) from the playlist's MapScaleOverride when above 0,
// otherwise the world settings' MapWorldScale (Apollo_Terrain: 290).
class AFortInGameMapManager : public AActor
{
    DefineUnrealClass(AFortInGameMapManager, FortniteGame)

public:
    DefineOptionalUProperty(int32_t, MapLayerSize)
    DefineOptionalUProperty(float, MapWorldScale)
};
