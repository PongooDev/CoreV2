#pragma once

#include "GameFramework/Pawn.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Containers/Map.h"
#include "UObject/ScriptDelegates.h"

class AFortPawn;
class AFortPlayerPawn;
class IFortVehicleInterface;
class UFortVehicleSeatWeaponComponent;
class UFortWeaponItemDefinition;

// The physics state a vehicle's driver sends the server: FReplicatedAthenaVehiclePhysicsState to 8.40,
// FReplicatedPhysicsPawnState from 8.50, the same 0x40 bytes and offsets in every SDK from 4.2 to 11.21. The driver's
// client fills it from its body (4.1 0xA381C0): Translation and Rotation are the body's ComponentToWorld,
// LinearVelocity is GetPhysicsLinearVelocity and AngularVelocity is GetPhysicsAngularVelocityInRadians (radians per
// second). 4.4.2 to 11.20 send Rotation encoded (see ReceivedRotation in FortAthenaVehicle.cpp).
struct alignas(16) FReplicatedAthenaVehiclePhysicsState
{
    FVector Translation;
    FQuat Rotation;
    FVector LinearVelocity;
    FVector AngularVelocity;
    uint16_t SyncKey = 0;
};
static_assert(sizeof(FReplicatedAthenaVehiclePhysicsState) == 0x40);

// The driver's input (throttle, steering, sprint, jump, look direction). Its layout changes between builds (4.2: 0x14
// bytes, 4.4-4.5: 0x24), so Core copies it by the reflected size and never reads its fields.
struct FReplicatedAthenaVehicleInputState
{
    DefineUnrealStruct(FReplicatedAthenaVehicleInputState, FortniteGame)
};

// Battle Royale's vehicles (the shopping cart, ShoppingCartVehicleSK_C : AFortAthenaSKPushVehicle, and its kin, 4.x+).
// The driver's client simulates the vehicle and sends its input and its body's state through ServerUpdateInputParams
// and ServerUpdatePhysicsParams.
class AFortAthenaVehicle : public APawn
{
    DefineUnrealClass(AFortAthenaVehicle, FortniteGame)
    DefineUFunction(ServerUpdatePhysicsParams)
    // 9.20 (CL-6822798) renames it AFortPhysicsPawn::ServerMove (21.40 slot 261), same FReplicatedPhysicsPawnState,
    // same slot as 9.10's (0xEB, the shared empty function; exec 0x1CD4CA0).
    DefineUFunction(ServerMove)
    DefineUFunction(ServerUpdateInputParams)
    DefineUFunction(ServerUsingRiftPortal)
    DefineUStructProperty(FReplicatedAthenaVehicleInputState, ReplicatedInputParams)
    DefineUFunction(IsAsleep)
    DefineUFunction(GetSeatWeaponComponent)
    DefineUFunction(GetPawnAtSeat)

public:
    // Broadcast when the vehicle runs out of health (DeadVehicle, InTags, EventInstigator, DamageCauser), and when its
    // SquadId changes (OldID, NewID). 8.40's Air Royale mutator listens to both on its planes.
    DefineUProperty(FMulticastScriptDelegate, OnHandleOutOfHealthDelegate)
    DefineUProperty(FMulticastScriptDelegate, OnVehicleSquadChanged)
    static bool HasPlaneDelegates() { return StaticClass() && Member_OnHandleOutOfHealthDelegate.IsAvailable() && Member_OnVehicleSquadChanged.IsAvailable() && FindStaticFunction_IsAsleep(); }
    // A vehicle starts asleep (BeginPlay puts it to sleep, 8.40 0xEE5F8A) and wakes when something moves it.
    bool IsAsleep() const;

    void ServerUpdatePhysicsParams_Implementation(const FReplicatedAthenaVehiclePhysicsState& InState);
    void ServerMove_Implementation(const FReplicatedAthenaVehiclePhysicsState& InState);
    void ServerUpdateInputParams_Implementation(const FReplicatedAthenaVehicleInputState& InState);
    // The driver's client took the vehicle through a rift: tells the rift (IVehicleTeleportPortal::NotifyTeleportedVehicle).
    void ServerUsingRiftPortal_Implementation(AActor* RiftPortal);

    // IFortVehicleInterface::OnExitVehicle (21.40's name and signature), restored where its seat weapon step is stripped
    // (9.10+): the seat's weapon component takes back the weapon its seat gave.
    void OnExitVehicle(AFortPawn* Pawn, int32_t SeatIdx);
    // IFortVehicleInterface::PostPawnExitSeat (21.40's name and signature), restored where it runs after a seat change and
    // the seat's weapon step is stripped (11.20): the old seat's weapon component takes back the weapon its seat gave.
    void PostPawnExitSeat(AFortPawn* Pawn, int32_t SeatIdx);
    UFortVehicleSeatWeaponComponent* GetSeatWeaponComponent(int32_t SeatIndex) const;
    // IFortVehicleInterface::SetVehicleSeatWeaponOverride (21.40's name and signature; the pawn is the seat's).
    void SetVehicleSeatWeaponOverride(UFortWeaponItemDefinition* WeaponOverride, int32_t SeatIdx, int32_t ItemLevel);
    // The build's own (unreflected; 21.40's name and signature): seats the pawn in SeatIdx (-1: the seat the vehicle's seat
    // component picks for it) when CanForcePawnToSeat allows. The Air Royale mutator's SeatPlayer seats through it.
    // False where it refused or the slot wasn't found (HasForceSeatSinglePawn).
    bool ForceSeatSinglePawn(AFortPlayerPawn* Pawn, int32_t SeatIdx);
    static bool HasForceSeatSinglePawn();

    static void HookVTables();
    // After UFortVehicleSeatWeaponComponent::HookVTables, which finds the seat weapon's slots.
    static void HookVehicleInterfaceVTables();
    // IFortVehicleInterface::OnExitVehicle's slot once HookVehicleInterfaceVTables found it, else -1.
    static int32_t OnExitVehicleSlot() { return OnExitVehicleIndex; }

private:
    using FOnExitVehicleFunction = void (*)(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx);
    // Each class's own, by its interface vtable.
    static inline TMap<void**, FOnExitVehicleFunction> OnExitVehicleOGs;
    static inline TMap<void**, FOnExitVehicleFunction> PostPawnExitSeatOGs;
    // IFortVehicleInterface's offset in the vehicle (9.10 and 9.20: +0x3B8).
    static inline ptrdiff_t VehicleInterfaceOffset = 0;
    static inline int32_t OnExitVehicleIndex = -1;
    static void OnExitVehicleHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx);
    static void PostPawnExitSeatHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx);
    static void ServerUpdatePhysicsParams_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehiclePhysicsState& InState);
    static void ServerMove_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehiclePhysicsState& InState);
    static void ServerUpdateInputParams_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehicleInputState& InState);
    static void ServerUsingRiftPortal_ImplementationHK(AFortAthenaVehicle* This, AActor* RiftPortal);
};
