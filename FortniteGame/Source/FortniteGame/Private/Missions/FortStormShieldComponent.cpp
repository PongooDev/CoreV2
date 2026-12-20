#include "pch.h"
#include "Missions/FortStormShieldComponent.h"
#include "Building/BuildingActor.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Missions/FortMissionStormSafeZone.h"
#include "Missions/FortMissionStormShield.h"
#include "Pawns/FortPlayerPawn.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortStormShield, Log, All);

bool UFortStormShieldComponent::IsInSafeZone(AFortMissionStormSafeZone*& OutSafeZone)
{
#if WITH_SERVER_CODE
    // Epic's: the game's one mission storm shield (UFortMissionStormShieldManager::GetMissionStormShield 0x14A17DC10),
    // none when IsAntiStormShield; the first of its SafeAreas whose SafeZoneRadius holds the owner (3D, from the root
    // components). 12.x has no UFortMissionStormShieldManager, so every non-anti storm shield's SafeAreas are searched.
    AActor* Owner = GetOwner();
    if (!Owner || !Owner->GetRootComponent() || !AFortMissionStormShield::HasSafeAreas() || !AFortMissionStormSafeZone::HasSafeZoneRadius())
    {
        return OutSafeZone != nullptr;
    }
    const FVector OwnerLocation = Owner->GetTransform().GetLocation();
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Owner, AFortMissionStormShield::StaticClass()))
    {
        AFortMissionStormShield* StormShield = static_cast<AFortMissionStormShield*>(Actor);
        if (!StormShield || StormShield->Role != ROLE_Authority || StormShield->IsAntiStormShield())
        {
            continue;
        }
        for (AFortMissionStormSafeZone* Zone : StormShield->SafeAreas)
        {
            if (Zone && Zone->GetRootComponent() && FVector::Dist(Zone->GetTransform().GetLocation(), OwnerLocation) <= Zone->SafeZoneRadius)
            {
                OutSafeZone = Zone;
                return true;
            }
        }
    }
#endif
    return OutSafeZone != nullptr;
}

void UFortStormShieldComponent::CheckIfPlayerPlacedBuildingInSafeArea(const ABuildingActor* InBuildingPlaced)
{
#if WITH_SERVER_CODE
    // SafeZoneRadius is the world radius: the zone's mesh (Engine BasicShapes/Sphere, radius 50) is scaled by
    // GetConvertedSafeZoneRadius = SafeZoneRadius * RadiusToWorldScaleConversion, which the constructor sets to
    // UFortGlobals::GetRadiusToWorldScaleConversion() = 0.02 (21.40 0x149E882E0, 12.61 0xFFFF80099AEF63E0), and both
    // 21.40 functions compare with the raw SafeZoneRadius (+0x2C4). No code of 8.20 to 12.61 fires the event (11.20 and
    // 12.61: its FName static is read only by its initialiser). The Blueprints trust this test: 12.61's
    // DUDEBRO_StormShield_SafeZone event adds the piece to BuildingsInArea (AddUnique), binds its OnDestroyed and applies
    // the zone's effect with ApplyGlobalEnvironmentGameplayEffectToActor, with no radius test and ByPlayer unused;
    // StW_Storm_SafeArea's event node is unconnected (GetConvertedSafeZoneRadius only sizes its Sphere at BeginPlay + 5 s).
    if (!InBuildingPlaced || !InBuildingPlaced->GetRootComponent() || !AFortMissionStormSafeZone::FindStaticFunction_OnPlayerPlacedBuildingActorInRadius())
    {
        return;
    }
    AFortMissionStormSafeZone* SafeArea = nullptr;
    IsInSafeZone(SafeArea);
    if (!SafeArea || FVector::Dist(SafeArea->GetTransform().GetLocation(), InBuildingPlaced->GetTransform().GetLocation()) > SafeArea->SafeZoneRadius)
    {
        return;
    }
    const AFortPlayerPawn* ByPlayer = Cast<AFortPlayerPawn>(GetOwner());
    UE_LOG(LogFortStormShield, Log, TEXT("OnPlayerPlacedBuildingActorInRadius: %s was built inside %s (radius %.0f) by %s"), *InBuildingPlaced->GetName(), *SafeArea->GetName(),
        SafeArea->SafeZoneRadius, ByPlayer ? *ByPlayer->GetName() : TEXT("nobody"));
    SafeArea->OnPlayerPlacedBuildingActorInRadius(InBuildingPlaced, ByPlayer);
#endif
}
