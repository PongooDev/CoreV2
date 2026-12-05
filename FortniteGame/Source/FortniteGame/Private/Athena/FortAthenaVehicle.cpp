#include "pch.h"
#include "Athena/FortAthenaVehicle.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

DEFINE_LOG_CATEGORY_STATIC(LogVehicles, Log, All);

namespace
{
    // A shopping cart went wild while its rider got in and out quickly (#336). The server only takes a driver's state from
    // the connection that owns the vehicle (FObjectReplicator::ReceivedRPC rejects a server RPC without bNetOwner, 4.5
    // 0x21086D0), and only the driver's seat gives the vehicle an owner (4.5 0xA43D00 sets it, 0xA43850 and the seat
    // change 0xA43930 clear it). What isn't known is whether the jumps come from the driver's states or from the server's
    // own simulation between them, so the large ones are logged, each against the state the server last took.
    struct FAppliedPhysicsState
    {
        FVector Translation;
        FQuat Rotation;
        float ServerTime = 0.0f;
        int32_t Logged = 0;
    };
    std::unordered_map<const AFortAthenaVehicle*, FAppliedPhysicsState> AppliedPhysicsStates;

    constexpr int32_t MaxLoggedPhysicsJumps = 40;
    constexpr float MaxServerDrift = 100.0f;
    constexpr float MaxServerTurn = 30.0f;
    constexpr float MaxDriverStep = 200.0f;
    constexpr float MaxDriverTurn = 45.0f;
    constexpr float NewDriveGap = 1.0f;

    // The angle between two rotations, in degrees.
    float AngleBetween(const FQuat& A, const FQuat& B)
    {
        const float Dot = std::min(1.0f, std::fabs(A.X * B.X + A.Y * B.Y + A.Z * B.Z + A.W * B.W));
        return 2.0f * std::acos(Dot) * (180.0f / 3.14159265f);
    }

    // How upright a rotation leaves the vehicle: its up axis's Z (1 upright, 0 on its side, -1 upside down).
    float UpZ(const FQuat& Rotation)
    {
        return Rotation.RotateVector(FVector(0.0f, 0.0f, 1.0f)).Z;
    }

    void LogPhysicsJump(AFortAthenaVehicle* Vehicle, const FReplicatedAthenaVehiclePhysicsState& InState)
    {
        UWorld* World = Vehicle->GetWorld();
        const float Now = World ? World->GetTimeSeconds() : 0.0f;
        const FTransform Current = Vehicle->GetTransform();
        if (AppliedPhysicsStates.size() > 256)
        {
            AppliedPhysicsStates.clear();
        }

        auto Found = AppliedPhysicsStates.find(Vehicle);
        if (Found != AppliedPhysicsStates.end())
        {
            FAppliedPhysicsState& Last = Found->second;
            const float Gap = Now - Last.ServerTime;
            const float ServerDrift = (Current.Translation - Last.Translation).Size();
            const float ServerTurn = AngleBetween(Current.Rotation, Last.Rotation);
            const float DriverStep = (InState.Translation - Last.Translation).Size();
            const float DriverTurn = AngleBetween(InState.Rotation, Last.Rotation);
            if (Gap >= NewDriveGap || ServerDrift > MaxServerDrift || ServerTurn > MaxServerTurn || DriverStep > MaxDriverStep || DriverTurn > MaxDriverTurn)
            {
                if (Last.Logged < MaxLoggedPhysicsJumps)
                {
                    ++Last.Logged;
                    AActor* Owner = Vehicle->GetOwner();
                    UE_LOG(LogVehicles, Warning, TEXT("ServerUpdatePhysicsParams: %s from %s after %.2fs: since the last state the server moved it %.0f and turned it %.0f deg (up %.2f), the driver moves it %.0f and turns it %.0f deg (up %.2f) to (%.0f, %.0f, %.0f), velocity (%.0f, %.0f, %.0f)"),
                        *Vehicle->GetName(), Owner ? *Owner->GetName() : TEXT("no owner"), Gap, ServerDrift, ServerTurn, UpZ(Current.Rotation), DriverStep, DriverTurn, UpZ(InState.Rotation),
                        InState.Translation.X, InState.Translation.Y, InState.Translation.Z, InState.LinearVelocity.X, InState.LinearVelocity.Y, InState.LinearVelocity.Z);
                }
                else if (Last.Logged == MaxLoggedPhysicsJumps)
                {
                    // Said once, so a log that stops here isn't read as the vehicle having stopped (#927: a ride's exit
                    // looked like one because the limit had been reached).
                    ++Last.Logged;
                    UE_LOG(LogVehicles, Warning, TEXT("ServerUpdatePhysicsParams: %s's jumps are no longer logged past %d, so what happens after this line is not in the log"),
                        *Vehicle->GetName(), MaxLoggedPhysicsJumps);
                }
            }
        }

        FAppliedPhysicsState& Applied = AppliedPhysicsStates[Vehicle];
        Applied.Translation = InState.Translation;
        Applied.Rotation = InState.Rotation;
        Applied.ServerTime = Now;
    }

    // The shopping cart flipped and was thrown around (#336) because the server set the rotation the driver sends as it
    // arrives, but the driver's client doesn't send its body's rotation as it is. Its sender (4.4.2 0x5667C28, 4.5
    // 0x578247B, both behind the obfuscated sender whose call to ServerUpdatePhysicsParams is at 4.4.2 0xE02069 and
    // 4.5 0x56E1D38) normalizes it and then sends X + 2.5, Y * 0.3, Z - 2 and W * -1.2; the struct's NetSerialize
    // (4.5 0xA41140) carries the four floats unchanged. Translation and the velocities are sent as they are.
    constexpr float SentRotationXOffset = 2.5f;
    constexpr float SentRotationYScale = 0.3f;
    constexpr float SentRotationZOffset = -2.0f;
    constexpr float SentRotationWScale = -1.2f;

    // The driver's body rotation from the one it sent. An encoded rotation's X is at least 1.5 and its Z at most -1, so
    // its size is never near 1; a rotation that is already a unit quaternion (a build that sends it as it is) is kept.
    FQuat ReceivedRotation(const FQuat& Sent)
    {
        const float SentSizeSquared = Sent.X * Sent.X + Sent.Y * Sent.Y + Sent.Z * Sent.Z + Sent.W * Sent.W;
        FQuat Rotation = Sent;
        if (SentSizeSquared > 2.0f)
        {
            Rotation.X = Sent.X - SentRotationXOffset;
            Rotation.Y = Sent.Y / SentRotationYScale;
            Rotation.Z = Sent.Z - SentRotationZOffset;
            Rotation.W = Sent.W / SentRotationWScale;
        }

        const float SizeSquared = Rotation.X * Rotation.X + Rotation.Y * Rotation.Y + Rotation.Z * Rotation.Z + Rotation.W * Rotation.W;
        if (SizeSquared <= 1e-8f)
        {
            return FQuat();
        }
        const float Scale = 1.0f / std::sqrt(SizeSquared);
        Rotation.X *= Scale;
        Rotation.Y *= Scale;
        Rotation.Z *= Scale;
        Rotation.W *= Scale;
        return Rotation;
    }
}

// Leaving a vehicle put the player back where they got in (#332). The driver's client simulates the vehicle and sends
// its body's state through ServerUpdatePhysicsParams, but the client builds strip the server's side: the exec (4.4.2
// 0x1164370, 4.5 0x116B180) calls the slot after ServerUpdatePhysicsParams_Validate, and that slot holds the shared
// empty function in every build with vehicles (4.1 AFortAthenaSMVehicle 0x11B, 4.2 0xE4, 4.4.2 and 4.5 0xE6). So the
// vehicle never moved on the server, the riders attached to it stayed where they got in, and the exit
// (ServerOnExitVehicle) placed the player next to the server's vehicle, there.
//
// The driver's client (4.1 0xA381C0) sends its body's ComponentToWorld translation and rotation, GetPhysicsLinearVelocity
// and GetPhysicsAngularVelocityInRadians (0x2477D50 reads FBodyInstance's PhysX angular velocity unconverted), and only
// when the body has moved away from the state it last sent (0xA363A0's error >= 10). The angular velocity is therefore
// radians per second: applied as degrees, the server's body turned 57 times too slowly between updates and the
// shopping cart jerked back each time the next update teleported it (4.5).
void AFortAthenaVehicle::ServerUpdatePhysicsParams_Implementation(const FReplicatedAthenaVehiclePhysicsState& InState)
{
#if WITH_SERVER_CODE
    FReplicatedAthenaVehiclePhysicsState State = InState;
    State.Rotation = ReceivedRotation(InState.Rotation);
    LogPhysicsJump(this, State);

    // Teleport the body to the driver's state (keeping its simulation), then give it the driver's velocities.
    SetActorLocationAndRotation(State.Translation, State.Rotation.Rotator(), false, true);
    USceneComponent* Root = GetRootComponent();
    if (Root && Root->IsA(UPrimitiveComponent::StaticClass()))
    {
        UPrimitiveComponent* Body = static_cast<UPrimitiveComponent*>(Root);
        Body->SetPhysicsLinearVelocity(State.LinearVelocity);
        Body->SetPhysicsAngularVelocityInRadians(State.AngularVelocity);
    }
#endif
}

// The driver's input never reached the server or the other players: ServerUpdateInputParams_Implementation is stripped
// too (the exec, 4.5 0x116B090, calls slot 0xE8 after ServerUpdateInputParams_Validate; 4.1 0x11D, 4.2 0xE6, 4.4.2
// 0xE8), and it is the only writer of ReplicatedInputParams (replicated COND_SkipReplay, 4.5 0xA3BD40). Between the
// driver's physics updates the server simulated the cart with no throttle, steering or push (AFortAthenaSKPushVehicle's
// pedal and coast states read it), so it braked and drifted until the next update teleported it, and the other players'
// copies had no input to animate the riders with.
void AFortAthenaVehicle::ServerUpdateInputParams_Implementation(const FReplicatedAthenaVehicleInputState& InState)
{
#if WITH_SERVER_CODE
    const int32_t Size = FReplicatedAthenaVehicleInputState::StaticStruct()->GetPropertiesSize();
    std::memcpy(&GetMember_ReplicatedInputParams(), &InState, static_cast<size_t>(Size));
#endif
}

namespace
{
    // Swaps Implementation into every vehicle class whose slot for Function's _Implementation is the shared empty
    // function (the stripped server side). Builds before 4.x have no vehicles; builds that keep the body are left alone.
    void RestoreStrippedImplementation(const wchar_t* Name, UFunction* Function, void* Implementation)
    {
        if (!Function)
        {
            return;
        }

        const int32_t Index = Finder::ImplementationIndex(Function);
        UObject* VehicleDefault = AFortAthenaVehicle::StaticClass()->GetDefaultObject(false);
        void** VehicleVTable = VehicleDefault ? *reinterpret_cast<void***>(VehicleDefault) : nullptr;
        if (Index < 0 || !VehicleVTable)
        {
            Log::Error(L"Finder: {} slot not found", Name);
            return;
        }
        if (VehicleVTable[Index] != Natives::SharedEmptyFunction)
        {
            Log::Info(L"Finder: {} (slot 0x{:X}) is native in this build", Name, Index);
            return;
        }

        int32_t Swapped = 0;
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(AFortAthenaVehicle::StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
            {
                Hooks::SwapVTable(Name, VTable, Index, Implementation);
                ++Swapped;
            }
        }
        Log::Info(L"Finder: {} slot 0x{:X}, restored in {} vehicle classes", Name, Index, Swapped);
    }
}

void AFortAthenaVehicle::HookVTables()
{
    RestoreStrippedImplementation(L"AFortAthenaVehicle::ServerUpdatePhysicsParams_Implementation", FindStaticFunction_ServerUpdatePhysicsParams(), reinterpret_cast<void*>(&ServerUpdatePhysicsParams_ImplementationHK));
    RestoreStrippedImplementation(L"AFortPhysicsPawn::ServerMove_Implementation", FindStaticFunction_ServerMove(), reinterpret_cast<void*>(&ServerMove_ImplementationHK));

    // ReplicatedInputParams is a reflected struct: without it (or its struct) there is nothing to restore into.
    if (FindStaticFunction_ServerUpdateInputParams())
    {
        if (!FReplicatedAthenaVehicleInputState::StaticStruct())
        {
            Log::Error(L"Finder: FReplicatedAthenaVehicleInputState not found, ServerUpdateInputParams stays empty");
            return;
        }
        RestoreStrippedImplementation(L"AFortAthenaVehicle::ServerUpdateInputParams_Implementation", FindStaticFunction_ServerUpdateInputParams(), reinterpret_cast<void*>(&ServerUpdateInputParams_ImplementationHK));
    }
}

void AFortAthenaVehicle::ServerUpdatePhysicsParams_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehiclePhysicsState& InState)
{
    This->ServerUpdatePhysicsParams_Implementation(InState);
}

// 9.20's name for ServerUpdatePhysicsParams. Its ClientAckGoodMove reply (slot 0xE7) and ServerUpdateStateSync (slot
// 0xE9, also empty) are left out: nothing in the build shows what the server sent or kept.
void AFortAthenaVehicle::ServerMove_Implementation(const FReplicatedAthenaVehiclePhysicsState& InState)
{
    ServerUpdatePhysicsParams_Implementation(InState);
}

void AFortAthenaVehicle::ServerMove_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehiclePhysicsState& InState)
{
    This->ServerMove_Implementation(InState);
}

void AFortAthenaVehicle::ServerUpdateInputParams_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehicleInputState& InState)
{
    This->ServerUpdateInputParams_Implementation(InState);
}

// 9.10's body (CL-6573057 interface slot 12, 0x105A970; 9.20 CL-6822798 slot 14, 0x109F620 -> 0x153EAF0) plays the
// seat's exit sound and updates the vehicle; the step that tells the seat's weapon component is compiled out, while
// OnEnterVehicle still calls its OnPawnEnterSeat and AFortCharacterVehicle's OnExitVehicle (9.10 0x108B4C0) still calls
// its OnPawnExitSeat. So UnEquipVehicleWeapon never ran: the seat's weapon item stayed in the inventory and its weapon in
// hand after the player got out, and getting back in gave nothing new (#698).
void AFortAthenaVehicle::OnExitVehicle(AFortPawn* Pawn, int32_t SeatIdx)
{
#if WITH_SERVER_CODE
    UFortVehicleSeatWeaponComponent* const WeaponComponent = Role == ROLE_Authority ? GetSeatWeaponComponent(SeatIdx) : nullptr;
    if (WeaponComponent)
    {
        const IFortVehicleInterface* const Vehicle = reinterpret_cast<const IFortVehicleInterface*>(reinterpret_cast<uint8_t*>(this) + VehicleInterfaceOffset);
        WeaponComponent->OnPawnExitSeat(Vehicle, Pawn, SeatIdx);
        Log::Info(L"Vehicle weapon: {} leaves seat {} of {}; its {} takes back what the seat gave", Pawn ? Pawn->GetName().ToStdString() : std::wstring(L"nobody"), SeatIdx,
            GetName().ToStdString(), WeaponComponent->GetName().ToStdString());
    }
#endif
}

// A seat change (11.20 CL-10297577: the seat component's 0x16C4A20 empties the old seat, the seat code 0x1369580 seats the
// pawn and runs AFortPlayerPawn::OnRep_InVehicle 0x1BCF660) tells the vehicle through its interface: PostPawnExitSeat
// (slot 52, 0x189C570; slot 51 is SetVehicleSeatWeaponOverride, as in 21.40) with the pawn and the seat it left, then
// OnEnterVehicle (slot 14), whose helper (0x18991F0) calls OnPawnEnterSeat only on the new seat's own weapon component.
// The build's PostPawnExitSeat only plays the old seat's exit sound. The motorboat's passenger seats have no weapon
// component, so a driver who moved to the back kept the boat's weapon item and weapon, and their return to the driver seat gave
// nothing ("the seat's last one ... was never taken back", #934). OnRep_InVehicle also calls it after a pawn leaves the
// vehicle, after OnExitVehicle, which has taken the weapon back by then.
void AFortAthenaVehicle::PostPawnExitSeat(AFortPawn* Pawn, int32_t SeatIdx)
{
#if WITH_SERVER_CODE
    UFortVehicleSeatWeaponComponent* const WeaponComponent = Role == ROLE_Authority && Pawn ? GetSeatWeaponComponent(SeatIdx) : nullptr;
    if (!WeaponComponent || !WeaponComponent->HasGrantedWeapon(SeatIdx))
    {
        return;
    }
    const IFortVehicleInterface* const Vehicle = reinterpret_cast<const IFortVehicleInterface*>(reinterpret_cast<uint8_t*>(this) + VehicleInterfaceOffset);
    WeaponComponent->OnPawnExitSeat(Vehicle, Pawn, SeatIdx);
    Log::Info(L"Vehicle weapon: {} moves out of seat {} of {}; its {} takes back what the seat gave", Pawn->GetName().ToStdString(), SeatIdx,
        GetName().ToStdString(), WeaponComponent->GetName().ToStdString());
#endif
}

UFortVehicleSeatWeaponComponent* AFortAthenaVehicle::GetSeatWeaponComponent(int32_t SeatIndex) const
{
    Reflection::FParams Params(FindStaticFunction_GetSeatWeaponComponent(), true);
    if (!Params.Set<int32_t>(L"SeatIndex", SeatIndex) || !Params.Call(const_cast<AFortAthenaVehicle*>(this)))
    {
        return nullptr;
    }
    UObject** const Result = Params.Get<UObject*>(L"ReturnValue");
    return Result ? Cast<UFortVehicleSeatWeaponComponent>(*Result) : nullptr;
}

// 11.01 (CL-9728272) interface slot 52, 0x17C5270: on the authority, the seat's weapon component's
// SetVehicleSeatWeaponOverride with the pawn in the seat. The build's reaches the component's own body, whose
// EquipVehicleWeapon is compiled out, so Core goes through the component's method.
void AFortAthenaVehicle::SetVehicleSeatWeaponOverride(UFortWeaponItemDefinition* WeaponOverride, int32_t SeatIdx, int32_t ItemLevel)
{
#if WITH_SERVER_CODE
    UFortVehicleSeatWeaponComponent* const WeaponComponent = Role == ROLE_Authority && OnExitVehicleIndex >= 0 ? GetSeatWeaponComponent(SeatIdx) : nullptr;
    Reflection::FParams Params(FindStaticFunction_GetPawnAtSeat(), true);
    if (!WeaponComponent || !Params.Set<int32_t>(L"SeatIdx", SeatIdx) || !Params.Call(this))
    {
        return;
    }
    UObject** const Pawn = Params.Get<UObject*>(L"ReturnValue");
    const IFortVehicleInterface* const Vehicle = reinterpret_cast<const IFortVehicleInterface*>(reinterpret_cast<uint8_t*>(this) + VehicleInterfaceOffset);
    WeaponComponent->SetVehicleSeatWeaponOverride(Vehicle, Pawn ? Cast<AFortPawn>(*Pawn) : nullptr, WeaponOverride, SeatIdx, ItemLevel);
#endif
}

bool AFortAthenaVehicle::HasForceSeatSinglePawn()
{
    static const int32_t Index = StaticClass() ? Finder::VehicleForceSeatSinglePawnSlot() : -1;
    Natives::AFortAthenaVehicle_ForceSeatSinglePawnIndex = Index;
    return Index >= 0;
}

bool AFortAthenaVehicle::ForceSeatSinglePawn(AFortPlayerPawn* Pawn, int32_t SeatIdx)
{
    return Pawn && HasForceSeatSinglePawn() && CallVirtual<bool>(this, Natives::AFortAthenaVehicle_ForceSeatSinglePawnIndex, Pawn, SeatIdx);
}

void AFortAthenaVehicle::OnExitVehicleHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx)
{
    if (const FOnExitVehicleFunction* Original = OnExitVehicleOGs.Find(*reinterpret_cast<void***>(This)))
    {
        (*Original)(This, Pawn, SeatIdx);
    }
    reinterpret_cast<AFortAthenaVehicle*>(reinterpret_cast<uint8_t*>(This) - VehicleInterfaceOffset)->OnExitVehicle(Pawn, SeatIdx);
}

void AFortAthenaVehicle::PostPawnExitSeatHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx)
{
    if (const FOnExitVehicleFunction* Original = PostPawnExitSeatOGs.Find(*reinterpret_cast<void***>(This)))
    {
        (*Original)(This, Pawn, SeatIdx);
    }
    reinterpret_cast<AFortAthenaVehicle*>(reinterpret_cast<uint8_t*>(This) - VehicleInterfaceOffset)->PostPawnExitSeat(Pawn, SeatIdx);
}

void AFortAthenaVehicle::HookVehicleInterfaceVTables()
{
#if WITH_SERVER_CODE
    const int32_t SeatEnterSlot = UFortVehicleSeatWeaponComponent::OnPawnEnterSeatSlot();
    const int32_t SeatExitSlot = UFortVehicleSeatWeaponComponent::OnPawnExitSeatSlot();
    if (SeatEnterSlot < 0 || !StaticClass())
    {
        return;
    }
    if (!Natives::UObject_GetInterfaceAddress)
    {
        Finder::ResolveSpottingLive(FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortSpottableActorInterface"));
    }
    UClass* const VehicleInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortVehicleInterface");
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    uint8_t* const Interface = Default && VehicleInterface && Natives::UObject_GetInterfaceAddress
        ? static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(Default, VehicleInterface)) : nullptr;
    const int32_t Index = Interface && FindStaticFunction_GetSeatWeaponComponent() ? Finder::VehicleOnExitVehicleSlot(*reinterpret_cast<void***>(Interface), SeatEnterSlot) : -1;
    if (Index < 0)
    {
        Log::Error(L"Finder: AFortAthenaVehicle::OnExitVehicle (interface {}, slot {}) or GetSeatWeaponComponent wasn't found, so vehicle seats keep their weapon in the player's hands",
            Interface != nullptr, Index);
        return;
    }
    VehicleInterfaceOffset = Interface - reinterpret_cast<uint8_t*>(Default);
    OnExitVehicleIndex = Index;
    // The slot the B.R.U.T.E.'s code calls HandleSeatChange (FortCharacterVehicle.cpp): the short one past OnExitVehicle that
    // shares its exit sound helper (11.20 0x18A41A0). 11.20's starts with the pawn's null check (test rdx, rdx); a slot
    // without it is left alone.
    int32_t SeatLeftIndex = Finder::VehicleHandleSeatChangeSlot(*reinterpret_cast<void***>(Interface), Index);
    const uintptr_t SeatLeft = SeatLeftIndex >= 0 ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(Interface))[SeatLeftIndex]) : 0;
    static constexpr uint8_t TestPawn[] = { 0x48, 0x85, 0xD2 };
    if (!SeatLeft || std::memcmp(reinterpret_cast<const void*>(SeatLeft), TestPawn, sizeof(TestPawn)) != 0)
    {
        SeatLeftIndex = -1;
    }

    int32_t Swapped = 0;
    int32_t Intact = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        uint8_t* const ClassInterface = ClassDefault ? static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(ClassDefault, VehicleInterface)) : nullptr;
        void** const VTable = ClassInterface && ClassInterface - reinterpret_cast<uint8_t*>(ClassDefault) == VehicleInterfaceOffset ? *reinterpret_cast<void***>(ClassInterface) : nullptr;
        void* const ClassExit = VTable ? VTable[Index] : nullptr;
        if (!ClassExit || ClassExit == reinterpret_cast<void*>(&OnExitVehicleHK) || OnExitVehicleOGs.Contains(VTable))
        {
            continue;
        }
        // A class whose own OnExitVehicle still tells the weapon component keeps it.
        if (Finder::ReachesVirtualSlot(reinterpret_cast<uintptr_t>(ClassExit), SeatExitSlot))
        {
            ++Intact;
            continue;
        }
        OnExitVehicleOGs.Add(VTable, reinterpret_cast<FOnExitVehicleFunction>(ClassExit));
        Hooks::SwapVTable(L"AFortAthenaVehicle::OnExitVehicle", VTable, Index, reinterpret_cast<void*>(&OnExitVehicleHK));
        void* const ClassSeatLeft = SeatLeftIndex >= 0 ? VTable[SeatLeftIndex] : nullptr;
        if (ClassSeatLeft && ClassSeatLeft != reinterpret_cast<void*>(&PostPawnExitSeatHK))
        {
            PostPawnExitSeatOGs.Add(VTable, reinterpret_cast<FOnExitVehicleFunction>(ClassSeatLeft));
            Hooks::SwapVTable(L"AFortAthenaVehicle::PostPawnExitSeat", VTable, SeatLeftIndex, reinterpret_cast<void*>(&PostPawnExitSeatHK));
        }
        ++Swapped;
    }
    Log::Info(L"Finder: AFortAthenaVehicle::OnExitVehicle (interface slot {}) and PostPawnExitSeat (slot {}) don't tell the seat's weapon component: restored in {} interface vtables, {} still do",
        Index, SeatLeftIndex, Swapped, Intact);
#endif
}

bool AFortAthenaVehicle::IsAsleep() const
{
    Reflection::FParams Params(FindStaticFunction_IsAsleep());
    if (!Params.Call(const_cast<AFortAthenaVehicle*>(this)))
    {
        return false;
    }
    const bool* bAsleep = Params.Get<bool>(L"ReturnValue");
    return bAsleep && *bAsleep;
}
