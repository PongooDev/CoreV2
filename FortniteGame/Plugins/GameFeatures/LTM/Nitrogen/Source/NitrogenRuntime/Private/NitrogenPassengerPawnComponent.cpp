#include "pch.h"
#include "NitrogenPassengerPawnComponent.h"
#include "Engine/World.h"
#include "NitrogenFareValueIndicator.h"
#include "Templates/Casts.h"

void UNitrogenPassengerPawnComponent::SetPassengerState(ENitrogenPassengerState NewState)
{
#if WITH_SERVER_CODE
    PassengerState = NewState;
    if (AActor* const Pawn = GetOwner())
    {
        Pawn->ForceNetUpdate();
    }
#endif
}

void UNitrogenPassengerPawnComponent::SpawnFareValueIndicator(uint8_t Value)
{
#if WITH_SERVER_CODE
    AActor* const Pawn = GetOwner();
    UWorld* const World = Pawn ? Pawn->GetWorld() : nullptr;
    UClass* const IndicatorClass = FareValueIndicatorClass;
    if (!World || FareValueIndicator || !ANitrogenFareValueIndicator::IsAvailable() || !IndicatorClass)
    {
        return;
    }
    const FTransform Transform = Pawn->GetTransform();
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ANitrogenFareValueIndicator* const Indicator = Cast<ANitrogenFareValueIndicator>(reinterpret_cast<UObject*>(World->SpawnActor(IndicatorClass, &Transform, SpawnInfo)));
    if (!Indicator)
    {
        return;
    }
    Indicator->IndicatorValue = Value;
    Indicator->SetReplicates(true);
    Indicator->AttachToActor(Pawn, EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld);
    if (AActor::FindStaticFunction_K2_SetActorRelativeLocation())
    {
        Indicator->SetActorRelativeLocation(FareValueIndicatorOffset);
    }
    FareValueIndicator = Indicator;
    Pawn->ForceNetUpdate();
#endif
}

void UNitrogenPassengerPawnComponent::DisableFareValueIndicator()
{
#if WITH_SERVER_CODE
    ANitrogenFareValueIndicator* const Indicator = FareValueIndicator;
    if (!Indicator)
    {
        return;
    }
    if (bDestroyFareValueIndicatorOnDisable.GetValueAtLevel(0.0f) > 0.0f)
    {
        FareValueIndicator = nullptr;
        Indicator->Destroy();
        return;
    }
    Indicator->SetActorHiddenInGame(true);
#endif
}
