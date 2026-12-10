#include "pch.h"
#include "Missions/FortMissionStormSafeZone.h"
#include "Athena/FortGameModeAthena.h"
#include "Building/BuildingActor.h"
#include "Finder.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Log.h"
#include "ReflectionParams.h"
#include "Pawns/FortPlayerPawn.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortMission, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMission)

DEFINE_LOG_CATEGORY_STATIC(LogFortStormShield, Log, All);

void AFortMissionStormSafeZone::SetSafeZoneRadius(const float InRadius)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority)
    {
        return;
    }
    FlushNetDormancy();
    SafeZoneRadius = InRadius;
    // The server's own mesh and Blueprint follow the radius as a client's do.
    OnRep_ZoneRadius();
#endif
}

void AFortMissionStormSafeZone::OnRep_ZoneRadius()
{
    Reflection::FParams Params(StaticFunction_OnRep_ZoneRadius());
    Params.Call(this);
}

void AFortMissionStormSafeZone::OnPlayerPlacedBuildingActorInRadius(const ABuildingActor* BuildingPlaced, const AFortPlayerPawn* ByPlayer)
{
    Reflection::FParams Params(StaticFunction_OnPlayerPlacedBuildingActorInRadius());
    Params.Set(L"BuildingPlaced", BuildingPlaced);
    Params.Set(L"ByPlayer", ByPlayer);
    Params.Call(this);
}

void AFortMissionStormSafeZone::NotifyPlayerPlacedBuildingActor(ABuildingActor* BuildingPlaced, AFortPlayerPawn* ByPlayer)
{
#if WITH_SERVER_CODE
    // Best guess. No code of 8.20 to 11.20 fires OnPlayerPlacedBuildingActorInRadius (11.20: its FName static is read only
    // by its initialiser) and the 21.40 PDB names no caller; the server half of player building
    // (ServerCreateBuildingActor_Implementation) is stripped with it, so Core calls it where Core places a player's piece.
    // "In radius": within SafeZoneRadius of the zone's location, as a sphere (the zone's mesh is scaled from that radius,
    // GetConvertedSafeZoneRadius = SafeZoneRadius * RadiusToWorldScaleConversion, 11.20 0x1BC6D00).
    // Save the World only: Battle Royale and Creative have no storm safe zones, and the actor search below would run for
    // every piece placed there.
    if (!BuildingPlaced || !FindStaticFunction_OnPlayerPlacedBuildingActorInRadius() || !HasSafeZoneRadius() || !BuildingPlaced->GetRootComponent()
        || AFortGameModeAthena::GetCurrent(BuildingPlaced))
    {
        return;
    }
    const FVector Location = BuildingPlaced->GetTransform().GetLocation();
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(BuildingPlaced, StaticClass()))
    {
        AFortMissionStormSafeZone* SafeZone = static_cast<AFortMissionStormSafeZone*>(Actor);
        if (!SafeZone || SafeZone->Role != ROLE_Authority || !SafeZone->GetRootComponent() || SafeZone->SafeZoneRadius <= 0.0f)
        {
            continue;
        }
        if (FVector::DistSquared(SafeZone->GetTransform().GetLocation(), Location) > SafeZone->SafeZoneRadius * SafeZone->SafeZoneRadius)
        {
            continue;
        }
        UE_LOG(LogFortStormShield, Log, TEXT("OnPlayerPlacedBuildingActorInRadius: %s was built inside %s (radius %.0f)"), *BuildingPlaced->GetName(), *SafeZone->GetName(), SafeZone->SafeZoneRadius);
        SafeZone->OnPlayerPlacedBuildingActorInRadius(BuildingPlaced, ByPlayer);
    }
#endif
}

DEFINE_FUNCTION(AFortMissionStormSafeZone::execSetSafeZoneRadius)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_InRadius);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortMissionStormSafeZone*>(Context)->SetSafeZoneRadius(Z_Param_InRadius);
    P_NATIVE_END;
}

void AFortMissionStormSafeZone::HookNatives()
{
    // 9.00 (CL-6337466): SetSafeZoneRadius's exec (0x1A68420, folded with UFortCheatManager::execEncounterSetDifficultyLevel)
    // steps the float and calls an empty function (0x32B4B0). OnRep_ZoneRadius (0x15975D0) is intact.
    UFunction* Function = FindStaticFunction_SetSafeZoneRadius();
    if (!Function || !HasSafeZoneRadius() || !FindStaticFunction_OnRep_ZoneRadius())
    {
        return;
    }
    uint8_t* NativeCall = Finder::ImplementationCall(Function);
    if (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)))
    {
        UE_LOG(LogFortMission, Log, TEXT("Finder: AFortMissionStormSafeZone::SetSafeZoneRadius is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execSetSafeZoneRadius);
    UE_LOG(LogFortMission, Log, TEXT("Hook AFortMissionStormSafeZone::SetSafeZoneRadius: native"));
}
