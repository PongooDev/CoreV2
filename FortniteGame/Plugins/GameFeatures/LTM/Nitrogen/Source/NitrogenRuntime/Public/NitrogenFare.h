#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "TimerManager.h"
#include "UObject/WeakObjectPtr.h"

class AFortAthenaMutator_Nitrogen;
class AFortAthenaVehicle;
class AFortPlayerState;
class AFortPlayerStateAthena;
class ANitrogenTraversePoint;
class UFortAthenaAIBotCustomizationData;
class UFortServerBotManagerAthena;
class UNitrogenPassengerPawnComponent;

// 13.40's order (its names are FareReward_Base and so on).
enum class ENitrogenScoreReason : uint8_t
{
    None,
    WorldPickup,
    EnemyDeathPickup,
    FareReward_Base,
    FareReward_Bonus_FastDelivery
};

enum class ENitrogenBonusCondition : uint8_t
{
    MustMeetGoal,
    MustNotExceedThreshold
};

// One of the six things a passenger can tip for.
struct FNitrogenBonusStat
{
    DefineUnrealStruct(FNitrogenBonusStat, NitrogenRuntime)
    DefineUStructProperty(FScalableFloat, bEnabled)
    DefineUProperty(int32_t, AwardPoints)
    DefineUProperty(ENitrogenBonusCondition, AwardCondition)
    DefineUProperty(ENitrogenScoreReason, ScoreReason)
    DefineUProperty(FGameplayTag, SkinGameplayTag)
    // 14.00, in its place: the passenger's look as a spawner data's component (NitrogenCosmeticLoadout_*).
    DefineUProperty(UClass*, CosmeticLoadoutData)
    DefineUStructProperty(FScalableFloat, Goal)
    DefineUStructProperty(FScalableFloat, Threshold)
    // Each driver's count, which the build adds to (13.40 0x1231CE0) and shows as CurrentBonusValue. Read by reference: a TMap
    // isn't copied, so it has no setter.
    using FValues = TMap<AFortPlayerState*, float>;
    static inline Reflection::FMemberInfo Member_Values{ &StaticReflectionOwner, TEXT("Values"), sizeof(FValues), Reflection::EMemberKind::Value };
    FValues& GetValues() const { return Reflection::AccessMember<FValues>(this, Member_Values); }

    static bool HasCosmeticLoadoutData() { return Member_CosmeticLoadoutData.IsAvailable(); }
    static bool IsAvailable()
    {
        return Member_Values.IsAvailable() && Member_bEnabled.IsAvailable() && Member_AwardPoints.IsAvailable() && Member_AwardCondition.IsAvailable() && Member_ScoreReason.IsAvailable()
            && (Member_SkinGameplayTag.IsAvailable() || HasCosmeticLoadoutData()) && Member_Goal.IsAvailable() && Member_Threshold.IsAvailable();
    }
    // As the fare meter asks (13.40 0x1234550).
    bool IsBonusMet(float Value) const;
};

// Ends in two unreflected members the build still uses (13.40 +0x720 and +0x730): the constructor fills the list of the six,
// and the count (0x1231CE0) only keeps the one at the index in the player's FareRepData.
struct FNitrogenBonusStats
{
    DefineUnrealStruct(FNitrogenBonusStats, NitrogenRuntime)
    DefineUStructProperty(FNitrogenBonusStat, VehicleBumpIntoVehicles)
    DefineUStructProperty(FNitrogenBonusStat, VehicleBuildingDestruction)
    static bool HasHitStats() { return Member_VehicleBumpIntoVehicles.IsAvailable() && Member_VehicleBuildingDestruction.IsAvailable(); }

    struct FTail
    {
        TArray<FNitrogenBonusStat*> BonusStats;
        int32_t CurrentBonusIndex;
    };
    // Null where the list isn't there or isn't of this struct's own stats.
    FTail* GetTail();
};

// A passenger with a stop to go to (NitrogenFare_BP_C). What the build keeps is the clients' (the map icons, the meter); every
// function below is stripped (PickUpPointOverlapped and DropOffPointOverlapped share 0x123C480, which only steps its
// parameters; 14.00's and its two Exited run the shared 0x1282CA0), and so is what made the fares. The names are the
// UFunctions', the flow is Core's best guess.
class ANitrogenFare : public AActor
{
    DefineUnrealClass(ANitrogenFare, NitrogenRuntime)

public:
    DefineUProperty(APawn*, Passenger)
    DefineUProperty(ANitrogenTraversePoint*, PickUpPoint)
    DefineUProperty(ANitrogenTraversePoint*, DropOffPoint)
    DefineUProperty(FVector, DropOffPointLocation)
    DefineUStructProperty(FNitrogenBonusStats, BonusStats)
    DefineUStructProperty(FScalableFloat, FastDeliveryKmph)
    DefineUProperty(UFortAthenaAIBotCustomizationData*, PassengerCustomizationData)
    // 14.00, in its place: a UFortAthenaAISpawnerData.
    DefineUProperty(UClass*, PassengerSpawnerDataClass)
    DefineUProperty(UClass*, NitrogenPassengerPawnComponentClass)
    DefineUProperty(int32_t, PassengerSeatIndex)
    DefineUProperty(int32_t, RewardValue)
    DefineUProperty(float, FastDeliveryTime)
    DefineUProperty(int32_t, FastDeliveryBonusPoints)
    DefineUStructProperty(FScalableFloat, FastDeliveryMargin)
    DefineUProperty(int32_t, DistanceThresholdIndex)
    DefineUStructProperty(FScalableFloat, bDisablePassengerCollision)
    DefineUProperty(AFortPlayerStateAthena*, AssignedPlayerState)
    DefineBitfieldUProperty(bPassengerPickedUp)
    // 14.00: how long a taxi has to stay at the stop, and the timers of those that do.
    DefineUStructProperty(FScalableFloat, PickupTime)
    DefineUStructProperty(FScalableFloat, DropoffTime)
    DefineUProperty(FTimerHandle, DropOffTimerHandle)
    // Read by reference, as FNitrogenBonusStat::Values.
    using FPickupTimerHandles = TMap<AFortPlayerStateAthena*, FTimerHandle>;
    static inline Reflection::FMemberInfo Member_PickupTimerHandles{ &StaticReflectionOwner, TEXT("PickupTimerHandles"), sizeof(FPickupTimerHandles), Reflection::EMemberKind::Value };
    FPickupTimerHandles& GetPickupTimerHandles() const { return Reflection::AccessMember<FPickupTimerHandles>(this, Member_PickupTimerHandles); }

    // The fare's own members and every class it works with.
    static bool IsAvailable();

    // Core's: a new fare, its passenger waiting at the pick-up.
    void SetUpFare(AFortAthenaMutator_Nitrogen* Mutator, const FGameplayTag& Location, ANitrogenTraversePoint* InPickUpPoint, ANitrogenTraversePoint* InDropOffPoint, int32_t InRewardValue, int32_t InDistanceThresholdIndex);
    void PickUpPointOverlapped(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState);
    void DropOffPointOverlapped(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState);
    // 14.00: the taxi leaves before its time at the stop is up.
    void PickUpPointExited(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState);
    void DropOffPointExited(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState);
    void OnVehicleDestroyed(AActor* DestroyedVehicle);
    void OnVehicleDriverChanged(AFortPlayerStateAthena* NewDriver);
    // Core's name: a waiting fare hears of every taxi whose riders changed.
    void OnDriverSeated(AFortPlayerStateAthena* Driver);
    // The taxi the passenger sits in, null at the stop.
    AFortAthenaVehicle* GetVehicle() const;
    // The location whose passengers it is one of.
    FGameplayTag GetLocationTag() const;
    // The passenger and the fare go, PassengerDespawnDelay after the drop-off.
    void Despawn();

private:
    static bool HasPassengerSpawnerData();
    static bool HasInteractionTimes();
    void SpawnPassenger();
    APawn* SpawnPassengerPawn(UFortServerBotManagerAthena* BotManager, const FVector& Location, const FRotator& Rotation);
    bool CanPickUp(AFortPlayerStateAthena* PlayerState) const;
    bool CanDropOff(AFortPlayerStateAthena* PlayerState) const;
    void PickUpPassenger(AFortPlayerStateAthena* PlayerState);
    void DropOffPassenger(AFortPlayerStateAthena* PlayerState);
    // The driver's time at the stop starts, is up, and ends either way.
    void BeginInteraction(AFortPlayerStateAthena* PlayerState, FTimerHandle& TimerHandle, float Time, bool bIsDropoff);
    void OnInteractionComplete(TWeakObjectPtr<AFortPlayerStateAthena> WeakPlayerState, bool bIsDropoff);
    void EndInteraction(AFortPlayerStateAthena* PlayerState, FTimerHandle& TimerHandle);
    void EndPickUpInteraction(AFortPlayerStateAthena* PlayerState);
    void EndDropOffInteraction(AFortPlayerStateAthena* PlayerState);
    int32_t GetCurrentBonusIndex();
    void SeatPassenger(AFortAthenaVehicle* Vehicle);
    // Out of the taxi, on foot at Location.
    void UnseatPassenger(const FVector& Location, float Yaw);
    // The stat the passenger tips for, null for none.
    FNitrogenBonusStat* GetCurrentBonus();
    UNitrogenPassengerPawnComponent* GetPassengerComponent() const;
    AFortAthenaMutator_Nitrogen* GetMutator() const;
};
