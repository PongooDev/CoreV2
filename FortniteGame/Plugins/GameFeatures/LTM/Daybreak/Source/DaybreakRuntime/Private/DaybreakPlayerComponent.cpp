#include "pch.h"
#include "DaybreakPlayerComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Engine/World.h"
#include "FortAthenaMutator_Daybreak.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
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
    // TeleportTo refuses a place where the pawn doesn't fit, as at some of the mode's starts (89700 -63132 -3824): the player stayed
    // on the spawn island. There the pawn is put just above it instead.
    AActor* const PawnActor = reinterpret_cast<AActor*>(Pawn);
    if (!PawnActor->TeleportTo(Location, Rotation) && !PawnActor->TeleportTo(Location + FVector(0.0f, 0.0f, 200.0f), Rotation))
    {
        PawnActor->SetActorLocationAndRotation(Location + FVector(0.0f, 0.0f, 200.0f), Rotation, false, true);
    }
    const FVector Arrived = PawnActor->GetTransform().Translation;
    if (APlayerController* const PlayerController = Cast<APlayerController>(reinterpret_cast<UObject*>(Controller)))
    {
        // The owning client would learn of the teleport only from its next move's correction.
        PlayerController->ClientSetLocation(Arrived, Rotation);
        // Best guess, by its name.
        Reflection::FParams(StaticFunction_ClientArrivedAtStartingLocation()).Call(this);
        StartIntro();
    }
    UE_LOG(LogDaybreakPlayer, Log, TEXT("Impossible Escape: %s starts at %.0f %.0f %.0f"), *reinterpret_cast<UObject*>(Controller)->GetName(), Arrived.X, Arrived.Y, Arrived.Z);
#endif
}

bool UDaybreakPlayerComponent::HasIntro()
{
    return Member_IntroEndFailSafeTimerHandle.IsAvailable() && Member_MaxTimeAlottedForIntro.IsAvailable() && FindStaticFunction_ClientHideHud() && FindStaticFunction_ClientPlayIntroMontage()
        && FindStaticFunction_ClientSpawnIntroCamera() && FindStaticFunction_ServerOnIntroFinished();
}

void UDaybreakPlayerComponent::ClientHideHud(bool bInHideHud)
{
    Reflection::FParams Params(StaticFunction_ClientHideHud());
    Params.Set(L"bInHideHud", bInHideHud);
    Params.Call(this);
}

void UDaybreakPlayerComponent::ClientPlayIntroMontage(bool bInPlayMontage)
{
    Reflection::FParams Params(StaticFunction_ClientPlayIntroMontage());
    Params.Set(L"bInPlayMontage", bInPlayMontage);
    Params.Call(this);
}

// The client needs it: with bShouldPlayIntro its camera stays off after a respawn until ClientSpawnIntroCamera has come
// (16.40 0x3CA31A4, FortGameStateAthena_IsSafeToTurnOnCameraAfterRespawn). The order is a best guess: the montage clears
// the client's HasIntroCompleted, which the camera's Blueprint sets before its ServerOnIntroFinished.
void UDaybreakPlayerComponent::StartIntro()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Daybreak* const Mutator = AFortAthenaMutator_Daybreak::GetCurrent();
    if (!HasIntro() || !Mutator || !Mutator->ShouldPlayIntro())
    {
        return;
    }
    ClientHideHud(true);
    ClientPlayIntroMontage(true);
    Reflection::FParams(StaticFunction_ClientSpawnIntroCamera()).Call(this);
    const float MaxTime = MaxTimeAlottedForIntro.GetValueAtLevel(0.0f);
    if (MaxTime > 0.0f)
    {
        GetWorld()->GetTimerManager().SetTimer(IntroEndFailSafeTimerHandle, FTimerDelegate::CreateUObject(this, &UDaybreakPlayerComponent::OnMaxTimeForIntroExpired), MaxTime, false);
    }
#endif
}

void UDaybreakPlayerComponent::ServerOnIntroFinished_Implementation()
{
#if WITH_SERVER_CODE
    GetWorld()->GetTimerManager().ClearTimer(IntroEndFailSafeTimerHandle);
    ClientHideHud(false);
#endif
}

void UDaybreakPlayerComponent::OnMaxTimeForIntroExpired()
{
#if WITH_SERVER_CODE
    UE_LOG(LogDaybreakPlayer, Log, TEXT("Impossible Escape: %s's intro took too long, it is stopped"), *reinterpret_cast<UObject*>(GetOwner())->GetName());
    ClientPlayIntroMontage(false);
    ClientHideHud(false);
#endif
}

DEFINE_FUNCTION(UDaybreakPlayerComponent::execServerOnIntroFinished)
{
    P_FINISH;
    static_cast<UDaybreakPlayerComponent*>(Context)->ServerOnIntroFinished_Implementation();
}

void UDaybreakPlayerComponent::HookNatives()
{
#if WITH_SERVER_CODE
    if (HasIntro())
    {
        FindStaticFunction_ServerOnIntroFinished()->SetNativeFunc(&execServerOnIntroFinished);
    }
#endif
}

void UDaybreakPlayerComponent::SetPlayerExitReachedTime(float CurrentMatchTime)
{
#if WITH_SERVER_CODE
    PlayerExitReachedTime = CurrentMatchTime;
    GetOwner()->ForceNetUpdate();
#endif
}
