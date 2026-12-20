#pragma once

#include "Components/ActorComponent.h"
#include "Internationalization/Text.h"
#include "Reflection.h"

// 11.00 (Chapter 2): a map POI's discovery, on its AFortPoiVolume (Apollo_LocationVolumes' FortPoi_Discoverable).
// DiscoverMinimapBitId is the POI's value in the full map's discovery mask (Apollo_Terrain_Minimap_Discoverabilty,
// sampled by MF_DiscoverabilityPOIUnpack), whose pixels of that value are the area the map reveals for it.
class UFortPoi_DiscoverableComponent : public UActorComponent
{
    DefineUnrealClass(UFortPoi_DiscoverableComponent, FortniteGame)

public:
    DefineOptionalUProperty(int32_t, DiscoverMinimapBitId)
    // The name the map shows for the POI ("Grumpy Greens" on 12.60's FortPoiVolume_UnNamed_BushFace).
    DefineOptionalUProperty(FText, PlayerFacingName)

    static bool IsAvailable() { return StaticClass() && Member_DiscoverMinimapBitId.IsAvailable(); }
    static bool HasPlayerFacingName() { return Member_PlayerFacingName.IsAvailable(); }
};
