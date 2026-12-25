#pragma once

#include "Components/ActorComponent.h"
#include "Internationalization/Text.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/NameTypes.h"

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

    // The hidden quest that keeps the discovery, and its objective.
    // QuestPartOf isn't an optional one: that reads and writes a copy, and Core's TAssetPtr has no room for 1.10's longer path.
    DefineUProperty(TAssetPtr<UObject>, QuestPartOf)
    DefineOptionalUProperty(FName, QuestObjectiveBackendName)
    static bool HasQuestObjective() { return Member_QuestPartOf.IsAvailable() && Member_QuestObjectiveBackendName.IsAvailable(); }

    static bool IsAvailable() { return StaticClass() && Member_DiscoverMinimapBitId.IsAvailable(); }
    static bool HasPlayerFacingName() { return Member_PlayerFacingName.IsAvailable(); }
};
