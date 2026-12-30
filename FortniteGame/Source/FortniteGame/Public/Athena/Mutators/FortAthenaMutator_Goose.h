#pragma once

#include "Containers/Array.h"
#include "Engine/NetSerialization.h"
#include "GameFramework/Info.h"
#include "GameplayEffect.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"
#include "UObject/Class.h"

class AController;
class AFortAthenaVehicle;
class AFortPlayerPawnAthena;
class UClass;
struct FGoosePickupSpawnInfo;

// One squad's planes (SquadInfoArray's items): its players, and how many planes it has left. The game's
// IsRespawningAllowed for the mode (slot 0xE5, 8.40 0xFDD560) is PlanesRemaining > 0, and the HUD's plane counter
// (UGooseWidgetBase's OnUpdateNumberOfPlanes) shows the replicated value.
struct FPlaneSquadInfo : public FFastArraySerializerItem
{
    DefineMovedUnrealStruct(FPlaneSquadInfo, GooseRuntime, FortniteGame)
    DefineUProperty(uint8_t, SquadId)
    DefineUProperty(int32_t, PlanesRemaining)
};

struct FPlaneSquadInfoArray : public FFastArraySerializer
{
    DefineMovedUnrealStruct(FPlaneSquadInfoArray, GooseRuntime, FortniteGame)
    DefineUStructArrayProperty(FPlaneSquadInfo, SquadData)
    static ptrdiff_t SquadDataOffset() { return Member_SquadData.IsAvailable() ? Member_SquadData.GetOffsetChecked() : -1; }
};

// Air Royale's mutator (8.40; Playlist_Goose_*'s Mutator_Goose_C). The playlist has no Battle Bus: at the aircraft
// phase each squad is put in an X-4 Stormwing (VehicleClass, LTMFerretVehicle_C) high over the island, and a squad
// respawns in a plane while it has lives (NumberOfPlanesPerSquad).
//
// What 8.40 (CL-6005771) keeps of it, all native: BeginPlay (0xFD1F00) binds OnGamePhaseChanged to the game state's
// GamePhaseChanged and OnPlaylistLoaded to its OnCurrentPlaylistLoaded; the game mode's tick (0xF3CC20 -> slot 0xCD,
// 0xFDA770) adds every player controller to its squad's SquadInfoArray entry; the aircraft phase (OnGamePhaseChanged,
// 0xFE7900) starts the pickup timer (HowOftenToUpdatePickupCount, 0xFF5D80) and restarts every squad's players;
// ChoosePlayerStart gives a player their squad's plane (slot 0xE2, 0xFDA110); the game state's
// HandlePlacePlayersInAircraft is answered (slot 0x11C, nobody boards a bus); and the game state's OnClientPawnLoaded
// (slot 0x113, 0xFDD6A0) seats a new pawn in its squad's plane (SeatPlayer, 0xFEDF90: the squad's plane, else a
// sleeping one, else a new one; teleported into the sky and entered). IsRespawningAllowed (slot 0xE5) is the squad's
// PlanesRemaining, OnVehicleDied gives a squad with lives left another plane, OnVehicleStolen gives the robbed squad one.
//
// What it doesn't have is SpawnPlane (Core's name, 21.40 names none; 0xFF2460): the build keeps only its loop over
// SpawnedVehicles for the asleep plane furthest along X, and returns null. So no plane was ever spawned:
// OnPlaylistLoaded parked none, SeatPlayer found none ("How did we get here?!") and left the pawn on the ground, and a
// respawn had no plane either.
//
// 14.30 moved it to the GooseRuntime module, with the planes' height (PlaneSpawnZHeight) and spacing
// (PlaneSpawnOffsetFromPreviouslySpawnedPlane) as settings. 15.10 (CL-15014719) no longer reflects OnPlaylistLoaded and
// OnGamePhaseChanged: they are overrides of the mutator base's (0xF6A150, slot 0x1D6; 0xF699F0, slot 0x1D4). SpawnPlane
// (0xF6B220) is as stripped as before, and of the pickup timer's spawn (0xF6B3A0) not even the call is left. 15.20
// (CL-15070882) has no SeatPlayer any more either: nobody was put in a plane.
class AFortAthenaMutator_Goose : public AInfo
{
    DefineMovedUnrealClass(AFortAthenaMutator_Goose, GooseRuntime, FortniteGame)
    DefineUFunction(OnVehicleDied)
    DefineUFunction(OnVehicleStolen)
    DefineUFunction(OnPawnDied)

public:
    DefineOptionalUProperty(FVector, PlaneSpawnLocation)
    // From 14.30, in PlaneSpawnLocation's place.
    DefineUStructProperty(FScalableFloat, PlaneSpawnZHeight)
    DefineOptionalUProperty(FVector, PlaneSpawnOffsetFromPreviouslySpawnedPlane)
    DefineUStructProperty(FScalableFloat, InitialNumOfSleepingPlanes)
    DefineUStructProperty(FScalableFloat, HowOftenToUpdatePickupCount)
    DefineUStructProperty(FScalableFloat, MaxNumOfAlivePickups)
    DefineOptionalUProperty(UClass*, PickupClass)
    DefineUProperty(UClass*, VehicleClass)
    // What SeatPlayer reads (14.30+).
    DefineUStructProperty(FScalableFloat, InitialRadius)
    DefineUStructProperty(FScalableFloat, PlaneSpawnHeight)
    DefineUStructProperty(FScalableFloat, PlaneSkyCapOffset)
    DefineUStructProperty(FScalableFloat, PlaneSpawnStormRadiusMultiplier)
    DefineUStructProperty(FScalableFloat, GroundTestValue)
    DefineUStructProperty(FScalableFloat, bPlayerImmuneToStormDamageEnabled)
    DefineOptionalUProperty(UClass*, ImmuneToStormDamageEffect)
    DefineUProperty(TArray<AFortAthenaVehicle*>, SpawnedVehicles)
    DefineUStructProperty(FPlaneSquadInfoArray, SquadInfoArray)
    static bool HasPlaneSpawning()
    {
        // 8.40's shape: OnVehicleStolen(uint8 OldID, uint8 NewID), as the vehicle's OnVehicleSquadChanged sends it. 7.30 to
        // 8.30 have the mutator while Air Royale was being made (8.30's takes int32 squad ids); no playlist of theirs uses it.
        UFunction* Stolen = StaticClass() ? FindStaticFunction_OnVehicleStolen() : nullptr;
        return Stolen && Stolen->ParmsSize == 2 && (Member_PlaneSpawnLocation.IsAvailable() || Member_PlaneSpawnZHeight.IsAvailable()) && Member_VehicleClass.IsAvailable() && Member_SpawnedVehicles.IsAvailable()
            && FindStaticFunction_OnVehicleDied();
    }

    // A new plane for the mutator, asleep in the row at PlaneSpawnLocation (130000 up; PlaneSpawnZHeight from 14.30), its death and squad change bound
    // to OnVehicleDied and OnVehicleStolen, in SpawnedVehicles. SeatPlayer teleports it into the sky when it seats a
    // squad in it.
    AFortAthenaVehicle* SpawnPlane();

    // 15.10's body (0xF6AAD0): Controller's pawn goes into its squad's plane, else one without a squad, else a new one. A
    // plane nobody sat in yet is first put in the sky (GetSpawnLocation).
    void SeatPlayer(AController* Controller);
    // Where a plane starts (15.10 0xF65670, Core's name): over a random point near the storm's centre whose ground is
    // well below, the wider the more seats have failed (Attempt); from the sixth on over the centre, at any height. It
    // faces the centre.
    FVector GetSpawnLocation(int32_t Attempt, FRotator& OutRotation);

    // From 8.40: SpawnPlane at the build's four calls to the stripped body (OnPlaylistLoaded, SeatPlayer,
    // OnVehicleDied, OnVehicleStolen), and the pickup timer's stripped spawn (AAthenaGoosePickup::SpawnGoosePickup).
    // Nothing on builds without Air Royale.
    static void HookNatives();

private:
    // Core's, for builds without PlaneSpawnOffsetFromPreviouslySpawnedPlane: how far apart the sleeping planes are parked
    // along X. They keep only the search for the furthest one (from PlaneSpawnLocation), not the step past it.
    static constexpr float SleepingPlaneSpacing = 1500.0f;

    static AFortAthenaVehicle* SpawnPlaneCall(AFortAthenaMutator_Goose* This);

    // 15.20 0xEC3350: a player's client has their pawn. The build's does all but its last step, SeatPlayer.
    using FOnClientPawnLoaded = uint8_t (*)(AFortAthenaMutator_Goose* This, AController* Controller);
    static inline FOnClientPawnLoaded OnClientPawnLoadedOG = nullptr;
    static uint8_t FortGameStateAthena_OnClientPawnLoadedHK(AFortAthenaMutator_Goose* This, AController* Controller);
    static void HookSeatPlayer(int32_t ClientPawnLoadedIndex, uintptr_t InGetPlaneForSquad, uintptr_t InSetSquadId);
    using FGetPlaneForSquad = AFortAthenaVehicle* (*)(AFortAthenaMutator_Goose* This, int32_t SquadId);
    static inline FGetPlaneForSquad GetPlaneForSquad = nullptr;
    // The vehicle's: broadcasts OnVehicleSquadChanged.
    using FSetSquadId = void (*)(AFortAthenaVehicle* Vehicle, uint8_t SquadId);
    static inline FSetSquadId SetSquadId = nullptr;

    // 15.10's pickup timer (0xF6B3A0) works out where the next floating upgrade goes (0xF67D30, Core's name
    // GetPickupSpawnInfo) and then only asks for the world: the spawn after it is gone with its call. So the spawn is made
    // at the call that fills the info in. Nothing adds to SpawnedPickups any more either, so the timer's own check of
    // MaxNumOfAlivePickups never holds; the upgrades in the world are counted instead.
    using FGetPickupSpawnInfo = FGoosePickupSpawnInfo* (*)(AFortAthenaMutator_Goose* This, FGoosePickupSpawnInfo* OutInfo);
    static inline FGetPickupSpawnInfo GetPickupSpawnInfo = nullptr;
    static FGoosePickupSpawnInfo* GetPickupSpawnInfoCall(AFortAthenaMutator_Goose* This, FGoosePickupSpawnInfo* OutInfo);

    // A seated player died (SeatPlayer, 0xFEDF90, binds it to each pawn's OnFortPlayerDied). 8.40 keeps only the
    // null check's log (0xFE9AB0); nothing else in the build lowers a squad's PlanesRemaining, so a squad never ran
    // out of planes (#617). Core's reading of the mode: their squad loses a plane. The pawn's death has
    // reached its controller first (the broadcast comes after, 0xFAD7FD), so the respawn it was given stands; with
    // none left, IsRespawningAllowed says no from then on, and OnVehicleDied eliminates a member still waiting to
    // respawn when the squad's last plane goes.
    //
    // 15.10's body (0xF69EB0) takes the plane's gun off the pawn and still leaves the squad's planes alone: it runs first
    // (NativeOnPawnDied), then the squad loses its plane.
    void OnPawnDied(AFortPlayerPawnAthena* PlayerPawn);
    using FOnPawnDied = void (*)(AFortAthenaMutator_Goose* This, AFortPlayerPawnAthena* PlayerPawn);
    static inline FOnPawnDied NativeOnPawnDied = nullptr;
    DECLARE_FUNCTION(execOnPawnDied);
    static void HookOnPawnDied();

    // OnVehicleDied's last step (15.10 0xF6A280): a member still waiting to respawn when the squad's last plane goes is told
    // (ClientNotifyAbortRespawn) and leaves the match by AFortGameModeAthena::CleanupLatePlayerRespawnAttempt, whose body
    // 8.51 still has; later builds call the shared empty function (15.10 at 0xF6A94D).
    static void HookOnVehicleDied();
};
