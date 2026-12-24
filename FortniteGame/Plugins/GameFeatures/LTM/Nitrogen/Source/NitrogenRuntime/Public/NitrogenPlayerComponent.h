#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/WeakObjectPtr.h"

class ABuildingActor;
class AController;
class AFortAthenaMutator_Nitrogen;
class AFortPlayerStateAthena;
class AFortSquadStart;
class ANitrogenFare;
class ANitrogenFareDataRepActor;
struct FNitrogenBonusStat;

// 14.00, replicated: a taxi's stop at a passenger's place under way, for the driver's progress widget. The client's OnRep
// (14.00 0x127BB40) takes a StartTime of 0 for its end.
struct FNitrogenFareInteractionData
{
    DefineUnrealStruct(FNitrogenFareInteractionData, NitrogenRuntime)
    DefineUProperty(ANitrogenFare*, Fare)
    DefineUProperty(float, StartTime)
    DefineUProperty(float, TotalTime)
    DefineUProperty(int32_t, CurrentBonusIndex)
    DefineBitfieldUProperty(bIsDropoff)

    static bool IsAvailable()
    {
        return Member_Fare.IsAvailable() && Member_StartTime.IsAvailable() && Member_TotalTime.IsAvailable() && Member_CurrentBonusIndex.IsAvailable() && Member_bIsDropoff.IsAvailable();
    }
};

// Joy Ride's part of a player's controller (13.40, NitrogenPlayerComponent_BP_C). Its BeginPlay (0x122A810) and the client's
// halves are intact; nothing left in the build makes it, so the mutator does.
class UNitrogenPlayerComponent : public UFortControllerComponent
{
    DefineUnrealClass(UNitrogenPlayerComponent, NitrogenRuntime)
    DefineUFunction(OnEnterVehicleDriver)

public:
    // Replicated: the clients' way to the mutator.
    DefineUProperty(TWeakObjectPtr<AFortAthenaMutator_Nitrogen>, CachedMutator)
    // Where the player comes back next: FortGameModeAthena_HandleRespawnPlayerAfterDeath (0x122F680) reads it.
    DefineUProperty(AFortSquadStart*, CurrentRespawnSquadStart)
    // Replicated to the player: the fare they drive. Made by the component's own BeginPlay.
    DefineOptionalUProperty(ANitrogenFareDataRepActor*, FareDataRepActor)
    // What the player's taxi has broken since their fare began.
    DefineUProperty(TArray<ABuildingActor*>, DestroyedBuildingActors)
    DefineUStructProperty(FNitrogenFareInteractionData, FareInteractionData)

    static bool IsAvailable() { return StaticClass() && Member_CachedMutator.IsAvailable() && Member_CurrentRespawnSquadStart.IsAvailable(); }
    static bool HasFareData() { return IsAvailable() && Member_FareDataRepActor.IsAvailable(); }
    static bool HasFareInteractionData() { return IsAvailable() && Member_FareInteractionData.IsAvailable() && FNitrogenFareInteractionData::IsAvailable(); }

    // Core's: the controller's component, null where it has none.
    static UNitrogenPlayerComponent* FindFor(AController* Controller);
    static UNitrogenPlayerComponent* FindFor(AFortPlayerStateAthena* PlayerState);
    ANitrogenFare* GetCurrentFare() const;
    // Core's names for the writes of FareRepData, stripped with the fares. The clients' OnRep (13.40 0x123CB20) tells the HUD
    // from them that a fare began or ended, and with how many points.
    void BeginFare(ANitrogenFare* Fare, float StartTime, int32_t BonusIndex, int32_t BonusValue);
    void EndFare(int32_t AwardedPoints);
    // The same for FareInteractionData. EndFareInteraction leaves another fare's alone.
    void BeginFareInteraction(ANitrogenFare* Fare, float StartTime, float TotalTime, int32_t BonusIndex, bool bIsDropoff);
    void EndFareInteraction(ANitrogenFare* Fare);
    // The build's own count of a tip (13.40 0x1231CE0, unreflected: Core's name). It takes Stat only while it is the one the
    // fare's passenger tips for.
    void AddBonusStat(FNitrogenBonusStat& Stat, float Value);
    void HandleVehicleDestroyedBuildingActor(AActor* Vehicle, ABuildingActor* BuildingActor);

    // Puts the stripped HandleVehicleDestroyedBuildingActor back into the binding the driver's seat makes.
    static void HookCallSites();

private:
    static inline void (*AddBonusStatNative)(UNitrogenPlayerComponent* This, FNitrogenBonusStat* Stat, float Value) = nullptr;
    static void HandleVehicleDestroyedBuildingActorHK(UNitrogenPlayerComponent* This, AActor* Vehicle, ABuildingActor* BuildingActor);
};
