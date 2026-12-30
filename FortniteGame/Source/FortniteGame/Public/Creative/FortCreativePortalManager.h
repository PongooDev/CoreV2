#pragma once

#include "Containers/Array.h"
#include "GameFramework/Info.h"
#include "Reflection.h"

class AFortAthenaCreativePortal;
class AFortPlayerControllerAthena;
class AFortPlayerState;
class AFortVolume;
class UFortPlaylist;

// The hub's rifts (from 7.00): every rift registers with it as it begins play (RegisterPortal, 0xC1ECD0), the hub's
// own rifts as AvailablePortals; MarkPortalUsed and ReleasePortal move one between AvailablePortals and UsedPortals.
class AFortCreativePortalManager : public AInfo
{
    DefineUnrealClass(AFortCreativePortalManager, FortniteGame)
    DefineUFunction(MarkPortalUsed)
    DefineUFunction(ReleasePortal)

public:
    DefineUProperty(TArray<AFortAthenaCreativePortal*>, AllPortals)
    // 7.00 to 12.10. 12.21 (and 21.40) has neither list nor MarkPortalUsed: AllPortals alone, a player's rift is the
    // first one that isn't in use, and a released rift frees itself as its island unloads (see ClaimPortal).
    DefineUProperty(TArray<AFortAthenaCreativePortal*>, UsedPortals)
    DefineUProperty(TArray<AFortAthenaCreativePortal*>, AvailablePortals)
    static bool HasPortalLists() { return Member_UsedPortals.IsAvailable() && Member_AvailablePortals.IsAvailable(); }

    void MarkPortalUsed(AFortAthenaCreativePortal* PortalUsed);
    void ReleasePortal(AFortAthenaCreativePortal* PortalToRelease);

    // Restored (7.00 strips it with its only caller; "Out of available portals!" is left, unreferenced): a joining
    // player takes the first free rift of the hub, which shows their name and opens on their island once it loads.
    AFortAthenaCreativePortal* ClaimPortal(AFortPlayerControllerAthena* PlayerController);
    // A leaving player's rift: their island is saved, checked in and cleared, and the rift is free for the next one.
    void ReleasePlayerPortal(AFortPlayerState* PlayerState);

    static AFortCreativePortalManager* Get(const UObject* WorldContextObject);
    // Core's (-CoreCreativeBattleRoyaleIsland, the host's choice; not something Epic had): whether this server's Creative
    // is on the Battle Royale map. The hub sits in the middle of that map, so Battle Lab's levels (the platform beside the
    // map, its starts and its rifts) stand in for the hub's.
    static bool HasBattleRoyaleIsland();
    // Gives Creative's playlist Battle Lab's levels before it loads. On this server's own copy of it, as intact code streams
    // them from there (15.30 0x217F0B0, authority only); the clients follow AdditionalPlaylistLevelsStreamed.
    static void SetBattleRoyaleIslandLevels(UFortPlaylist* Playlist);
    // Once those levels are in: the island space over the whole map, and the rift to it.
    static void SpawnBattleRoyaleIsland(const UObject* WorldContextObject);
    // Whether PlotDefinition may load into Volume: the Battle Royale map's plot belongs on that island space alone, and no
    // other plot does.
    static bool CanLoadPlot(const AFortVolume* Volume, const UObject* PlotDefinition);
    static bool IsBattleRoyaleIsland(const AFortVolume* Volume);

    // Core's: what the match's hub has, once the Creative playlist has loaded (its rifts, their islands and saves).
    static void LogHub(const UObject* WorldContextObject);
};
