#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"
#include "GameplayEffect.h"

class AFortPlayerStateAthena;
struct FRotator;
struct FVector;

// Where the dead come back, chosen on the respawn screen (Team Rumble's teammates; Marvel Takeover's
// Mutator_HydrogenRespawnAndSpectateSelect, whose default is the middle of the storm circle). 14.20 keeps the options and the
// screen (SelectRespawnOption 0x21C3520, GetDefaultRespawnTargetDataForPlayer 0x21B8D50, OnClientStartedRespawn 0x21BDC10).
// FortGameModeAthena_CalculateRespawnData (0x21B0DC0) is stripped to its check for an active mutator and answers "not mine".
class AFortAthenaMutator_RespawnAndSpectateSelect : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_RespawnAndSpectateSelect, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, bShouldBeActive)
    DefineUStructProperty(FScalableFloat, RandomRespawnRadius)
    DefineUStructProperty(FScalableFloat, RespawnHeightOffset)
    DefineUStructProperty(FScalableFloat, MinRespawnHeightAboveGround)

    static bool IsAvailable();
    // Slot is FortGameModeAthena_CalculateRespawnData's in AFortAthenaMutator's vtable, which a mode with a body of its own finds.
    static void HookCalculateRespawnData(int32_t Slot);

private:
    static uint8_t FortGameModeAthena_CalculateRespawnDataHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param);
};
