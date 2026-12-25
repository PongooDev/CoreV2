#pragma once

#include "Components/PrimitiveComponent.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameFramework/Volume.h"
#include "GameplayTagContainer.h"
#include "Math/Box.h"
#include "PhysicsEngine/BodySetup.h"
#include "Reflection.h"

class AFortPoiVolume;
class AFortPoiManager;
class ULevel;
class UWorld;

// A POI volume's overlap shape (3.0). Not in any physics scene: its own body, PoiBodyInstance, is made from the volume's
// brush in AFortPoiVolume::PostInitializeComponents, and its OverlapComponent override tests that body only.
class UFortPoiCollisionComponent : public UPrimitiveComponent
{
    DefineUnrealClass(UFortPoiCollisionComponent, FortniteGame)

public:
    DefineUStructProperty(FBodyInstance, PoiBodyInstance)
};

// A named location of the Battle Royale map (3.0; Season 3's challenges: land at, visit, dance at, eliminate at). The
// game mode's AFortPoiManager asks each one whether a pawn is inside it (UFortPoiCollisionComponent::OverlapComponent on
// the pawn's capsule) and gives the pawn its LocationTags (Athena.Location.POI.*, Athena.Location.Meta.*,
// Athena.Location.Quest.*).
class AFortPoiVolume : public AVolume
{
    DefineUnrealClass(AFortPoiVolume, FortniteGame)

public:
    // The volumes whose box diagonal is shorter than this (a config value) are the ones the manager's tick tests for
    // Visit (AFortPoiVolume::ShouldTickUpdate, 3.0 0xA04420).
    DefineUProperty(float, LargeGameVolume)
    // The volume's size as it was saved (10.0 on): its world box's diagonal, squared, as ShouldTickUpdate measures it. All 126
    // of 10.40's volumes match their brush in the server assets so (10.00's 106 and 10.31's 122 too). bIsLargeGameVolume is
    // it above VolumeThresholdForLargeGameVolume (81000000, 90 m).
    DefineOptionalUProperty(float, CurrentFortPoiVolumeSize)
    DefineUProperty(FGameplayTagContainer, LocationTags)
    DefineUProperty(UFortPoiCollisionComponent*, PoiCollisionComp)
    // 13.00 on: the calendar events the volume holds during (Season 13's water levels, "WL0" to "WL7"); none for one that
    // always does. 13.00's Fortilla is four volumes with one tag, one per range of levels, each at its own place.
    DefineOptionalUProperty(TArray<FString>, EventsEnabledDuring)
    static bool HasEventsEnabledDuring() { return Member_EventsEnabledDuring.IsAvailable(); }

    // Gives every POI volume of World that has no brush component a box where the world's own data puts it (actor tags,
    // arena cameras, streamed level names; see FortPoiVolume.cpp), so the manager's overlap tests work. Volumes that have
    // their brush (a server cook, or server assets put back into the build) are left to Epic's PostInitializeComponents,
    // and volumes the data doesn't place are logged and left shapeless. Returns the volumes it shaped. With OnlyLevel, only
    // that level's volumes, by what their own level and the quest data give.
    static int32_t RestorePoiVolumes(UWorld* World, const ULevel* OnlyLevel = nullptr);

    // Core's, 14.30: a landmark whose volume lost its landmark tag gets it back, with its discovery.
    static void RestoreLandmarkTags(UWorld* World);

    // A plot turned on in the match (ABuildingFoundation::SetDynamicFoundationEnabled) has its level: 14.00's Quinjets each land
    // on one with a quest volume in it. Its volumes are placed and listed. Until then the manager's tick passes over them
    // (14.00 0x1FFBEA0 checks for the brush component). Nothing before the match starts: HandleMatchHasStarted does those.
    static void HandleLevelShown(ULevel* Level);
    // The plot is turned off again (the calendar's: BP_CalendarDynamicPOISelect as its event ends): its volumes cover nothing
    // until HandleLevelShown. They stay on the manager's lists till the garbage collection nulls them, because its tick
    // (14.00 0x201DE60) takes a volume's tags off a pawn only as it finds the pawn outside a volume on its list.
    static void HandleLevelHidden(ULevel* Level);
    // Epic's (21.40 0x1491A1A50, from PostInitializeComponents; 14.00 0x2014F90) lists a volume that comes after
    // InitializePoiManager by its bounds, which Core's shape gives it only later. The part that is left to do then.
    void PossiblyLateRegisterWithPoiManager(AFortPoiManager* PoiManager);

    // The box RestorePoiVolumes gave it (invalid for a volume it didn't shape).
    FBox GetFallbackBox() const;
    // The volume's shape as a box: the one RestorePoiVolumes gave it, else Epic's own brush's bounds (server assets);
    // invalid for a volume with neither.
    FBox GetShapeBox() const;
    // Core's: AActor::GetActorBounds (11.00 CL-9562734 0x3034600, slot GetComponentsBoundingBox) adds up the registered
    // primitives' Bounds. A volume Core shaped has one, PoiCollisionComp, whose bounds (UFortPoiCollisionComponent keeps
    // USceneComponent::CalcBounds) are its location, the world origin without the cooked-out root, so every such volume
    // was at the origin to UFortAthenaAIBotEvaluator_SelectNextPOI's nearest-volume pick (0x124C6C0). PoiCollisionComp's
    // Bounds become the box; nothing recomputes them for a static component that doesn't move. True when the volume's
    // actor bounds hold its box.
    bool RestoreActorBounds();

    // The middle of the place Tag names: its volume's box (Epic's brush or the one RestorePoiVolumes gave it; the largest
    // volume with the tag), else the plots the world settings tag with it (9.00+). False when the map has neither.
    static bool FindTaggedLocation(UWorld* World, const FGameplayTag& Tag, FVector& OutLocation);
    // Core's: where 12.61's own volume with one of these tags stood, if that is so far from Marked, the tag's row of the quest
    // location table, that the row is wrong. For a tag that has a row but no volume in the build any more.
    static bool FindSeason12Location(const FGameplayTagContainer& Tags, const FVector& Marked, FVector& OutLocation);

    FString DescribeLocationTags() const;
};
