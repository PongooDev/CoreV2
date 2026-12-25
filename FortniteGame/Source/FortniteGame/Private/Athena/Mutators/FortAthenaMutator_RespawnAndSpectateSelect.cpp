#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_RespawnAndSpectateSelect.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/Mutators/FortAthenaMutatorUtilities.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_Hydrogen.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortRespawnAndSpectateSelect, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortRespawnAndSpectateSelect)

static uint8_t (*RespawnSelectCalculateRespawnData)(AFortAthenaMutator_RespawnAndSpectateSelect* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param) = nullptr;

bool AFortAthenaMutator_RespawnAndSpectateSelect::IsAvailable()
{
    return StaticClass() && Member_bShouldBeActive.IsAvailable() && Member_RandomRespawnRadius.IsAvailable() && Member_RespawnHeightOffset.IsAvailable() && Member_MinRespawnHeightAboveGround.IsAvailable();
}

uint8_t AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_CalculateRespawnDataHK(AFortAthenaMutator_RespawnAndSpectateSelect* This, FVector* OutLocation, FRotator* OutRotation, float* OutCameraDistance, AFortPlayerStateAthena* PlayerState, void* Param)
{
    const uint8_t Result = RespawnSelectCalculateRespawnData(This, OutLocation, OutRotation, OutCameraDistance, PlayerState, Param);
#if WITH_SERVER_CODE
    // Marvel Takeover's own body (14.20 0x1310AB0) leaves the respawn to this mutator while it is active, so that nobody answered
    // and the dead came back over the place they died at, in the storm again and again. Its default option is the middle of the
    // circle (Hydrogen_StormCameraActor), which is also what 0x1310AB0 takes without this mutator. The option a player chose isn't
    // looked at: Epic's body took its RespawnTargetActor's place.
    const AFortAthenaMutator_Hydrogen* const Takeover = Result ? nullptr : AFortAthenaMutator_Hydrogen::GetCurrent(This);
    const AFortGameStateAthena* const GameState = Takeover && OutLocation && OutRotation && This->bShouldBeActive.GetValueAtLevel(0.0f) > 0.0f && This->GetWorld()
        ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(This->GetWorld()->GetGameState())) : nullptr;
    const AFortSafeZoneIndicator* const SafeZone = GameState && AFortGameStateAthena::HasSafeZoneIndicator() ? static_cast<AFortSafeZoneIndicator*>(GameState->SafeZoneIndicator) : nullptr;
    if (!SafeZone)
    {
        return Result;
    }
    const float Angle = FMath::FRand() * 2.0f * 3.1415926535897932f;
    const float Distance = This->RandomRespawnRadius.GetValueAtLevel(0.0f) * FMath::Sqrt(FMath::FRand());
    FVector Location = SafeZone->GetSafeZoneCenter();
    Location.X += Distance * FMath::Cos(Angle);
    Location.Y += Distance * FMath::Sin(Angle);
    Location.Z += This->RespawnHeightOffset.GetValueAtLevel(0.0f);
    UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight(Location, This->MinRespawnHeightAboveGround.GetValueAtLevel(0.0f), This);
    *OutLocation = Location;
    *OutRotation = FRotator(0.0f, 0.0f, 0.0f);
    UE_LOG(LogFortRespawnAndSpectateSelect, Log, TEXT("Marvel Takeover: %s respawns in the storm circle, at (%.0f, %.0f, %.0f)"), *GetNameSafe(reinterpret_cast<const UObject*>(PlayerState)), Location.X, Location.Y, Location.Z);
    // What 0x1310AB0 answers with a place.
    return 2;
#else
    return Result;
#endif
}

void AFortAthenaMutator_RespawnAndSpectateSelect::HookCalculateRespawnData(int32_t Slot)
{
#if WITH_SERVER_CODE
    UObject* const Default = IsAvailable() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default || Slot < 0 || RespawnSelectCalculateRespawnData)
    {
        return;
    }
    if (!UFortAthenaMutatorUtilities::ResolveAdjustRespawnLocationForGroundHeight())
    {
        UE_LOG(LogFortRespawnAndSpectateSelect, Warning, TEXT("Finder: UFortAthenaMutatorUtilities::AdjustRespawnLocationForGroundHeight not found, Marvel Takeover's respawns stay over the place of death"));
        return;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    RespawnSelectCalculateRespawnData = reinterpret_cast<decltype(RespawnSelectCalculateRespawnData)>(VTable[Slot]);
    Hooks::SwapVTable(L"AFortAthenaMutator_RespawnAndSpectateSelect::FortGameModeAthena_CalculateRespawnData", VTable, Slot, reinterpret_cast<void*>(&FortGameModeAthena_CalculateRespawnDataHK));
#endif
}
