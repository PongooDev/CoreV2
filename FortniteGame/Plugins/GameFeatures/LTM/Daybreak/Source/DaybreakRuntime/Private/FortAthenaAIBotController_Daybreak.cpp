#include "pch.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Athena/Mutators/FortAthenaMutator_AdHocSquads.h"
#include "Containers/Map.h"
#include "DaybreakVehiclePartReplacementComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAthenaMutator_Daybreak.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "Vehicles/FortVehicleSeatComponent.h"

// Impossible Escape's (16.40) objective for the player bots. Epic gave the mode none, and its AI has no evaluator for a
// vehicle, a part or an exit, so this runs as Core's other objectives do, from UsePowers' timer. A bot never flies: it finds
// parts, installs them and rides with a player of its squad.

DEFINE_LOG_CATEGORY_STATIC(LogDaybreakBots, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDaybreakBots)

#if WITH_SERVER_CODE
struct FDaybreakBot
{
    // The part it goes for, and when it gives up on one it can't get to.
    TWeakObjectPtr<AFortPickup> Part;
    float PartUntil = 0.0f;
    TWeakObjectPtr<AFortPickup> UnreachablePart;
    // Guards near by: its tree fights them until then, and from then to GuardsAgain it runs on past them.
    float GuardsUntil = 0.0f;
    float GuardsAgain = 0.0f;
    bool bAboard = false;
    bool bEscaped = false;
};
static TMap<TWeakObjectPtr<AFortAthenaAIBotController>, FDaybreakBot> DaybreakBots;

static FDaybreakBot& DaybreakBotOf(AFortAthenaAIBotController* Bot)
{
    const TWeakObjectPtr<AFortAthenaAIBotController> Key(Bot);
    if (!DaybreakBots.Contains(Key))
    {
        for (auto It = DaybreakBots.CreateIterator(); It; ++It)
        {
            if (!It.Key().IsValid())
            {
                It.RemoveCurrent();
            }
        }
    }
    return DaybreakBots.FindOrAdd(Key);
}

static FVector LocationOf(const AActor* Actor)
{
    return Actor->GetTransform().GetLocation();
}

// The island's parts, those a dead or leaving player dropped among them, which LevelExitVehiclePartsList doesn't have. Looked
// for at most every 10 s, for all bots at once.
static const TArray<TWeakObjectPtr<AFortPickup>>& GetPartPickups(AFortAthenaMutator_Daybreak* Mutator, float Now)
{
    static TArray<TWeakObjectPtr<AFortPickup>> Parts;
    static TWeakObjectPtr<AFortAthenaMutator_Daybreak> PartsOf;
    static float LookedAt = 0.0f;
    if (PartsOf.Get() != Mutator || Now - LookedAt > 10.0f)
    {
        PartsOf = TWeakObjectPtr<AFortAthenaMutator_Daybreak>(Mutator);
        LookedAt = Now;
        Parts.Empty();
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(Mutator, AFortPickup::StaticClass()))
        {
            AFortPickup* const Pickup = reinterpret_cast<AFortPickup*>(Actor);
            if (Pickup && AFortAthenaMutator_Daybreak::IsLevelExitVehiclePart(Pickup->PrimaryPickupItemEntry.ItemDefinition))
            {
                Parts.Add(TWeakObjectPtr<AFortPickup>(Pickup));
            }
        }
    }
    return Parts;
}

// The helicopter nearest to Location that still needs Part (any part without one).
static AActor* FindVehicleToRepair(AFortAthenaMutator_Daybreak* Mutator, const UFortItemDefinition* Part, const FVector& Location)
{
    AActor* Nearest = nullptr;
    for (AActor* const Vehicle : Mutator->GetGameplayActors(EDaybreakGameplayActorType::LevelExitVehicle))
    {
        UDaybreakVehiclePartReplacementComponent* const Component = UDaybreakVehiclePartReplacementComponent::FindFor(Vehicle);
        if (Component && static_cast<TArray<UFortItemDefinition*>&>(Component->ItemsRequiredToRepairVehicle).Contains(const_cast<UFortItemDefinition*>(Part))
            && (!Nearest || FVector::Dist(Location, LocationOf(Vehicle)) < FVector::Dist(Location, LocationOf(Nearest))))
        {
            Nearest = Vehicle;
        }
    }
    return Nearest;
}

static bool HasPlayerOfSquadAboard(const FDaybreakLevelExitVehicleData& Data, const AFortPlayerStateAthena* BotPlayerState)
{
    return static_cast<const TArray<AActor*>&>(Data.PlayerStatesInVehicle).ContainsByPredicate([BotPlayerState](AActor* Actor)
    {
        const AFortPlayerStateAthena* const State = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(Actor));
        return State && static_cast<uint8_t>(State->SquadId) == static_cast<uint8_t>(BotPlayerState->SquadId) && Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(State->GetOwner()));
    });
}

// A free seat behind the driver's (0), -1 without one.
static int32_t FindPassengerSeat(AFortAthenaVehicle* Vehicle)
{
    const TArray<UActorComponent*> Seats = UFortVehicleSeatComponent::IsAvailable() && AFortAthenaVehicle::HasGetPawnAtSeat()
        ? reinterpret_cast<AActor*>(Vehicle)->GetComponentsByClass(UFortVehicleSeatComponent::StaticClass()) : TArray<UActorComponent*>();
    const int32_t NumSlots = Seats.Num() > 0 ? static_cast<TStructArray<FAthenaCarPlayerSlot>&>(static_cast<UFortVehicleSeatComponent*>(Seats[0])->PlayerSlots).Num() : 0;
    for (int32_t Index = 1; Index < NumSlots; ++Index)
    {
        if (!Vehicle->GetPawnAtSeat(Index))
        {
            return Index;
        }
    }
    return -1;
}

static bool HasGuardNear(AFortAthenaMutator_Daybreak* Mutator, const FVector& Location)
{
    for (const EDaybreakGameplayActorType Type : { EDaybreakGameplayActorType::LevelExitVehiclePartGuardNPC, EDaybreakGameplayActorType::LevelExitVehicleGuardNPC })
    {
        for (AActor* const Actor : Mutator->GetGameplayActors(Type))
        {
            const AFortPawn* const Guard = Cast<AFortPawn>(reinterpret_cast<UObject*>(Actor));
            if (Guard && !Guard->IsDead() && FVector::Dist(Location, LocationOf(Actor)) < 2500.0f)
            {
                return true;
            }
        }
    }
    return false;
}
#endif

void AFortAthenaAIBotController::StopBehaviorTree()
{
#if WITH_SERVER_CODE
    StopMovement();
    static UProperty* const BrainProperty = AAIController::StaticClass()->FindPropertyByName(FName(L"BrainComponent", FNAME_Find));
    UObject* const Brain = BrainProperty ? *BrainProperty->ContainerPtrToValuePtr<UObject*>(this) : nullptr;
    if (UFunction* const StopLogic = Brain ? Brain->FindFunction(FName(L"StopLogic")) : nullptr)
    {
        Reflection::FParams Params(StopLogic, true);
        Params.Call(Brain);
    }
#endif
}

bool AFortAthenaAIBotController::BoardVehicle(AActor* VehicleActor)
{
#if WITH_SERVER_CODE
    AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(reinterpret_cast<UObject*>(VehicleActor));
    AFortPlayerPawn* const BotPawn = Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn)));
    const int32_t Seat = Vehicle && BotPawn && AFortAthenaVehicle::HasForceSeatSinglePawn() ? FindPassengerSeat(Vehicle) : -1;
    if (Seat < 0)
    {
        return false;
    }
    // ForceSeatSinglePawn (16.40 0x4535724) seats a pawn as the vehicle's own interaction does (0x453D330), which would give a
    // bot the driver's seat where that is free. Neither asks for a player's controller.
    StopBehaviorTree();
    const bool bSeated = Vehicle->ForceSeatSinglePawn(BotPawn, Seat);
    UE_LOG(LogDaybreakBots, Log, TEXT("Impossible Escape: %s %s seat %d of %s"), *GetName(), bSeated ? TEXT("rides in") : TEXT("isn't let into"), Seat, *reinterpret_cast<UObject*>(VehicleActor)->GetName());
    if (!bSeated)
    {
        RunBehaviorTree(nullptr);
    }
    return bSeated;
#else
    return false;
#endif
}

bool AFortAthenaAIBotController::RunToEscape()
{
#if WITH_SERVER_CODE
    AFortAthenaMutator_Daybreak* const Mutator = AFortAthenaMutator_Daybreak::GetCurrent();
    AFortPlayerPawn* const BotPawn = Mutator && IsAnAthenaGameParticipant() ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Pawn))) : nullptr;
    AFortPlayerStateAthena* const BotPlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerState)));
    AFortInventory* const BotInventory = Inventory;
    if (!BotPawn || !BotPlayerState || !BotInventory || !UDaybreakVehiclePartReplacementComponent::IsAvailable()
        || static_cast<uint8_t>(Mutator->DaybreakPhase) != static_cast<uint8_t>(EDaybreakPhase::MatchInProgress))
    {
        return false;
    }
    FDaybreakBot& State = DaybreakBotOf(this);
    if (State.bEscaped)
    {
        return true;
    }
    const float Now = GetWorld()->GetTimeSeconds();
    const FVector Location = LocationOf(reinterpret_cast<AActor*>(BotPawn));

    // Aboard: it rides for as long as a player of its squad does, and gets out where the helicopter stands.
    if (AActor* const Ridden = BotPawn->GetVehicleActor())
    {
        State.bAboard = true;
        const FDaybreakLevelExitVehicleData* const Data = Mutator->FindLevelExitVehicle(Ridden);
        if (Data && !HasPlayerOfSquadAboard(*Data, BotPlayerState) && Ridden->GetVelocity().Size() < 100.0f)
        {
            BotPawn->ServerOnExitVehicle();
        }
        return true;
    }
    if (State.bAboard)
    {
        State.bAboard = false;
        RunBehaviorTree(nullptr);
    }

    TStructArray<FDaybreakLevelExitVehicleData>& Vehicles = Mutator->LevelExitVehicleDataList.Entries;
    for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
    {
        AActor* const Vehicle = Vehicles[Index].LevelExitVehicle;
        const UDaybreakVehiclePartReplacementComponent* const Component = UDaybreakVehiclePartReplacementComponent::FindFor(Vehicle);
        // One that flies off is followed on the ground by RunToSquad.
        if (!Component || Component->GetTotalPartsNeeded() > 0 || !HasPlayerOfSquadAboard(Vehicles[Index], BotPlayerState) || FVector::Dist(Location, LocationOf(Vehicle)) > 5000.0f)
        {
            continue;
        }
        if (FVector::Dist(Location, LocationOf(Vehicle)) > 700.0f)
        {
            const FVector Spot = LocationOf(Vehicle);
            RunToObjective(&Spot, 500.0f, 0.0f, true);
            return true;
        }
        RunToObjective(nullptr, 0.0f);
        if (BoardVehicle(Vehicle))
        {
            return true;
        }
    }

    const AFortPawn* Player = nullptr;
    for (AActor* const Actor : AFortAthenaMutator_AdHocSquads::IsAvailable() ? UGameplayStatics::GetAllActorsOfClass(this, AFortAthenaMutator_AdHocSquads::StaticClass()) : TArray<AActor*>())
    {
        Player = static_cast<AFortAthenaMutator_AdHocSquads*>(reinterpret_cast<UObject*>(Actor))->GetNearestSquadPlayer(BotPlayerState, Location);
    }
    const FVector Middle = Player ? LocationOf(reinterpret_cast<const AActor*>(Player)) : Location;

    // A part it carries goes to the helicopter that needs it, the one nearest to its squad's player.
    AActor* Objective = nullptr;
    float Inside = 0.0f;
    const TArray<UFortWorldItem*> Items = static_cast<FFortItemList&>(BotInventory->Inventory).ItemInstances;
    for (UFortWorldItem* const Item : Items)
    {
        UFortItemDefinition* const Definition = Item ? static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) : nullptr;
        AActor* const Vehicle = AFortAthenaMutator_Daybreak::IsLevelExitVehiclePart(Definition) ? FindVehicleToRepair(Mutator, Definition, Middle) : nullptr;
        if (!Vehicle)
        {
            continue;
        }
        if (FVector::Dist(Location, LocationOf(Vehicle)) < 700.0f)
        {
            UDaybreakVehiclePartReplacementComponent::FindFor(Vehicle)->AttemptInstallVehiclePart(reinterpret_cast<AActor*>(BotPlayerState), Definition);
            continue;
        }
        Objective = Vehicle;
        Inside = 500.0f;
    }

    if (!Objective)
    {
        // The nearest part a helicopter still needs and no other bot goes for; with a player, only within 100 m of them.
        AFortPickup* Best = nullptr;
        for (const TWeakObjectPtr<AFortPickup>& Weak : GetPartPickups(Mutator, Now))
        {
            AFortPickup* const Part = Weak.Get();
            if (!Part || Part == State.UnreachablePart.Get() || (AFortPickup::HasPickedUp() && Part->bPickedUp) || (Player && FVector::Dist(Middle, LocationOf(Part)) > 10000.0f)
                || (Best && FVector::Dist(Location, LocationOf(Best)) <= FVector::Dist(Location, LocationOf(Part))) || !FindVehicleToRepair(Mutator, Part->PrimaryPickupItemEntry.ItemDefinition, Middle))
            {
                continue;
            }
            bool bTaken = false;
            for (const auto& Other : DaybreakBots)
            {
                bTaken = bTaken || (Other.Value.Part.Get() == Part && Other.Key.IsValid() && Other.Key.Get() != this && static_cast<APawn*>(Other.Key.Get()->Pawn));
            }
            Best = bTaken ? Best : Part;
        }
        if (Best && Best != State.Part.Get())
        {
            // A run is some 500 a second; twice that and a fight on the way.
            State.PartUntil = Now + 90.0f + FVector::Dist(Location, LocationOf(Best)) / 250.0f;
            UE_LOG(LogDaybreakBots, Log, TEXT("Impossible Escape: %s goes for %s"), *GetName(), *Best->GetName());
        }
        State.Part = TWeakObjectPtr<AFortPickup>(Best);
        if (Best && Now > State.PartUntil)
        {
            State.UnreachablePart = State.Part;
            State.Part = TWeakObjectPtr<AFortPickup>();
            return RunToObjective(nullptr, 0.0f);
        }
        if (Best && FVector::Dist(Location, LocationOf(Best)) < 300.0f)
        {
            UClass* const OwnerInterface = UFortInventoryOwnerInterface::StaticClass();
            IFortInventoryOwnerInterface* const InventoryOwner = OwnerInterface && Natives::UObject_GetInterfaceAddress
                ? static_cast<IFortInventoryOwnerInterface*>(Natives::UObject_GetInterfaceAddress(reinterpret_cast<UObject*>(this), OwnerInterface)) : nullptr;
            if (InventoryOwner)
            {
                UE_LOG(LogDaybreakBots, Log, TEXT("Impossible Escape: %s takes %s"), *GetName(), *reinterpret_cast<UObject*>(static_cast<UFortItemDefinition*>(Best->PrimaryPickupItemEntry.ItemDefinition))->GetName());
                Best->GivePickupTo(InventoryOwner, true);
                State.Part = TWeakObjectPtr<AFortPickup>();
            }
            return true;
        }
        Objective = Best;
        Inside = 200.0f;
    }
    if (!Objective)
    {
        // RunToSquad's, or the tree's.
        return false;
    }
    // RunToObjective looks for players only, and its look at the tree's alert level would leave a bot in a fight with a guard it
    // can't get for good.
    if (Now > State.GuardsAgain && HasGuardNear(Mutator, Location))
    {
        State.GuardsUntil = Now + 20.0f;
        State.GuardsAgain = Now + 45.0f;
    }
    const FVector Spot = LocationOf(Objective);
    RunToObjective(Now < State.GuardsUntil ? nullptr : &Spot, Inside, 0.0f, Now < State.GuardsAgain);
    return true;
#else
    return false;
#endif
}

void AFortAthenaAIBotController::HandleEscaped()
{
#if WITH_SERVER_CODE
    FDaybreakBot& State = DaybreakBotOf(this);
    AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(reinterpret_cast<UObject*>(this));
    if (State.bEscaped || !GameMode)
    {
        return;
    }
    State.bEscaped = true;
    // As a player's removal, without the win check: the mode's own follows.
    using FRemoveFromAliveBots = void (*)(AFortGameModeAthena* This, AFortAthenaAIBotController* BotController, bool bIsTeamSwitching);
    static const FRemoveFromAliveBots RemoveFromAliveBots = reinterpret_cast<FRemoveFromAliveBots>(Finder::RemoveFromAliveBotsOfManager());
    if (RemoveFromAliveBots)
    {
        RemoveFromAliveBots(GameMode, this, true);
    }
    UE_LOG(LogDaybreakBots, Log, TEXT("Impossible Escape: %s has escaped%s"), *GetName(), RemoveFromAliveBots ? TEXT("") : TEXT(" (still counted among the bots left)"));
#endif
}
