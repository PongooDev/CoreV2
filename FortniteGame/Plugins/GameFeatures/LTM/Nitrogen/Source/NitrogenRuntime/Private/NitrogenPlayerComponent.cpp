#include "pch.h"
#include "NitrogenPlayerComponent.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Building/BuildingActor.h"
#include "Finder.h"
#include "GameFramework/Controller.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "NitrogenFare.h"
#include "NitrogenFareDataRepActor.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogenPlayer, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogenPlayer)

UNitrogenPlayerComponent* UNitrogenPlayerComponent::FindFor(AController* Controller)
{
    const TArray<UActorComponent*> Components = Controller && IsAvailable() ? reinterpret_cast<AActor*>(Controller)->GetComponentsByClass(StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UNitrogenPlayerComponent*>(Components[0]) : nullptr;
}

UNitrogenPlayerComponent* UNitrogenPlayerComponent::FindFor(AFortPlayerStateAthena* PlayerState)
{
    return PlayerState ? FindFor(Cast<AController>(reinterpret_cast<UObject*>(reinterpret_cast<AActor*>(PlayerState)->GetOwner()))) : nullptr;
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
    if (Member_DestroyedBuildingActors.IsAvailable())
    {
        static_cast<TArray<ABuildingActor*>&>(DestroyedBuildingActors).Empty();
    }
#endif
}

void UNitrogenPlayerComponent::AddBonusStat(FNitrogenBonusStat& Stat, float Value)
{
    if (AddBonusStatNative)
    {
        AddBonusStatNative(this, &Stat, Value);
    }
}

void UNitrogenPlayerComponent::HandleVehicleDestroyedBuildingActor(AActor* Vehicle, ABuildingActor* BuildingActor)
{
#if WITH_SERVER_CODE
    ANitrogenFare* const Fare = GetCurrentFare();
    TArray<ABuildingActor*>& Destroyed = DestroyedBuildingActors;
    if (!Fare || !BuildingActor || Destroyed.Contains(BuildingActor))
    {
        return;
    }
    Destroyed.Add(BuildingActor);
    FNitrogenBonusStats& Stats = Fare->BonusStats;
    AddBonusStat(Stats.VehicleBuildingDestruction, 1.0f);
#endif
}

void UNitrogenPlayerComponent::HandleVehicleDestroyedBuildingActorHK(UNitrogenPlayerComponent* This, AActor* Vehicle, ABuildingActor* BuildingActor)
{
    This->HandleVehicleDestroyedBuildingActor(Vehicle, BuildingActor);
}

void UNitrogenPlayerComponent::HookCallSites()
{
#if WITH_SERVER_CODE
    if (AddBonusStatNative || !HasFareData() || !Member_DestroyedBuildingActors.IsAvailable() || !FNitrogenBonusStats::HasHitStats() || !FindStaticFunction_OnEnterVehicleDriver())
    {
        return;
    }
    // OnEnterVehicleDriver's exec (13.40 0x123C7D0) ends in a jump to the function that binds the vehicle's native delegates
    // (0x12328C0): its damage to 0x1233D80, which counts it with the tip's own function, and the buildings it breaks (vehicle
    // +0xAD8, still broadcast by its hit 0x1FE1DE0) to the shared empty function.
    uintptr_t Enter = 0;
    const uintptr_t Exec = reinterpret_cast<uintptr_t>(FindStaticFunction_OnEnterVehicleDriver()->GetNativeFunc());
    for (uintptr_t Site = Exec; Exec && Site < Exec + 0x20 && !Enter; ++Site)
    {
        const uintptr_t Target = *reinterpret_cast<const uint8_t*>(Site) == 0xE9 ? Finder::RelativeTarget(Site, 1, 5) : 0;
        Enter = Target && Finder::FunctionStart(Target) == Target ? Target : 0;
    }
    uint8_t* EmptyHandler = nullptr;
    int32_t NumEmpty = 0;
    uintptr_t AddStat = 0;
    for (const auto& [Site, Target] : Enter ? Finder::DecodedAddressesTaken(Enter) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        if (Finder::IsStubFunction(Target))
        {
            EmptyHandler = reinterpret_cast<uint8_t*>(Site);
            ++NumEmpty;
            continue;
        }
        // The damage's handler is a leaf without an unwind entry: the FareDataRepActor, its fare, the stat, and a jump.
        if (Target < Finder::TextBegin() || Target >= Finder::TextEnd())
        {
            continue;
        }
        bool bReadsFareData = false;
        for (uintptr_t Byte = Target; Byte < Target + 0x40 && !AddStat; ++Byte)
        {
            bReadsFareData |= *reinterpret_cast<const int32_t*>(Byte) == static_cast<int32_t>(Member_FareDataRepActor.GetOffsetChecked());
            const uintptr_t Jump = bReadsFareData && *reinterpret_cast<const uint8_t*>(Byte) == 0xE9 ? Finder::RelativeTarget(Byte, 1, 5) : 0;
            AddStat = Jump && Finder::FunctionStart(Jump) == Jump ? Jump : 0;
        }
    }
    if (NumEmpty != 1 || !AddStat)
    {
        UE_LOG(LogNitrogenPlayer, Warning, TEXT("Finder: UNitrogenPlayerComponent's binding of the broken buildings (%d empty handlers in 0x%llX) or its count of the tips (0x%llX) not found, passengers don't tip for them or for rammed cars"),
            NumEmpty, Enter ? Enter - Finder::ImageBase() : 0, AddStat ? AddStat - Finder::ImageBase() : 0);
        return;
    }
    AddBonusStatNative = reinterpret_cast<decltype(AddBonusStatNative)>(AddStat);
    Hooks::RedirectAddress(L"UNitrogenPlayerComponent::HandleVehicleDestroyedBuildingActor", EmptyHandler, reinterpret_cast<void*>(&HandleVehicleDestroyedBuildingActorHK));
    UE_LOG(LogNitrogenPlayer, Log, TEXT("Finder: UNitrogenPlayerComponent::HandleVehicleDestroyedBuildingActor is stripped, restored (bound at 0x%llX, the tips' count is 0x%llX)"),
        reinterpret_cast<uintptr_t>(EmptyHandler) - Finder::ImageBase(), AddStat - Finder::ImageBase());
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

void UNitrogenPlayerComponent::BeginFareInteraction(ANitrogenFare* Fare, float StartTime, float TotalTime, int32_t BonusIndex, bool bIsDropoff)
{
#if WITH_SERVER_CODE
    if (!HasFareInteractionData())
    {
        return;
    }
    FNitrogenFareInteractionData& Data = FareInteractionData;
    Data.Fare = Fare;
    Data.StartTime = StartTime;
    Data.TotalTime = TotalTime;
    Data.CurrentBonusIndex = BonusIndex;
    Data.bIsDropoff = bIsDropoff;
    GetOwner()->ForceNetUpdate();
#endif
}

void UNitrogenPlayerComponent::EndFareInteraction(ANitrogenFare* Fare)
{
#if WITH_SERVER_CODE
    if (HasFareInteractionData() && FareInteractionData.Fare == Fare)
    {
        BeginFareInteraction(nullptr, 0.0f, 0.0f, -1, false);
    }
#endif
}
