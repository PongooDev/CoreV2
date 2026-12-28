#include "pch.h"
#include "NitrogenFare.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortAthenaAIBotCustomizationData.h"
#include "Athena/AI/FortAthenaAISpawnerData.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Components/CapsuleComponent.h"
#include "Creative/CreativeQuickbarComponent.h"
#include "Engine/World.h"
#include "FortAthenaMutator_Nitrogen.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "NitrogenFareDataRepActor.h"
#include "NitrogenPassengerPawnComponent.h"
#include "NitrogenPlayerComponent.h"
#include "NitrogenTraversePoint.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/WeakObjectPtr.h"
#include "Vehicles/FortVehicleSeatComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogNitrogenFare, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogNitrogenFare)

// What a fare reflects no member for.
struct FNitrogenFareState
{
    FWeakObjectPtr Fare;
    FWeakObjectPtr Mutator;
    FGameplayTag Location;
    TWeakObjectPtr<AFortAthenaVehicle> Vehicle;
    float StartTime = 0.0f;
    // The tip's count while nobody drives the taxi.
    float BonusValue = 0.0f;
    // The seat SeatPassenger marked as not selectable, for UnseatPassenger to give back.
    int32_t MarkedSeat = -1;
    // Where SpawnBot stood the passenger, on the ground.
    FVector StandingLocation;
};
static TArray<FNitrogenFareState> NitrogenFareStates;

static FNitrogenFareState* StateOf(const ANitrogenFare* Fare)
{
    return NitrogenFareStates.FindByPredicate([Fare](const FNitrogenFareState& State) { return State.Fare.Get() == reinterpret_cast<const UObject*>(Fare); });
}

static TStructArray<FAthenaCarPlayerSlot>* PlayerSlotsOf(AFortAthenaVehicle* Vehicle)
{
    const TArray<UActorComponent*> Seats = Vehicle ? reinterpret_cast<AActor*>(Vehicle)->GetComponentsByClass(UFortVehicleSeatComponent::StaticClass()) : TArray<UActorComponent*>();
    return Seats.Num() > 0 ? &static_cast<UFortVehicleSeatComponent*>(Seats[0])->PlayerSlots : nullptr;
}

bool FNitrogenBonusStat::IsBonusMet(float Value) const
{
    return AwardCondition == ENitrogenBonusCondition::MustMeetGoal ? Value >= Goal.GetValueAtLevel(0.0f) : Threshold.GetValueAtLevel(0.0f) >= Value;
}

FNitrogenBonusStats::FTail* FNitrogenBonusStats::GetTail()
{
    const uintptr_t Start = reinterpret_cast<uintptr_t>(this);
    const uintptr_t End = Start + StaticStruct()->GetStructureSize();
    FTail* const Tail = reinterpret_cast<FTail*>(End - sizeof(FTail));
    if (Tail->BonusStats.Num() <= 0 || Tail->BonusStats.Num() > 16)
    {
        return nullptr;
    }
    for (const FNitrogenBonusStat* const Stat : Tail->BonusStats)
    {
        if (reinterpret_cast<uintptr_t>(Stat) < Start || reinterpret_cast<uintptr_t>(Stat) >= End - sizeof(FTail))
        {
            return nullptr;
        }
    }
    return Tail;
}

bool ANitrogenFare::IsAvailable()
{
    static const bool bAvailable = StaticClass() && Member_Passenger.IsAvailable() && Member_PickUpPoint.IsAvailable() && Member_DropOffPoint.IsAvailable() && Member_DropOffPointLocation.IsAvailable()
        && Member_BonusStats.IsAvailable() && FNitrogenBonusStat::IsAvailable() && Member_FastDeliveryKmph.IsAvailable()
        && (HasPassengerSpawnerData() || (Member_PassengerCustomizationData.IsAvailable() && UFortServerBotManagerAthena::HasSpawnBot()))
        && Member_NitrogenPassengerPawnComponentClass.IsAvailable() && Member_PassengerSeatIndex.IsAvailable() && Member_RewardValue.IsAvailable() && Member_FastDeliveryTime.IsAvailable()
        && Member_FastDeliveryBonusPoints.IsAvailable() && Member_FastDeliveryMargin.IsAvailable() && Member_DistanceThresholdIndex.IsAvailable() && Member_bDisablePassengerCollision.IsAvailable()
        && Member_AssignedPlayerState.IsAvailable() && Member_bPassengerPickedUp.IsAvailable() && ANitrogenTraversePoint::IsAvailable() && ANitrogenFareDataRepActor::IsAvailable()
        && UNitrogenPlayerComponent::HasFareData() && UNitrogenPassengerPawnComponent::IsAvailable() && UFortVehicleSeatComponent::IsAvailable()
        && AFortAthenaVehicle::HasGetPawnAtSeat();
    return bAvailable;
}

bool ANitrogenFare::HasPassengerSpawnerData()
{
    return Member_PassengerSpawnerDataClass.IsAvailable() && FNitrogenBonusStat::HasCosmeticLoadoutData() && UFortAthenaAISpawnerData::HasCreateComponentListFromClass()
        && UFortAthenaAISpawnerDataComponentList::HasOverrideComponentClass() && UFortServerBotManagerAthena::HasSpawnAI();
}

bool ANitrogenFare::HasInteractionTimes()
{
    return Member_PickupTime.IsAvailable() && Member_DropoffTime.IsAvailable() && Member_PickupTimerHandles.IsAvailable() && Member_DropOffTimerHandle.IsAvailable()
        && UNitrogenPlayerComponent::HasFareInteractionData() && ANitrogenTraversePoint::HasOnPlayerEndOverlapDelegate();
}

AFortAthenaVehicle* ANitrogenFare::GetVehicle() const
{
    const FNitrogenFareState* const State = StateOf(this);
    return State ? State->Vehicle.Get() : nullptr;
}

FGameplayTag ANitrogenFare::GetLocationTag() const
{
    const FNitrogenFareState* const State = StateOf(this);
    return State ? State->Location : FGameplayTag();
}

AFortAthenaMutator_Nitrogen* ANitrogenFare::GetMutator() const
{
    const FNitrogenFareState* const State = StateOf(this);
    return State ? reinterpret_cast<AFortAthenaMutator_Nitrogen*>(State->Mutator.Get()) : nullptr;
}

int32_t ANitrogenFare::GetCurrentBonusIndex()
{
    const FNitrogenBonusStats::FTail* const Tail = BonusStats.GetTail();
    return Tail ? Tail->CurrentBonusIndex : -1;
}

FNitrogenBonusStat* ANitrogenFare::GetCurrentBonus()
{
    FNitrogenBonusStats::FTail* const Tail = BonusStats.GetTail();
    return Tail && Tail->CurrentBonusIndex >= 0 && Tail->CurrentBonusIndex < Tail->BonusStats.Num() ? Tail->BonusStats[Tail->CurrentBonusIndex] : nullptr;
}

UNitrogenPassengerPawnComponent* ANitrogenFare::GetPassengerComponent() const
{
    AActor* const Pawn = static_cast<APawn*>(Passenger);
    const TArray<UActorComponent*> Components = Pawn ? Pawn->GetComponentsByClass(UNitrogenPassengerPawnComponent::StaticClass()) : TArray<UActorComponent*>();
    return Components.Num() > 0 ? static_cast<UNitrogenPassengerPawnComponent*>(Components[0]) : nullptr;
}

void ANitrogenFare::SetUpFare(AFortAthenaMutator_Nitrogen* Mutator, const FGameplayTag& Location, ANitrogenTraversePoint* InPickUpPoint, ANitrogenTraversePoint* InDropOffPoint, int32_t InRewardValue, int32_t InDistanceThresholdIndex)
{
#if WITH_SERVER_CODE
    for (int32_t Index = NitrogenFareStates.Num() - 1; Index >= 0; --Index)
    {
        if (!NitrogenFareStates[Index].Fare.Get())
        {
            NitrogenFareStates.RemoveAt(Index);
        }
    }
    FNitrogenFareState State;
    State.Fare = reinterpret_cast<const UObject*>(this);
    State.Mutator = reinterpret_cast<const UObject*>(Mutator);
    State.Location = Location;
    NitrogenFareStates.Add(State);

    PickUpPoint = InPickUpPoint;
    DropOffPoint = InDropOffPoint;
    const FVector DropOffLocation = InDropOffPoint->GetTransform().GetLocation();
    DropOffPointLocation = DropOffLocation;
    RewardValue = InRewardValue;
    DistanceThresholdIndex = InDistanceThresholdIndex;
    // Best guess: the straight way at FastDeliveryKmph, and FastDeliveryMargin of it on top (13.40: 38 km/h and 0.5).
    const float Speed = FastDeliveryKmph.GetValueAtLevel(0.0f) * 100000.0f / 3600.0f;
    const float Distance = (DropOffLocation - InPickUpPoint->GetTransform().GetLocation()).Size();
    FastDeliveryTime = Speed > 0.0f ? Distance / Speed * (1.0f + FastDeliveryMargin.GetValueAtLevel(0.0f)) : 0.0f;

    // What the passenger tips for: one of the enabled six, which also picks their look.
    if (FNitrogenBonusStats::FTail* const Tail = BonusStats.GetTail())
    {
        TArray<int32_t> Enabled;
        for (int32_t Index = 0; Index < Tail->BonusStats.Num(); ++Index)
        {
            if (Tail->BonusStats[Index]->bEnabled.GetValueAtLevel(0.0f) > 0.0f)
            {
                Enabled.Add(Index);
            }
        }
        Tail->CurrentBonusIndex = Enabled.Num() > 0 ? Enabled[FMath::RandHelper(Enabled.Num())] : -1;
    }
    // The clients' maps and compasses show the fares from everywhere (CurrentFares).
    bAlwaysRelevant = true;
    SetReplicates(true);
    SpawnPassenger();
    if (HasInteractionTimes())
    {
        InPickUpPoint->GetOnPlayerEndOverlapDelegate()->AddUObject(this, &ANitrogenFare::PickUpPointExited);
        InDropOffPoint->GetOnPlayerEndOverlapDelegate()->AddUObject(this, &ANitrogenFare::DropOffPointExited);
    }
    InPickUpPoint->SetTraversePointActive(true);
    ForceNetUpdate();
#endif
}

APawn* ANitrogenFare::SpawnPassengerPawn(UFortServerBotManagerAthena* BotManager, const FVector& Location, const FRotator& Rotation)
{
#if WITH_SERVER_CODE
    const FNitrogenBonusStat* const Tip = GetCurrentBonus();
    if (HasPassengerSpawnerData())
    {
        // The data's own cosmetic component is empty. Its controller (BP_PhoebeController_NonParticipant's child) is no
        // participant of the match.
        UFortAthenaAISpawnerDataComponentList* const ComponentList = static_cast<UFortAthenaAISpawnerDataComponentList*>(
            UFortAthenaAISpawnerData::CreateComponentListFromClass(PassengerSpawnerDataClass, reinterpret_cast<UObject*>(BotManager)));
        if (ComponentList && Tip)
        {
            ComponentList->OverrideComponentClass(Tip->CosmeticLoadoutData);
        }
        return ComponentList ? BotManager->SpawnAI(Location, Rotation, ComponentList) : nullptr;
    }
    UFortAthenaAIBotCustomizationData* const BotData = PassengerCustomizationData;
    UClass* const PawnClass = BotData ? static_cast<UClass*>(BotData->PawnClass) : nullptr;
    // Core's: NitrogenPassengerController_BP leaves the native default, a participant of the match, whom SpawnBot puts on one of
    // the playlist's teams and counts among the players left. Off in its class default before the first is made, SpawnBot
    // takes the branch the build has for the others (13.40 0x1FA0650: team 2, no count). Where Epic turned it off isn't
    // in the build.
    APawn* const PawnDefault = PawnClass ? Cast<APawn>(PawnClass->GetDefaultObject(false)) : nullptr;
    UClass* const ControllerClass = PawnDefault ? static_cast<UClass*>(PawnDefault->AIControllerClass) : nullptr;
    AFortAthenaAIBotController* const ControllerDefault = ControllerClass ? Cast<AFortAthenaAIBotController>(ControllerClass->GetDefaultObject(false)) : nullptr;
    if (!ControllerDefault || !AFortAthenaAIBotController::HasIsAnAthenaGameParticipant())
    {
        UE_LOG(LogNitrogenFare, Warning, TEXT("Joy Ride: %s has no bot controller, no passenger"), PawnClass ? *PawnClass->GetName() : TEXT("no pawn class"));
        return nullptr;
    }
    ControllerDefault->bIsAnAthenaGameParticipant = false;
    return BotManager->SpawnBot(Location, Rotation, BotData, Tip ? static_cast<FGameplayTag>(Tip->SkinGameplayTag) : FGameplayTag());
#else
    return nullptr;
#endif
}

void ANitrogenFare::SpawnPassenger()
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    AFortGameModeAthena* const GameMode = World ? Cast<AFortGameModeAthena>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (!GameMode)
    {
        return;
    }
    // A mode without bots may have no manager yet.
    if (!GameMode->GetServerBotManager())
    {
        GameMode->CreateServerBotManager(nullptr, nullptr);
    }
    UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(reinterpret_cast<UObject*>(this));
    if (!BotManager)
    {
        UE_LOG(LogNitrogenFare, Warning, TEXT("Joy Ride: no bot manager, no passenger"));
        return;
    }
    const FTransform Stop = static_cast<ANitrogenTraversePoint*>(PickUpPoint)->GetTransform();
    const float Yaw = static_cast<ANitrogenTraversePoint*>(PickUpPoint)->GetActorRotation().Yaw;
    // Both spawns turn a zero rotation down and stand the pawn on the ground (14.00 SpawnAI 0x201BF90).
    APawn* const Pawn = SpawnPassengerPawn(BotManager, Stop.GetLocation(), FRotator(0.0f, FMath::Abs(Yaw) < 1.0f ? 1.0f : Yaw, 0.0f));
    if (!Pawn)
    {
        UE_LOG(LogNitrogenFare, Warning, TEXT("Joy Ride: no passenger was made at %s"), *static_cast<ANitrogenTraversePoint*>(PickUpPoint)->GetName());
        return;
    }
    Passenger = Pawn;
    if (FNitrogenFareState* const State = StateOf(this))
    {
        State->StandingLocation = Pawn->GetTransform().GetLocation();
    }
    // Best guess: nobody can take a passenger out, which would leave a stop without one.
    Pawn->bCanBeDamaged = false;
    if (bDisablePassengerCollision.GetValueAtLevel(0.0f) > 0.0f)
    {
        // Without collision a walking pawn would fall through the ground.
        if (UCharacterMovementComponent* const Movement = static_cast<ACharacter*>(Pawn)->CharacterMovement)
        {
            Movement->SetMovementMode(0); // MOVE_None
        }
        Pawn->SetActorEnableCollision(false);
    }
    UClass* const ComponentClass = NitrogenPassengerPawnComponentClass;
    if (ComponentClass && ComponentClass->IsChildOf(UNitrogenPassengerPawnComponent::StaticClass()) && !GetPassengerComponent())
    {
        UCreativeQuickbarComponent::CreateFor(Pawn, ComponentClass);
    }
    if (UNitrogenPassengerPawnComponent* const Component = GetPassengerComponent())
    {
        Component->SetPassengerState(ENitrogenPassengerState::HailingCab);
        Component->SpawnFareValueIndicator(static_cast<uint8_t>(FMath::Clamp(static_cast<int32_t>(RewardValue), 0, 255)));
    }
    if (AFortAthenaMutator_Nitrogen* const Mutator = GetMutator())
    {
        Mutator->SetPassengerOnMap(Pawn, true);
    }
#endif
}

void ANitrogenFare::SeatPassenger(AFortAthenaVehicle* Vehicle)
{
#if WITH_SERVER_CODE
    APawn* const Pawn = Passenger;
    if (!Pawn)
    {
        return;
    }
    TStructArray<FAthenaCarPlayerSlot>* const Slots = PlayerSlotsOf(Vehicle);
    const int32_t NumSlots = Slots ? Slots->Num() : 0;
    int32_t Seat = PassengerSeatIndex;
    if (Seat < 0 || Seat >= NumSlots || Vehicle->GetPawnAtSeat(Seat))
    {
        // With a player in the passenger's seat, the first free one behind the driver's.
        Seat = -1;
        for (int32_t Index = 1; Index < NumSlots && Seat < 0; ++Index)
        {
            Seat = Vehicle->GetPawnAtSeat(Index) ? -1 : Index;
        }
    }
    // The passenger isn't the seat's Player, so the game takes it for a free one. This keeps a rider who changes seats out of
    // it; one who gets in from outside can still be given it.
    FNitrogenFareState* const State = StateOf(this);
    if (State && Seat >= 0 && FAthenaCarPlayerSlot::HasIsSelectable() && (*Slots)[Seat].bIsSelectable)
    {
        (*Slots)[Seat].bIsSelectable = false;
        State->MarkedSeat = Seat;
    }
    if (UCharacterMovementComponent* const Movement = static_cast<ACharacter*>(Pawn)->CharacterMovement)
    {
        Movement->SetMovementMode(0); // MOVE_None
    }
    Pawn->SetActorEnableCollision(false);
    USceneComponent* const Mesh = Vehicle->GetSkeletalMeshComponent();
    // Best guess: a full squad can still take a fare. The passenger rides along unseen, at the taxi's middle.
    Pawn->SetActorHiddenInGame(Seat < 0);
    Pawn->AttachToComponent(Mesh && Seat >= 0 ? Mesh : reinterpret_cast<AActor*>(Vehicle)->GetRootComponent(), EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld,
        Seat >= 0 ? static_cast<FName>((*Slots)[Seat].SeatSocket) : FName());
    // Best guess at bOffsetPlayerRelativeAttachLocation: the socket is where the feet go.
    UCapsuleComponent* const Capsule = static_cast<ACharacter*>(Pawn)->CapsuleComponent;
    if (Seat >= 0 && (*Slots)[Seat].bOffsetPlayerRelativeAttachLocation && Capsule && AActor::FindStaticFunction_K2_SetActorRelativeLocation())
    {
        Pawn->SetActorRelativeLocation(FVector(0.0f, 0.0f, Capsule->GetScaledCapsuleHalfHeight()));
    }
    if (UNitrogenPassengerPawnComponent* const Component = GetPassengerComponent())
    {
        Component->DisableFareValueIndicator();
        Component->SetPassengerState(ENitrogenPassengerState::VehicleSeated);
    }
#endif
}

void ANitrogenFare::UnseatPassenger(const FVector& Location, float Yaw)
{
#if WITH_SERVER_CODE
    if (FNitrogenFareState* const State = StateOf(this))
    {
        TStructArray<FAthenaCarPlayerSlot>* const Slots = PlayerSlotsOf(GetVehicle());
        if (Slots && State->MarkedSeat >= 0 && State->MarkedSeat < Slots->Num())
        {
            (*Slots)[State->MarkedSeat].bIsSelectable = true;
        }
        State->MarkedSeat = -1;
    }
    APawn* const Pawn = Passenger;
    if (!Pawn || Pawn->IsPendingKill())
    {
        return;
    }
    Pawn->DetachFromActor(EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld);
    Pawn->SetActorHiddenInGame(false);
    Pawn->SetActorLocationAndRotation(Location, FRotator(0.0f, Yaw, 0.0f), false, true);
#endif
}

void ANitrogenFare::BeginInteraction(AFortPlayerStateAthena* PlayerState, FTimerHandle& TimerHandle, float Time, bool bIsDropoff)
{
#if WITH_SERVER_CODE
    UWorld* const World = GetWorld();
    World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateUObject(this, &ANitrogenFare::OnInteractionComplete, TWeakObjectPtr<AFortPlayerStateAthena>(PlayerState), bIsDropoff), Time, false);
    UNitrogenPlayerComponent::FindFor(PlayerState)->BeginFareInteraction(this, World->GetGameState() ? World->GetGameState()->GetServerWorldTimeSeconds() : 0.0f, Time, GetCurrentBonusIndex(), bIsDropoff);
#endif
}

void ANitrogenFare::EndInteraction(AFortPlayerStateAthena* PlayerState, FTimerHandle& TimerHandle)
{
#if WITH_SERVER_CODE
    if (GetWorld())
    {
        GetWorld()->GetTimerManager().ClearTimer(TimerHandle);
    }
    if (UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(PlayerState))
    {
        Component->EndFareInteraction(this);
    }
#endif
}

void ANitrogenFare::OnInteractionComplete(TWeakObjectPtr<AFortPlayerStateAthena> WeakPlayerState, bool bIsDropoff)
{
    AFortPlayerStateAthena* const PlayerState = WeakPlayerState.Get();
    if (bIsDropoff)
    {
        EndDropOffInteraction(PlayerState);
        if (CanDropOff(PlayerState))
        {
            DropOffPassenger(PlayerState);
        }
        return;
    }
    EndPickUpInteraction(PlayerState);
    if (CanPickUp(PlayerState))
    {
        PickUpPassenger(PlayerState);
    }
}

// The point reports everyone in the vehicle when any pawn of it stops overlapping, one that gets in at the stop too.
static bool IsTaxiAt(const ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState)
{
    const AFortAthenaVehicle* const Vehicle = AFortAthenaMutator_Nitrogen::GetVehicleDrivenBy(PlayerState);
    return TraversePoint && Vehicle && TraversePoint->IsOverlappingActor(Vehicle);
}

void ANitrogenFare::PickUpPointExited(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState)
{
    if (!IsTaxiAt(TraversePoint, PlayerState))
    {
        EndPickUpInteraction(PlayerState);
    }
}

void ANitrogenFare::DropOffPointExited(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState)
{
    if (!IsTaxiAt(TraversePoint, PlayerState))
    {
        EndDropOffInteraction(PlayerState);
    }
}

void ANitrogenFare::EndPickUpInteraction(AFortPlayerStateAthena* PlayerState)
{
    if (FTimerHandle* const TimerHandle = GetPickupTimerHandles().Find(PlayerState))
    {
        EndInteraction(PlayerState, *TimerHandle);
        GetPickupTimerHandles().Remove(PlayerState);
    }
}

void ANitrogenFare::EndDropOffInteraction(AFortPlayerStateAthena* PlayerState)
{
    // Every rider of the taxi leaves the stop; the fare is the driver's.
    if (bPassengerPickedUp && PlayerState == static_cast<AFortPlayerStateAthena*>(AssignedPlayerState))
    {
        EndInteraction(PlayerState, DropOffTimerHandle);
    }
}

bool ANitrogenFare::CanPickUp(AFortPlayerStateAthena* PlayerState) const
{
    const AFortAthenaMutator_Nitrogen* const Mutator = GetMutator();
    const UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(PlayerState);
    const AFortAthenaVehicle* const Vehicle = AFortAthenaMutator_Nitrogen::GetVehicleDrivenBy(PlayerState);
    return StateOf(this) && Mutator && Component && Vehicle && !bPassengerPickedUp && !Component->GetCurrentFare() && !Mutator->FindFareIn(Vehicle)
        && Mutator->NitrogenGamePhase == ENitrogenGamePhase::Active;
}

void ANitrogenFare::PickUpPointOverlapped(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (TraversePoint != static_cast<ANitrogenTraversePoint*>(PickUpPoint) || !CanPickUp(PlayerState))
    {
        return;
    }
    const float Time = HasInteractionTimes() ? PickupTime.GetValueAtLevel(0.0f) : 0.0f;
    if (Time > 0.0f)
    {
        BeginInteraction(PlayerState, GetPickupTimerHandles().FindOrAdd(PlayerState), Time, false);
        return;
    }
    PickUpPassenger(PlayerState);
#endif
}

void ANitrogenFare::PickUpPassenger(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    // The other taxis at the stop were too late.
    if (HasInteractionTimes())
    {
        for (auto& Pair : GetPickupTimerHandles())
        {
            EndInteraction(Pair.Key, Pair.Value);
        }
        GetPickupTimerHandles().Empty();
    }
    FNitrogenFareState* const State = StateOf(this);
    AFortAthenaMutator_Nitrogen* const Mutator = GetMutator();
    UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(PlayerState);
    AFortAthenaVehicle* const Vehicle = AFortAthenaMutator_Nitrogen::GetVehicleDrivenBy(PlayerState);
    State->Vehicle = TWeakObjectPtr<AFortAthenaVehicle>(Vehicle);
    // The meter counts from the game state's world time (13.40 0x1231A10).
    State->StartTime = GetWorld() && GetWorld()->GetGameState() ? GetWorld()->GetGameState()->GetServerWorldTimeSeconds() : 0.0f;
    bPassengerPickedUp = true;
    AssignedPlayerState = PlayerState;
    ForceNetUpdate();
    Mutator->SetFareActive(this, true);
    Mutator->SetPassengerOnMap(Passenger, false);
    ANitrogenTraversePoint* const Stop = PickUpPoint;
    Stop->SetTraversePointActive(false);
    static_cast<ANitrogenTraversePoint*>(DropOffPoint)->SetTraversePointActive(true);
    SeatPassenger(Vehicle);
    // Nothing is left of a drive that ended with the taxi.
    State->BonusValue = 0.0f;
    if (FNitrogenBonusStat* const Tip = GetCurrentBonus())
    {
        Tip->GetValues().Empty();
    }
    Component->BeginFare(this, State->StartTime, GetCurrentBonusIndex(), 0);
    UE_LOG(LogNitrogenFare, Log, TEXT("Joy Ride: %s picks a fare up at %s, worth %d, fast within %.0f s"), *PlayerState->GetName(), *Stop->GetName(), static_cast<int32_t>(RewardValue), static_cast<float>(FastDeliveryTime));
#endif
}

bool ANitrogenFare::CanDropOff(AFortPlayerStateAthena* PlayerState) const
{
    const AFortAthenaMutator_Nitrogen* const Mutator = GetMutator();
    return Mutator && UNitrogenPlayerComponent::FindFor(PlayerState) && GetVehicle() && bPassengerPickedUp && PlayerState == static_cast<AFortPlayerStateAthena*>(AssignedPlayerState)
        && Mutator->NitrogenGamePhase == ENitrogenGamePhase::Active;
}

void ANitrogenFare::DropOffPointOverlapped(ANitrogenTraversePoint* TraversePoint, AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    if (TraversePoint != static_cast<ANitrogenTraversePoint*>(DropOffPoint) || !CanDropOff(PlayerState))
    {
        return;
    }
    const float Time = HasInteractionTimes() ? DropoffTime.GetValueAtLevel(0.0f) : 0.0f;
    if (Time > 0.0f)
    {
        BeginInteraction(PlayerState, DropOffTimerHandle, Time, true);
        return;
    }
    DropOffPassenger(PlayerState);
#endif
}

void ANitrogenFare::DropOffPassenger(AFortPlayerStateAthena* PlayerState)
{
#if WITH_SERVER_CODE
    FNitrogenFareState* const State = StateOf(this);
    AFortAthenaMutator_Nitrogen* const Mutator = GetMutator();
    UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(PlayerState);
    AFortAthenaVehicle* const Vehicle = GetVehicle();
    int32_t Points = RewardValue;
    Mutator->AddTeamScore(PlayerState, Points, ENitrogenScoreReason::FareReward_Base);
    const float Taken = GetWorld() && GetWorld()->GetGameState() ? GetWorld()->GetGameState()->GetServerWorldTimeSeconds() - State->StartTime : 0.0f;
    const bool bFast = Taken <= FastDeliveryTime;
    if (bFast)
    {
        Points += FastDeliveryBonusPoints;
        Mutator->AddTeamScore(PlayerState, FastDeliveryBonusPoints, ENitrogenScoreReason::FareReward_Bonus_FastDelivery);
    }
    const FNitrogenBonusStat* const Tip = GetCurrentBonus();
    const int32_t TipValue = static_cast<ANitrogenFareDataRepActor*>(Component->FareDataRepActor)->FareRepData.CurrentBonusValue;
    const bool bTip = Tip && Tip->IsBonusMet(static_cast<float>(TipValue));
    if (bTip)
    {
        Points += Tip->AwardPoints;
        Mutator->AddTeamScore(PlayerState, Tip->AwardPoints, Tip->ScoreReason);
    }
    Component->EndFare(Points);
    UE_LOG(LogNitrogenFare, Log, TEXT("Joy Ride: %s delivers a fare in %.0f s (fast within %.0f): %d points%s%s"), *PlayerState->GetName(), Taken, static_cast<float>(FastDeliveryTime), Points,
        bFast ? TEXT(", fast") : TEXT(""), bTip ? TEXT(", tipped") : TEXT(""));

    // Out on the taxi's right.
    const FTransform Taxi = reinterpret_cast<AActor*>(Vehicle)->GetTransform();
    const float Yaw = reinterpret_cast<AActor*>(Vehicle)->GetActorRotation().Yaw;
    UnseatPassenger(Taxi.GetLocation() + FRotator(0.0f, Yaw, 0.0f).Quaternion().RotateVector(FVector(0.0f, 250.0f, 100.0f)), Yaw);
    APawn* const Pawn = Passenger;
    if (Pawn && !Pawn->IsPendingKill())
    {
        Pawn->SetActorEnableCollision(true);
        if (UCharacterMovementComponent* const Movement = static_cast<ACharacter*>(Pawn)->CharacterMovement)
        {
            Movement->SetMovementMode(3); // MOVE_Falling
        }
    }
    if (UNitrogenPassengerPawnComponent* const PassengerComponent = GetPassengerComponent())
    {
        PassengerComponent->SetPassengerState(ENitrogenPassengerState::DroppedOff);
    }
    State->Vehicle = TWeakObjectPtr<AFortAthenaVehicle>();
    AssignedPlayerState = nullptr;
    Mutator->OnFareDelivered(this);
#endif
}

void ANitrogenFare::OnVehicleDestroyed(AActor* DestroyedVehicle)
{
#if WITH_SERVER_CODE
    FNitrogenFareState* const State = StateOf(this);
    ANitrogenTraversePoint* const Stop = PickUpPoint;
    AFortAthenaMutator_Nitrogen* const Mutator = GetMutator();
    if (!State || !Mutator || !Stop || !bPassengerPickedUp)
    {
        return;
    }
    if (HasInteractionTimes())
    {
        EndDropOffInteraction(AssignedPlayerState);
    }
    // Best guess: the passenger waits at the stop again.
    if (UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(AssignedPlayerState))
    {
        if (Component->GetCurrentFare() == this)
        {
            Component->EndFare(0);
        }
    }
    State->Vehicle = TWeakObjectPtr<AFortAthenaVehicle>();
    AssignedPlayerState = nullptr;
    bPassengerPickedUp = false;
    Mutator->SetFareActive(this, false);
    Mutator->SetPassengerOnMap(Passenger, true);
    UnseatPassenger(State->StandingLocation, Stop->GetActorRotation().Yaw);
    if (UNitrogenPassengerPawnComponent* const Component = GetPassengerComponent())
    {
        Component->SetPassengerState(ENitrogenPassengerState::HailingCab);
        Component->SpawnFareValueIndicator(static_cast<uint8_t>(FMath::Clamp(static_cast<int32_t>(RewardValue), 0, 255)));
    }
    Stop->SetTraversePointActive(true);
    Mutator->ReleaseDropOffPoint(DropOffPoint);
    ForceNetUpdate();
    UE_LOG(LogNitrogenFare, Log, TEXT("Joy Ride: a taxi with a fare is gone, the passenger is back at %s"), *Stop->GetName());
#endif
}

void ANitrogenFare::OnDriverSeated(AFortPlayerStateAthena* Driver)
{
#if WITH_SERVER_CODE
    // At the pick-up already, the taxi doesn't overlap it anew. A wait under way goes on.
    if (IsTaxiAt(PickUpPoint, Driver) && !(HasInteractionTimes() && GetPickupTimerHandles().Contains(Driver)))
    {
        PickUpPointOverlapped(PickUpPoint, Driver);
    }
#endif
}

void ANitrogenFare::OnVehicleDriverChanged(AFortPlayerStateAthena* NewDriver)
{
#if WITH_SERVER_CODE
    FNitrogenFareState* const State = StateOf(this);
    AFortPlayerStateAthena* const OldDriver = AssignedPlayerState;
    if (!State || !bPassengerPickedUp || OldDriver == NewDriver)
    {
        return;
    }
    if (HasInteractionTimes())
    {
        EndDropOffInteraction(OldDriver);
    }
    // Best guess: the passenger stays in the taxi and the fare is whoever's drives it.
    if (UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(OldDriver))
    {
        if (Component->GetCurrentFare() == this)
        {
            Component->EndFare(0);
        }
    }
    // The tip's count goes with the fare: the build adds to the driver's own entry.
    FNitrogenBonusStat* const Tip = GetCurrentBonus();
    if (Tip && OldDriver)
    {
        State->BonusValue = Tip->GetValues().FindRef(OldDriver);
    }
    if (Tip && NewDriver)
    {
        Tip->GetValues().Add(NewDriver, State->BonusValue);
    }
    AssignedPlayerState = NewDriver;
    ForceNetUpdate();
    if (UNitrogenPlayerComponent* const Component = UNitrogenPlayerComponent::FindFor(NewDriver))
    {
        Component->BeginFare(this, State->StartTime, GetCurrentBonusIndex(), static_cast<int32_t>(State->BonusValue));
    }
    // At the drop-off already, the taxi doesn't overlap it anew.
    if (IsTaxiAt(DropOffPoint, NewDriver))
    {
        DropOffPointOverlapped(DropOffPoint, NewDriver);
    }
#endif
}

void ANitrogenFare::Despawn()
{
#if WITH_SERVER_CODE
    // Best guess at Epic's way out: the pawn dies. NitrogenPassengerPawn_BP turns off everything a death shows or leaves (the
    // kill feed, the elimination indicator, points, analytics, items), and its component plays the clients' death effects.
    APawn* const Pawn = Passenger;
    if (AFortPawn* const FortPawn = Pawn && !Pawn->IsPendingKill() ? Cast<AFortPawn>(Pawn) : nullptr)
    {
        Pawn->bCanBeDamaged = true;
        FortPawn->ForceKillWithReason(FGameplayTag(), nullptr, nullptr);
    }
    Passenger = nullptr;
    Destroy();
#endif
}
