#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "GameplayEffect.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AController;
class AFortPlayerStateAthena;

// One team's respawn wave (12.40+; 12.50 0x20 bytes). 12.50 reflects only ReplicatedTimeStamp (+8) and PlayerStates
// (+0x10); Team (+0) and TimeStamp (+4) are unreflected, as OnRep_WaveDataArray (0x1AD9CD0) reads them: it copies
// ReplicatedTimeStamp to TimeStamp and gives a Team of 0xFF (the constructor's) the first player state's team.
struct FFortAthenaMutator_RespawnWaveTeamData
{
    DefineUnrealStruct(FFortAthenaMutator_RespawnWaveTeamData, FortniteGame)
    // The wave's launch, in the server's world time.
    DefineUProperty(float, ReplicatedTimeStamp)
    DefineUProperty(TArray<TWeakObjectPtr<AFortPlayerStateAthena>>, PlayerStates)

public:
    // The unreflected members ahead of ReplicatedTimeStamp, where 12.50 has them (Team, then TimeStamp just before it).
    // Null when they are, else what differs (expected and found), for the install's warning.
    static const wchar_t* FindLayoutMismatch();
    uint8_t& Team() const { return *reinterpret_cast<uint8_t*>(const_cast<FFortAthenaMutator_RespawnWaveTeamData*>(this)); }
    float& TimeStamp() const { return *(&GetMember_ReplicatedTimeStamp() - 1); }
};

// Respawn waves (12.40+; 12.50's Operation: Payload, Mutator_UraniumRespawnWave_C, and Mutator_InfiltrationRespawnWave_C,
// which overrides GetWaveTime): a team's dead respawn together. 12.50 keeps the client half (OnRep_WaveDataArray,
// GetNextWavePlayerCount/States and GetTimeUntilNextWave for the Uranium_WaveRespawn HUD) and GetWaveTime_Implementation
// (slot 0x195, 0x1AD4930: DefaultWaveTime at level 0); FortGameStateAthena_GetRespawnTimeOverride (12.50 slot 0x16C) is
// the shared return-0 stub and OnWaveLaunched's exec the shared empty one (0x752DE0). Both are stripped in 21.40 too
// (0x149378130, 0x149386F20; 3 bytes each), so Core's bodies are best guesses, modelled on
// AFortAthenaMutator_CreativeRespawnWave's intact override (12.50 0x1AA4100).
class AFortAthenaMutator_RespawnWave : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_RespawnWave, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, DefaultWaveTime)
    DefineUStructArrayProperty(FFortAthenaMutator_RespawnWaveTeamData, WaveDataArray)
    DefineUFunction(GetWaveTime)
    DefineUFunction(OnWaveLaunched)

    // Null when everything the restore needs is there, else what is missing (expected and found), for the install's warning.
    static const wchar_t* FindMissingRequirement();

    // 21.40's NextWaveTimerHandle (after WaveDataArray: 0x410, 0x420), which 12.50 doesn't reflect: its class
    // (Z_Construct params 0x7908298..0x7908398) registers DefaultWaveTime 0x268, WaveTeamImbalanceTimeMultiplier 0x288,
    // OnWaveDataChanged 0x2A8 and WaveDataArray 0x2B8 in 0x2D0 bytes, so the handle is the last 8, at WaveDataArray + 0x10.
    // Only read where the class ends there (FindMissingRequirement).
    FTimerHandle& NextWaveTimerHandle() const;

    // 21.40's (private there): AFortGameStateAthena's respawn time (12.50 0x196A3C0, which the death report, the pawn's
    // death handler and the controller's respawn timer all read) asks each mutator in turn; 2 ends the loop with
    // OutRespawnTime.
    uint8_t FortGameStateAthena_GetRespawnTimeOverride(const AController& Controller, float& OutRespawnTime);
    // 21.40's: the BlueprintNativeEvent, through ProcessEvent so a Blueprint's override answers. -1 when it can't be asked.
    float GetWaveTime(uint8_t Team);
    // 21.40's: NextWaveTimerHandle's target. The waves whose time has come are gone, and the timer is set for the next.
    void OnWaveLaunched();

    static void HookVTables();

private:
    DECLARE_FUNCTION(execOnWaveLaunched);
    static uint8_t GetRespawnTimeOverrideHK(AFortAthenaMutator_RespawnWave* This, const AController* Controller, float* OutRespawnTime);
    // Core's name: NextWaveTimerHandle for the earliest wave still to launch, or cleared without one.
    void SetNextWaveTimer(float Now);
};
