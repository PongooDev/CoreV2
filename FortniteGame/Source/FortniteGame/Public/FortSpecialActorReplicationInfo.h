#pragma once

#include "GameFramework/Info.h"
#include "GameplayTagContainer.h"
#include "Math/Vector2D.h"

#include <cstddef>

class APlayerState;

// What AFortSpecialActorReplicationInfo::AddActorToReplicationList takes (21.40's FSpecialActorInitData; native, not
// reflected): the actor, its unique id and category, and the icons the map and the compass draw for it. The build's own
// constructor and destructor run on it (5.40 0xECE8A0 and 0xBA5D80, from AFortAthenaExitCraftSpawner::
// RegisterSpawnerSpecialActor), so its brushes, its FText DisplayName and its StatsToTrack array are the build's own
// types, defaulted as Epic's are (RepInterval 0.5, RepIntervalDev 0.1, scales 1). The members are at 5.40's offsets, and
// the constructors of 5.41 (0xECFCD0) to 13.20 (0x243E990) write the same ones up to DisplayName; only their raw storage
// is Core's. After DisplayName the struct grew: 0x178 bytes to 7.40 (0x110A720), 0x180 by 8.51 (0x13A5F80: a float, -1,
// before StatsToTrack), 0x1A0 by 12.40 (0x1EB5880: a tag container between them). Those two are RenderDistance and
// RenderTags, by where FSpecialActorRepData's constructor (15.00 0x270AA10) puts them. There bDrawCompassIcon is the first
// of the three flags before DisplayName, then bReplicateHealth and bReplicateShield.
struct FSpecialActorInitData
{
    // The build's constructor; only where AFortSpecialActorReplicationInfo::ResolveNatives found it.
    FSpecialActorInitData();
    ~FSpecialActorInitData();
    FSpecialActorInitData(const FSpecialActorInitData&) = delete;
    FSpecialActorInitData& operator=(const FSpecialActorInitData&) = delete;

    AActor* SpecialActorRef;
    // The list's key: "<CategoryTag>_<actor name>" for every native registration (RegisterSpawnerSpecialActor's
    // "%s_%s"), which the registering actor keeps to take itself off again.
    FName UniqueID;
    FGameplayTag CategoryTag;
    APlayerState* PlayerState;
    float RepInterval;
    float RepIntervalDev;
    // FSlateBrush (0x88 bytes, its vtable first): the map's icon, then the compass's.
    alignas(8) uint8_t MinimapIconBrush[0x88];
    FVector2D MinimapScale;
    alignas(8) uint8_t CompassIconBrush[0x88];
    FVector2D CompassScale;
    // 15.00's; which flags the builds before it have here isn't known.
    bool bDrawCompassIcon;
    bool bReplicateHealth;
    bool bReplicateShield;
    // FText (0x18 bytes).
    alignas(8) uint8_t DisplayName[0x18];
    // Only where HasRenderDistance, with RenderTags (an FGameplayTagContainer) from 12.40.
    float RenderDistance;
    alignas(8) uint8_t RenderTags[0x20];
    // Room for the rest of the build's struct, StatsToTrack (TArray<FSpecialActorSingleStatData>) last, whose place moves
    // with it: the constructor writes it all, on the caller's stack. 21.40's whole struct is 0x3D0 bytes.
    alignas(8) uint8_t Rest[0x400 - 0x190];

    // As the build's constructor leaves it: -1, everywhere.
    bool HasRenderDistance() const { return RenderDistance == -1.0f; }
};
static_assert(offsetof(FSpecialActorInitData, UniqueID) == 0x8);
static_assert(offsetof(FSpecialActorInitData, CategoryTag) == 0x10);
static_assert(offsetof(FSpecialActorInitData, RepInterval) == 0x20);
static_assert(offsetof(FSpecialActorInitData, MinimapIconBrush) == 0x28);
static_assert(offsetof(FSpecialActorInitData, MinimapScale) == 0xB0);
static_assert(offsetof(FSpecialActorInitData, CompassIconBrush) == 0xB8);
static_assert(offsetof(FSpecialActorInitData, CompassScale) == 0x140);
static_assert(offsetof(FSpecialActorInitData, bDrawCompassIcon) == 0x148);
static_assert(offsetof(FSpecialActorInitData, DisplayName) == 0x150);
static_assert(offsetof(FSpecialActorInitData, RenderDistance) == 0x168);
static_assert(offsetof(FSpecialActorInitData, RenderTags) == 0x170);
static_assert(offsetof(FSpecialActorInitData, Rest) == 0x190);
static_assert(sizeof(FSpecialActorInitData) == 0x400);

// From 5.40: the game state's list of the actors every client's map and compass show wherever they are (The Getaway's
// jewel drops, carriers, van spawners and vans; AFortGameStateAthena::SpecialActorData). Its SpecialActorRepList is a
// fast array: a client's FSpecialActorRepData::PostReplicatedAdd and PreReplicatedRemove (5.40 0xEE7D40, 0xEE8230)
// broadcast the static OnSpecialActorAdded and OnSpecialActorRemoved the HUD draws the icons from.
class AFortSpecialActorReplicationInfo : public AInfo
{
    DefineUnrealClass(AFortSpecialActorReplicationInfo, FortniteGame)

public:
    // Adds the actor to the list (or finds it there) and returns its index; INDEX_NONE without an actor. 5.40 0xED2470.
    int32_t AddActorToReplicationList(const FSpecialActorInitData& InitData);
    // Takes the actor with that id off the list, so its icons go from every map and compass. 5.40 0xEEB5B0.
    void RemoveActorFromReplicationList(FName UniqueID);

    // The two above and the init data's constructor and destructor (Finder::ResolveSpecialActorReplicationLive); false
    // on builds before 5.40, which have no special actors.
    static bool ResolveNatives();
};
