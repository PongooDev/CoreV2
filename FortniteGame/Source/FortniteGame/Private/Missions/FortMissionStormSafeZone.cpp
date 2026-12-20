#include "pch.h"
#include "Missions/FortMissionStormSafeZone.h"
#include "Missions/FortMissionStormShield.h"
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
    // Epic's: UFortStormShieldComponent::CheckIfPlayerPlacedBuildingInSafeArea (21.40 0x14AE888C0), on the builder
    // pawn's storm shield component. It takes the safe area the pawn stands in (IsInSafeZone 0x14AEA7720: the first of
    // the mission storm shield's SafeAreas within SafeZoneRadius of the pawn, none when IsAntiStormShield) and fires
    // OnPlayerPlacedBuildingActorInRadius when the piece is within that area's SafeZoneRadius too (3D distances from the
    // root components). No code of 8.20 to 12.61 fires the event (11.20 and 12.61: its FName static is read only by its
    // initialiser) and the server half of player building (ServerCreateBuildingActor_Implementation) is stripped with
    // it, so Core calls this where Core places a player's piece.
    // SafeZoneRadius is the world radius: the zone's mesh (Engine BasicShapes/Sphere, radius 50) is scaled by
    // GetConvertedSafeZoneRadius = SafeZoneRadius * RadiusToWorldScaleConversion, which the constructor sets to
    // UFortGlobals::GetRadiusToWorldScaleConversion() = 0.02 (21.40 0x149E882E0, 12.61 0xFFFF80099AEF63E0), and both
    // 21.40 functions compare with the raw SafeZoneRadius (+0x2C4).
    // Core's: 12.x has no UFortMissionStormShieldManager (GetMissionStormShield 0x14A17DC10 reads it from the game
    // state), so every storm shield's SafeAreas are searched; Battle Royale and Creative are skipped (no storm safe
    // zones, and the search would run for every piece placed there).
    if (!BuildingPlaced || !ByPlayer || !FindStaticFunction_OnPlayerPlacedBuildingActorInRadius() || !HasSafeZoneRadius() || !AFortMissionStormShield::HasSafeAreas()
        || !BuildingPlaced->GetRootComponent() || !ByPlayer->GetRootComponent() || AFortGameModeAthena::GetCurrent(BuildingPlaced))
    {
        return;
    }
    const FVector PawnLocation = ByPlayer->GetTransform().GetLocation();
    AFortMissionStormSafeZone* SafeArea = nullptr;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(BuildingPlaced, AFortMissionStormShield::StaticClass()))
    {
        AFortMissionStormShield* StormShield = static_cast<AFortMissionStormShield*>(Actor);
        if (!StormShield || StormShield->Role != ROLE_Authority || StormShield->IsAntiStormShield())
        {
            continue;
        }
        const TArray<AFortMissionStormSafeZone*>& Zones = StormShield->SafeAreas;
        for (AFortMissionStormSafeZone* Zone : Zones)
        {
            if (Zone && Zone->GetRootComponent() && FVector::Dist(Zone->GetTransform().GetLocation(), PawnLocation) <= Zone->SafeZoneRadius)
            {
                SafeArea = Zone;
                break;
            }
        }
        if (SafeArea)
        {
            break;
        }
    }
    if (!SafeArea || FVector::Dist(SafeArea->GetTransform().GetLocation(), BuildingPlaced->GetTransform().GetLocation()) > SafeArea->SafeZoneRadius)
    {
        return;
    }
    UE_LOG(LogFortStormShield, Log, TEXT("OnPlayerPlacedBuildingActorInRadius: %s was built inside %s (radius %.0f) by %s"), *BuildingPlaced->GetName(), *SafeArea->GetName(),
        SafeArea->SafeZoneRadius, *ByPlayer->GetName());
    SafeArea->OnPlayerPlacedBuildingActorInRadius(BuildingPlaced, ByPlayer);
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
