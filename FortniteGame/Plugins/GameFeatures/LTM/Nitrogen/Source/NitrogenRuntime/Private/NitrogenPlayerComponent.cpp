#include "pch.h"
#include "NitrogenPlayerComponent.h"
#include "GameFramework/Controller.h"
#include "NitrogenFare.h"
#include "NitrogenFareDataRepActor.h"

UNitrogenPlayerComponent* UNitrogenPlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UNitrogenPlayerComponent*>(Components[0]) : nullptr;
}

ANitrogenFare* UNitrogenPlayerComponent::GetCurrentFare() const
{
    ANitrogenFareDataRepActor* const RepActor = FareDataRepActor;
    return RepActor && ANitrogenFareDataRepActor::IsAvailable() ? static_cast<ANitrogenFare*>(RepActor->FareRepData.CurrentFare) : nullptr;
}

void UNitrogenPlayerComponent::BeginFare(ANitrogenFare* Fare, float StartTime, int32_t BonusIndex, int32_t BonusValue)
{
#if WITH_SERVER_CODE
    ANitrogenFareDataRepActor* const RepActor = FareDataRepActor;
    if (!RepActor || !ANitrogenFareDataRepActor::IsAvailable())
    {
        return;
    }
    FNitrogenFareRepData& Data = RepActor->FareRepData;
    Data.CurrentFare = Fare;
    Data.AwardedPoints = 0;
    Data.StartTime = StartTime;
    Data.CurrentBonusIndex = BonusIndex;
    Data.CurrentBonusValue = BonusValue;
    RepActor->ForceNetUpdate();
#endif
}

void UNitrogenPlayerComponent::EndFare(int32_t AwardedPoints)
{
#if WITH_SERVER_CODE
    ANitrogenFareDataRepActor* const RepActor = FareDataRepActor;
    if (!RepActor || !ANitrogenFareDataRepActor::IsAvailable())
    {
        return;
    }
    FNitrogenFareRepData& Data = RepActor->FareRepData;
    Data.CurrentFare = nullptr;
    Data.AwardedPoints = AwardedPoints;
    RepActor->ForceNetUpdate();
#endif
}
