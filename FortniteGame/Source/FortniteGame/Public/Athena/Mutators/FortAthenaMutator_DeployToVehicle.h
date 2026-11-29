#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"

class AFortPlayerPawn;

// A mutator that puts a player leaving the Battle Bus on a vehicle instead of a glider (from 9.00; 9.30's Storm Chasers,
// Playlist_Race: Mutator_DeployToBaller_C, VehicleClass SurfboardVehicle_Athena_Race_C, GameplayEffectToApplyOnDeploy
// GE_AntigravGrant_C, a VehicleGravityScale modifier of the vehicle's).
//
// The pawn's parachute opening (9.30 CL-7095426 0x18E1D40, slot 0x225; BP_ForceOpenParachute's exec reaches it) asks
// the game state's mutators first (0x115B6B0, mutator slot 0x140); any answer but Ignore skips the glider. 9.00 to 9.30
// keep only this override's checks and its read of the pawn's rotation (0x120F3F0: authority, bLocalIsSkydiving and
// bIsSkydivingFromBus, GetActorRotation, OverrideReturn). The vehicle's spawn, the seating and the effect are compiled
// out, so the player fell with neither (#728).
class AFortAthenaMutator_DeployToVehicle : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_DeployToVehicle, FortniteGame)

public:
    DefineUProperty(UClass*, VehicleClass)
    DefineUProperty(UClass*, GameplayEffectToApplyOnDeploy)

    // 21.40's FortGameStateAthena_OnOpenParachute: a player skydiving from the bus gets VehicleClass at their place,
    // is seated in it (AFortAthenaVehicle::ForceSeatSinglePawn) and the vehicle gets GameplayEffectToApplyOnDeploy (9.30's member).
    // Returns EFortMutatorReturnValue (2, OverrideReturn: the glider isn't opened).
    uint8_t FortGameStateAthena_OnOpenParachute(bool bParam, AFortPlayerPawn* PlayerPawn);

    // From 9.00: the override's slot, where the build left it stripped. Nothing on builds without the mutator.
    static void HookVTables();

private:
    static uint8_t FortGameStateAthena_OnOpenParachuteHK(AFortAthenaMutator_DeployToVehicle* This, bool bParam, AFortPlayerPawn* PlayerPawn);
};
