#include "pch.h"
#include "DaybreakPlayerComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "FortAthenaMutator_Daybreak.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogDaybreakPlayer, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreakPlayer)

UDaybreakPlayerComponent* UDaybreakPlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UDaybreakPlayerComponent*>(Components[0]) : nullptr;
}

void UDaybreakPlayerComponent::TeleportToSpawnLocation(const FVector& Location, const FRotator& Rotation)
{
#if WITH_SERVER_CODE
    bTeleportingToSpawnLocation = true;
    GetOwner()->ForceNetUpdate();
    AFortPlayerControllerAthena* const Controller = Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(GetOwner()));
    const FText& Reason = TeleportHUDReasonText;
    if (!Controller || !Controller->StartDelayedTeleport(Location, Rotation, TEXT("SynchronizedTeleport"), &Reason))
    {
        OnArrivedAtSpawnLocation(Location, Rotation);
        return;
    }
    const TWeakObjectPtr<UDaybreakPlayerComponent> WeakThis(this);
    Controller->FinishDelayedTeleportWhenReady([WeakThis](AFortPlayerControllerAthena*, const FVector& ReadyLocation, const FRotator& ReadyRotation)
    {
        if (UDaybreakPlayerComponent* const Component = WeakThis.Get())
        {
            Component->OnArrivedAtSpawnLocation(ReadyLocation, ReadyRotation);
        }
    });
#endif
}

void UDaybreakPlayerComponent::OnArrivedAtSpawnLocation(const FVector& Location, const FRotator& Rotation)
{
#if WITH_SERVER_CODE
    AController* const Controller = Cast<AController>(reinterpret_cast<UObject*>(GetOwner()));
    AFortPlayerPawnAthena* const Pawn = Controller ? Cast<AFortPlayerPawnAthena>(reinterpret_cast<UObject*>(static_cast<APawn*>(Controller->Pawn))) : nullptr;
    bTeleportingToSpawnLocation = false;
    GetOwner()->ForceNetUpdate();
    if (!Pawn || Pawn->IsDead())
    {
        return;
    }
    reinterpret_cast<AActor*>(Pawn)->TeleportTo(Location, Rotation);
    if (APlayerController* const PlayerController = Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)))
    {
        // The owning client would learn of the teleport only from its next move's correction.
        PlayerController->ClientSetLocation(Location, Rotation);
        // Best guess, by its name. Best guess at the intro too (ClientSpawnIntroCamera, ClientPlayIntroMontage,
        // ClientHideHud): not restored, the player is free to go at once.
        Reflection::FParams(StaticFunction_ClientArrivedAtStartingLocation()).Call(this);
    }
    UE_LOG(LogDaybreakPlayer, Log, TEXT("Impossible Escape: %s starts at %.0f %.0f %.0f"), *reinterpret_cast<UObject*>(Controller)->GetName(), Location.X, Location.Y, Location.Z);
#endif
}

void UDaybreakPlayerComponent::SetPlayerExitReachedTime(float CurrentMatchTime)
{
#if WITH_SERVER_CODE
    PlayerExitReachedTime = CurrentMatchTime;
    GetOwner()->ForceNetUpdate();
#endif
}
