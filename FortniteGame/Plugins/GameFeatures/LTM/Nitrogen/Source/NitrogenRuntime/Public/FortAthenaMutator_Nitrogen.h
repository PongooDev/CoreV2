#pragma once

#include "Athena/FortSquadStart.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "NitrogenFare.h"
#include "Reflection.h"
#include "StructArray.h"
#include "TimerManager.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/Stack.h"

class AController;
class AFortAthenaMutator_GameStartCountdown;
class AFortAthenaMutator_SynchronizedTeleport;
class AFortAthenaVehicle;
class AFortPlayerControllerAthena;
class AFortPlayerStateAthena;
class AFortTeamInfoAthena;
class ANitrogenTraversePoint;
class APlayerController;
class UNitrogenPlayerComponent;

// 13.40's order.
enum class ENitrogenGamePhase : uint8_t
{
    None,
    TeleportingPlayers,
    Active,
    Finish
};

// How many fares of one worth a location has, and how far they go at least.
struct FNitrogenFareDistanceValue
{
    DefineUnrealStruct(FNitrogenFareDistanceValue, NitrogenRuntime)
    DefineUStructProperty(FScalableFloat, FareValue)
    DefineUStructProperty(FScalableFloat, MinimumDistance)
    DefineUStructProperty(FScalableFloat, NumFares)

    static bool IsAvailable() { return Member_FareValue.IsAvailable() && Member_MinimumDistance.IsAvailable() && Member_NumFares.IsAvailable(); }
};

// The fares one location of a combination gives, by the location they go to (POIConnections, EFareGenerationMethod::POI) or by
// their distance, which is what the fares of 13.40 use (FareGenerationMethod Distance).
struct alignas(8) FNitrogenPOICombinationData
{
    uint8_t POIConnections[sizeof(FScriptArray)];
    uint8_t FareDistanceValues[sizeof(FScriptArray)];

    TStructArray<FNitrogenFareDistanceValue>& GetFareDistanceValues() { return *reinterpret_cast<TStructArray<FNitrogenFareDistanceValue>*>(FareDistanceValues); }
};
static_assert(sizeof(FNitrogenPOICombinationData) == 0x20);

// One set of locations a match can play in, by their tags. The Nitrogen.Location.Start key has the first fares.
struct FNitrogenPOICombinationMap
{
    DefineUnrealStruct(FNitrogenPOICombinationMap, NitrogenRuntime)
    using FPOICombinationMap = TMap<FGameplayTag, FNitrogenPOICombinationData>;
    DefineUStructProperty(FScalableFloat, bEnabled)
    // Read only: a TMap isn't copied, so it has no setter.
    static inline Reflection::FMemberInfo Member_POICombinationMap{ &StaticReflectionOwner, TEXT("POICombinationMap"), sizeof(FPOICombinationMap), Reflection::EMemberKind::Value };
    FPOICombinationMap& GetPOICombinationMap() const { return Reflection::AccessMember<FPOICombinationMap>(this, Member_POICombinationMap); }

    static bool IsAvailable() { return Member_bEnabled.IsAvailable() && Member_POICombinationMap.IsAvailable(); }
};

// Replicated: a squad's start, for its clients to stream in before the teleport.
struct FNitrogenSpawnData
{
    DefineUnrealStruct(FNitrogenSpawnData, NitrogenRuntime)
    DefineUProperty(uint8_t, SquadId)
    DefineUProperty(FVector, AdditionalViewpointLocation)
    DefineUProperty(AFortSquadStart*, SpawnSquadStart)

    static bool IsAvailable() { return Member_SquadId.IsAvailable() && Member_AdditionalViewpointLocation.IsAvailable() && Member_SpawnSquadStart.IsAvailable(); }
};

// Replicated, best team first: the clients' score. A new UpdateId has a team's other players told of ScoreReason (13.40
// 0x12338E0). The rest of the struct isn't replicated and nothing left in the build reads it.
struct FNitrogenTeamData
{
    DefineUnrealStruct(FNitrogenTeamData, NitrogenRuntime)
    DefineUProperty(uint32_t, UpdateId)
    DefineUProperty(ENitrogenScoreReason, ScoreReason)
    DefineUProperty(AFortPlayerStateAthena*, ScoringPlayer)
    DefineUProperty(uint8_t, TeamId)
    DefineUProperty(int32_t, TeamPlacement)
    DefineUProperty(int32_t, TeamScore)
    DefineUProperty(AFortTeamInfoAthena*, TeamInfoAthena)

    static bool IsAvailable()
    {
        return Member_UpdateId.IsAvailable() && Member_ScoreReason.IsAvailable() && Member_ScoringPlayer.IsAvailable() && Member_TeamId.IsAvailable() && Member_TeamPlacement.IsAvailable()
            && Member_TeamScore.IsAvailable() && Member_TeamInfoAthena.IsAvailable();
    }
};

// Replicated: a taxi of the mode, for the map and the compass, and when its last rider left (0 with one in it).
struct FNitrogenVehicle
{
    DefineUnrealStruct(FNitrogenVehicle, NitrogenRuntime)
    DefineUProperty(AActor*, Vehicle)
    DefineUProperty(float, PlayerlessStartServerTime)

    static bool IsAvailable() { return Member_Vehicle.IsAvailable() && Member_PlayerlessStartServerTime.IsAvailable(); }
};

// 13.40: 0x10 bytes, only RespawnSquadStart reflected. The rest is Core's reading of "Starting cooldown on [%s] since a
// player [%s] just respawned on it.": the cooldown's timer. Nothing left in the build touches it.
struct FNitrogenRespawnData
{
    AFortSquadStart* RespawnSquadStart;
    FTimerHandle CooldownTimerHandle;
};
static_assert(sizeof(FNitrogenRespawnData) == 0x10);

// 13.40's Joy Ride (Playlist_Nitrogen_*, "Buckle Up!"), an AFortAthenaMutator_GameModeBase in the game. No later build on hand
// has it, so its names come from 13.40's reflection and log strings and its flow from them and the mode's assets.
//
// What the build keeps: the clients' halves, BeginPlay (0x1229B80), the damage rules, the sort of the respawn places and the
// fall back to the squad starts in turn (FortGameModeAthena_CalculateRespawnData 0x122E110). What it doesn't, and Core
// restores so far: what follows the levels' coming in view (0x1232270 only logs and unbinds on a server), the teleport to
// the squads' starts, the countdown, the phases (HandleGroupTeleportComplete and HandleGameStartCountdownEnd run the shared
// empty function 0x9F25A0, HandlePlayerTeleportComplete 0xF50D40), the choice of a respawn place and its cooldown, and the
// taxis (FortGameStateAthena_OnClientPawnLoaded 0x122FB10 only logs "setting them up in a vehicle").
// The fares, their passengers and the score are made here, by ANitrogenFare and by the taxis' stops (ANitrogenTraversePoint).
// The win is the build's: the playlists are FirstToGoalScore, and the game mode ends the match once a team's
// CurrentTeamScore is at the goal (0x1EA0560).
// Not restored yet: the points of ramming cabs and destroying buildings, and the cash of the eliminated.
class AFortAthenaMutator_Nitrogen : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Nitrogen, NitrogenRuntime)
    DefineUFunction(HandleGameStartCountdownEnd)
    DefineUFunction(HandleGroupTeleportComplete)
    DefineUFunction(HandlePlayerTeleportComplete)
    DefineUFunction(OnRep_NitrogenGamePhase)
    DefineUFunction(OnNitrogenVehicleDestroyed)
    DefineUFunction(OnNitrogenVehicleDriverChanged)
    DefineUFunction(OnNitrogenVehiclePlayerExit)

public:
    DefineUProperty(ENitrogenGamePhase, NitrogenGamePhase)
    DefineUStructArrayProperty(FNitrogenPOICombinationMap, NitrogenPOICombinationList)
    DefineUStructArrayProperty(FNitrogenSpawnData, NitrogenSpawnInfo)
    DefineUProperty(TArray<AFortSquadStart*>, NitrogenSquadStarts)
    DefineUStructProperty(FFortSquadStartSearchParamData, SquadStartSearchParam)
    DefineUStructProperty(FFortSquadStartSearchParamData, RespawnPointSearchParam)
    DefineUStructProperty(FScalableFloat, RespawnPointCooldownDuration)
    DefineUStructProperty(FScalableFloat, MinTeleportHeightAboveGround)
    DefineUProperty(FText, TeleportingPlayersText)
    DefineUProperty(FPrimaryAssetId, NitrogenVehicleAssetId)
    DefineUProperty(UClass*, NitrogenVehicleClass)
    DefineUStructArrayProperty(FNitrogenVehicle, NitrogenVehiclesList)
    DefineUStructProperty(FScalableFloat, VehicleSpawnZOffset)
    DefineUStructProperty(FScalableFloat, NumOfExtraVehiclesToMaintain)
    DefineUProperty(FVector, VehicleOverlapCheckBoxExtent)
    DefineUProperty(FGameplayTagContainer, MatchStartVehicleCleanupTags)
    DefineUProperty(UClass*, NitrogenPlayerComponentClass)
    DefineUProperty(AFortAthenaMutator_SynchronizedTeleport*, TeleportMutator)
    DefineUProperty(AFortAthenaMutator_GameStartCountdown*, GameStartCountdownMutator)
    DefineUProperty(UClass*, NitrogenFareClass)
    DefineUStructProperty(FScalableFloat, bAllowSharedDropOffs)
    DefineUStructProperty(FScalableFloat, MinimumDistanceBetweenPickupPoints)
    DefineUStructProperty(FScalableFloat, PassengerDespawnDelay)
    DefineUStructArrayProperty(FNitrogenTeamData, SortedTeamDataByScore)
    DefineUProperty(TArray<ANitrogenTraversePoint*>, UnassignedDistanceBasedDropoffPointsArray)
    DefineUProperty(TArray<ANitrogenFare*>, CurrentFares)

    static bool IsAvailable();
    // The taxis' members, functions and AFortAthenaVehicle's own seating.
    static bool HasVehicles();
    // The fares' members and classes, and the team's score.
    static bool HasFares();

    void OnAllAdditionalPlaylistLevelsVisible();
    void OnGamePhaseChanged(uint8_t NewPhase);
    void HandlePlayerTeleportComplete(AFortPlayerStateAthena* PlayerState);
    void HandleGroupTeleportComplete();
    void HandleGameStartCountdownEnd();
    // The server's half of FortGameStateAthena_OnClientPawnLoaded: a player whose new pawn their client has loaded gets a taxi.
    void SetUpPlayerInVehicle(AController* Controller);
    void OnNitrogenVehicleDestroyed(AActor* VehicleDestroyed);
    // 21.40's AFortAthenaMutator::HandleInitNewPlayer: the player's UNitrogenPlayerComponent. The game mode's own loop isn't
    // in the build (see AFortAthenaMutator_ExternalEmote), so AFortGameModeZone::Login calls it for each of the mode's mutators.
    void HandleInitNewPlayer(APlayerController* NewPlayer);
    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);

    // Core's names, for the fares and the stops.
    static AFortPlayerStateAthena* GetDriverOf(const AFortAthenaVehicle* Vehicle);
    static AFortAthenaVehicle* GetVehicleDrivenBy(AFortPlayerStateAthena* PlayerState);
    ANitrogenFare* FindWaitingFareAt(const ANitrogenTraversePoint* PickUpPoint) const;
    ANitrogenFare* FindFareIn(const AFortAthenaVehicle* Vehicle) const;
    void OnFareDelivered(ANitrogenFare* Fare);
    void AddTeamScore(AFortPlayerStateAthena* PlayerState, int32_t Points, ENitrogenScoreReason Reason);
    // Hides a drop-off no fare under way goes to.
    void ReleaseDropOffPoint(ANitrogenTraversePoint* DropOffPoint);

    // Swaps the stripped virtuals and gives the stripped UFunctions their own natives. Nothing on a build without the mode.
    static void HookVTables();

private:
    DECLARE_FUNCTION(execHandleGameStartCountdownEnd);
    DECLARE_FUNCTION(execHandleGroupTeleportComplete);
    DECLARE_FUNCTION(execHandlePlayerTeleportComplete);
    DECLARE_FUNCTION(execOnNitrogenVehicleDestroyed);
    DECLARE_FUNCTION(execOnNitrogenVehicleRidersChanged);
    static void BeginPlayHK(AFortAthenaMutator_Nitrogen* This);
    static void OnGamePhaseChangedHK(AFortAthenaMutator_Nitrogen* This, uint8_t NewPhase);
    static uint8_t CalculateRespawnDataHK(AFortAthenaMutator_Nitrogen* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param);
    static uint8_t OnClientPawnLoadedHK(AFortAthenaMutator_Nitrogen* This, AController* Controller);
    static uint8_t HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_Nitrogen* This, void* GameMode, AFortPlayerControllerAthena* PlayerController);

    // Unreflected: 13.40 +0xE50, read from CalculateRespawnData's own sort of it. Null where it wasn't found.
    TArray<FNitrogenRespawnData>* GetNitrogenRespawnInfo() const;
    // Core's names for the steps of the flow.
    void SelectPOICombination();
    void BeginTeleportingPlayers();
    void SetNitrogenGamePhase(ENitrogenGamePhase NewPhase);
    void StartRespawnCooldown(AFortSquadStart* SquadStart);
    void OnRespawnCooldownEnd(AFortSquadStart* SquadStart);
    void LoadNitrogenVehicleClass();
    void CleanUpVehiclesAtMatchStart();
    AFortAthenaVehicle* SpawnNitrogenVehicle(const FVector& Location, float Yaw);
    // The mode's own taxi with nobody in it that stands within VehicleOverlapCheckBoxExtent of the place.
    AFortAthenaVehicle* FindPlayerlessVehicleAt(const FVector& Location) const;
    void UpdatePlayerlessVehicles();
    void OnVehicleRidersChanged();
    void SetUpTeamData();
    void CreateFares();
    ANitrogenFare* CreateFare(const FGameplayTag& Location, int32_t DistanceThresholdIndex);
    FNitrogenTeamData* FindOrAddTeamData(AFortPlayerStateAthena* PlayerState);
};
