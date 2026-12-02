#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "UObject/Object.h"

class ABuildingFoundation;
class AFortAthenaMutator_Bots;
class AFortGameModeAthena;
class AFortGameStateAthena;
class AFortPoiVolume;

// 11.00's FCachedPOIVolumeLocations (0x20): a POI volume and the places its FindLocationsAroundPOIQuery sampled in it.
// The bus drop (CL-9562734 0x13BF280) takes the next sampled place, or the volume's own location without one.
struct FCachedPOIVolumeLocations
{
    AFortPoiVolume* POIVolume;
    TArray<FVector> Locations;
    int32_t NextLocationIndex;
    int32_t Pad;
};

// The game mode's player bot manager (8.20+; 10.40's Phoebe subclass is BP_PhoebeManager_C). Its constructor (10.40
// CL-9380822 0x128FE90) registers its UpdatePrePhysics/UpdatePostPhysics tick functions with the level it is in, so it
// is made with the game mode as its outer. SpawnBot (0x12B1C50) refuses to configure a bot without CachedGameMode or
// CachedBotMutator.
class UFortServerBotManagerAthena : public UObject
{
    DefineUnrealClass(UFortServerBotManagerAthena, FortniteGame)

public:
    DefineUProperty(AFortGameModeAthena*, CachedGameMode)
    DefineUProperty(AFortGameStateAthena*, CachedGameState)
    DefineUProperty(AFortAthenaMutator_Bots*, CachedBotMutator)
    // 11.00+: where a player bot can be dropped from the bus. With POI volume places, the drop is picked from the
    // BattleBusTagQueryPOIList entries' ValidPOIVolumeList; without any, from a random foundation, which is removed so
    // no two bots get the same one (CL-9562734 0x13C35A0).
    DefineUProperty(TArray<FCachedPOIVolumeLocations>, CachedValidPOIVolumeLocations)
    DefineUProperty(TArray<ABuildingFoundation*>, CachedBuildingFoundations)
    static bool IsAvailable() { return StaticClass() && Member_CachedGameMode.IsAvailable() && Member_CachedGameState.IsAvailable() && Member_CachedBotMutator.IsAvailable(); }
    static bool HasBusDropCaches() { return Member_CachedValidPOIVolumeLocations.IsAvailable() && Member_CachedBuildingFoundations.IsAvailable(); }

    // The bots mutator the manager serves, and the places its bots drop at (12.41 CL-12905909 0x1999D5F0 from
    // AFortAthenaMutator_Bots::BeginPlay; in 11.00 the stripped CreateServerBotManager call took its place).
    void SetBotMutator(AFortAthenaMutator_Bots* InBotMutator);

    // 21.40's UAthenaAIServicePlayerBots::CheckForBotBrainActivation (11.00: stripped with every write of
    // bCanActivateBotsBrain, +0x3D0, which only the constructor clears): sets bCanActivateBotsBrain and starts the
    // behavior tree of each bot already configured. Without it no bot's tree ever ran: the configure step's start
    // (Natives::AFortAthenaAIBotController_StartBehaviorTree) skips it while the flag is off, so bots stood still, cheat
    // spawned or not, and never jumped off the bus. Once set, bots configured later start theirs in the configure step.
    void CheckForBotBrainActivation();
    bool CanActivateBotsBrain() const;

private:
    void CacheBusDropFoundations();
};
