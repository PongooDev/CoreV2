#include "pch.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortAthenaFerretVehicle.h"
#include "Athena/FortHoagieVehicle.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Abilities/FortVehicleMovementSet.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "Building/BuildingSMActor.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortKismetLibrary.h"
#include "GameFramework/GameStateBase.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Packed.h"
#include "PhysicsEngine/BodySetup.h"
#include "GameFramework/Controller.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Vehicles/FortVehicleManager.h"
#include "Vehicles/FortVehicleSeatComponent.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"
#include "Weapons/FortWeapon.h"

#include <cstddef>
#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicle)

DEFINE_LOG_CATEGORY_STATIC(LogVehicles, Log, All);

namespace
{
    // A shopping cart went wild while its rider got in and out quickly (#336). The server only takes a driver's state from
    // the connection that owns the vehicle (FObjectReplicator::ReceivedRPC rejects a server RPC without bNetOwner, 4.5
    // 0x21086D0), and only the driver's seat gives the vehicle an owner (4.5 0xA43D00 sets it, 0xA43850 and the seat
    // change 0xA43930 clear it). What isn't known is whether the jumps come from the driver's states or from the server's
    // own simulation between them, so the large ones are logged, each against the state the server last took. Large is
    // more than its speed explains: a car at 1000 units a second moves 100 between two states 0.1 s apart, and a drive
    // used up the vehicle's logged jumps.
    struct FAppliedPhysicsState
    {
        FVector Translation;
        FQuat Rotation;
        float Speed = 0.0f;
        float ServerTime = 0.0f;
        int32_t Logged = 0;
    };
}

static TMap<const AFortAthenaVehicle*, FAppliedPhysicsState> AppliedPhysicsStates;

static constexpr int32_t MaxLoggedPhysicsJumps = 40;
static constexpr float MaxServerDrift = 100.0f;
static constexpr float MaxServerTurn = 30.0f;
static constexpr float MaxDriverStep = 200.0f;
static constexpr float MaxDriverTurn = 45.0f;
static constexpr float NewDriveGap = 1.0f;

// The angle between two rotations, in degrees.
static float AngleBetween(const FQuat& A, const FQuat& B)
{
    const float Dot = FMath::Min(1.0f, FMath::Abs(A.X * B.X + A.Y * B.Y + A.Z * B.Z + A.W * B.W));
    return 2.0f * FMath::Acos(Dot) * (180.0f / 3.14159265f);
}

// How upright a rotation leaves the vehicle: its up axis's Z (1 upright, 0 on its side, -1 upside down).
static float UpZ(const FQuat& Rotation)
{
    return Rotation.RotateVector(FVector(0.0f, 0.0f, 1.0f)).Z;
}

static void LogPhysicsJump(AFortAthenaVehicle* Vehicle, const FReplicatedAthenaVehiclePhysicsState& InState)
{
    UWorld* World = Vehicle->GetWorld();
    const float Now = World ? World->GetTimeSeconds() : 0.0f;
    const FTransform Current = Vehicle->GetTransform();
    if (AppliedPhysicsStates.Num() > 256)
    {
        AppliedPhysicsStates.Empty();
    }

    if (FAppliedPhysicsState* Found = AppliedPhysicsStates.Find(Vehicle))
    {
        FAppliedPhysicsState& Last = *Found;
        const float Gap = Now - Last.ServerTime;
        const float ServerDrift = (Current.Translation - Last.Translation).Size();
        const float ServerTurn = AngleBetween(Current.Rotation, Last.Rotation);
        const float DriverStep = (InState.Translation - Last.Translation).Size();
        const float DriverTurn = AngleBetween(InState.Rotation, Last.Rotation);
        const float Travel = FMath::Max(Last.Speed, InState.LinearVelocity.Size()) * Gap;
        if (Gap >= NewDriveGap || ServerDrift > MaxServerDrift + Travel || ServerTurn > MaxServerTurn || DriverStep > MaxDriverStep + Travel || DriverTurn > MaxDriverTurn)
        {
            if (Last.Logged <= MaxLoggedPhysicsJumps)
            {
                // The last one says so, so a log that stops here isn't read as the vehicle having stopped (#927: a
                // ride's exit looked like one because the limit had been reached).
                const bool bLast = ++Last.Logged == MaxLoggedPhysicsJumps;
                AActor* Owner = Vehicle->GetOwner();
                UE_LOG(LogVehicles, Warning, TEXT("ServerUpdatePhysicsParams: %s from %s after %.2fs: since the last state the server moved it %.0f and turned it %.0f deg (up %.2f), the driver moves it %.0f and turns it %.0f deg (up %.2f) to (%.0f, %.0f, %.0f), velocity (%.0f, %.0f, %.0f)%s"),
                    *Vehicle->GetName(), Owner ? *Owner->GetName() : TEXT("no owner"), Gap, ServerDrift, ServerTurn, UpZ(Current.Rotation), DriverStep, DriverTurn, UpZ(InState.Rotation),
                    InState.Translation.X, InState.Translation.Y, InState.Translation.Z, InState.LinearVelocity.X, InState.LinearVelocity.Y, InState.LinearVelocity.Z,
                    bLast ? TEXT(", the last of these logged for this vehicle") : TEXT(""));
            }
        }
    }

    FAppliedPhysicsState& Applied = AppliedPhysicsStates.FindOrAdd(Vehicle);
    Applied.Translation = InState.Translation;
    Applied.Rotation = InState.Rotation;
    Applied.Speed = InState.LinearVelocity.Size();
    Applied.ServerTime = Now;
}

// The shopping cart flipped and was thrown around (#336) because the server set the rotation the driver sends as it
// arrives, but the driver's client doesn't send its body's rotation as it is. Its sender (4.4.2 0x5667C28, 4.5
// 0x578247B, both behind the obfuscated sender whose call to ServerUpdatePhysicsParams is at 4.4.2 0xE02069 and
// 4.5 0x56E1D38) normalizes it and then sends X + 2.5, Y * 0.3, Z - 2 and W * -1.2; the struct's NetSerialize
// (4.5 0xA41140) carries the four floats unchanged. Translation and the velocities are sent as they are.
// The same four steps on the normalized quaternion's lanes, in the same obfuscated sender (the one with the
// 0x4EC4EC4F divide), through 9.20's ServerMove too: 7.40 0x6444356 / 0x644434E / 0x65F6206 / 0x655A832,
// 8.51 0x65ECBF8 / 0x1708462 / 0x6490658 / 0x6499F76, 9.00 0x66AA25C / 0x66AA28E / 0x66AA285 / 0x66AA297,
// 11.20 0x7AB8843 / 0x7AB883A / 0x7AB885F / 0x7AB8868 (X, Y, Z, W). They are literals in the client's code, with
// no reflected counterpart to read them from.
static constexpr float SentRotationXOffset = 2.5f;
static constexpr float SentRotationYScale = 0.3f;
static constexpr float SentRotationZOffset = -2.0f;
static constexpr float SentRotationWScale = -1.2f;

// Later builds' sender sends X + 0.3, Y * -0.75, Z - 0.15 and W * 1.1 instead: 12.60 CL-13315662 0x944BD71 / 0x944BD63 /
// 0x944BD79 / 0x944BD8D (in the sender chunked from 0x2110978), as 21.40's AFortPhysicsPawn::SendPhysicsUpdateToServer
// (0x88EA920). A CL-12837456 server's log still shows the first set (its HoagieVehicle_C drivers' states upright).
// Decoded with the first set, a 12.60 driver's state tilted the vehicle by about 38 degrees: a Mounted Turret, which
// only sends a state when someone gets in, tipped over a step further on each entry (up 1.00 -> 0.78 -> 0.22 for a
// turret facing yaw 180), and HoagieVehicle_C, MeatballVehicle_L_C and AntelopeVehicle_C got up ~0.78 from every update.
static constexpr float SentRotationXOffsetLater = 0.3f;
static constexpr float SentRotationYScaleLater = -0.75f;
static constexpr float SentRotationZOffsetLater = -0.15f;
static constexpr float SentRotationWScaleLater = 1.1f;

static float SizeSquared(const FQuat& Q)
{
    return Q.X * Q.X + Q.Y * Q.Y + Q.Z * Q.Z + Q.W * Q.W;
}

// The driver's body rotation from the one it sent. Epic's server inverts its own build's encoding; the build doesn't
// say which one its client uses, so it is told from the values. A rotation in the first encoding has X at least 1.5, so
// its size squared is over 2; one in the later encoding is at most about 1.78. Below 2 it is either the later
// encoding or a unit quaternion sent as it is (a build that doesn't encode it): the sent rotation was normalized, so the
// right reading is the one that gives back a unit quaternion.
static FQuat ReceivedRotation(const FQuat& Sent)
{
    FQuat Rotation = Sent;
    if (SizeSquared(Sent) > 2.0f)
    {
        Rotation.X = Sent.X - SentRotationXOffset;
        Rotation.Y = Sent.Y / SentRotationYScale;
        Rotation.Z = Sent.Z - SentRotationZOffset;
        Rotation.W = Sent.W / SentRotationWScale;
    }
    else
    {
        FQuat Later;
        Later.X = Sent.X - SentRotationXOffsetLater;
        Later.Y = Sent.Y / SentRotationYScaleLater;
        Later.Z = Sent.Z - SentRotationZOffsetLater;
        Later.W = Sent.W / SentRotationWScaleLater;
        if (FMath::Abs(SizeSquared(Later) - 1.0f) < FMath::Abs(SizeSquared(Sent) - 1.0f))
        {
            Rotation = Later;
        }
    }

    Rotation.Normalize();
    return Rotation;
}

namespace
{
    // A member of the driver's state as Core reads it. Only one the build has at that place is checked for numbers that
    // aren't finite: anything else read there could be one, and the vehicle would stand still for everyone.
    struct FPhysicsStateMember
    {
        const wchar_t* Name;
        int32_t Offset;
        int32_t NumFloats;
        bool bInBuild = false;
    };
}

static FPhysicsStateMember PhysicsStateMembers[] = {
    { L"Translation", offsetof(FReplicatedAthenaVehiclePhysicsState, Translation), 3 },
    { L"Rotation", offsetof(FReplicatedAthenaVehiclePhysicsState, Rotation), 4 },
    { L"LinearVelocity", offsetof(FReplicatedAthenaVehiclePhysicsState, LinearVelocity), 3 },
    { L"AngularVelocity", offsetof(FReplicatedAthenaVehiclePhysicsState, AngularVelocity), 3 },
};

// From the parameter of the build's own ServerUpdatePhysicsParams or ServerMove.
static void ResolvePhysicsStateMembers(UFunction* Function)
{
    if (!Function)
    {
        return;
    }
    TFieldIterator<UStructProperty> Parameter(Function);
    UScriptStruct* const Struct = Parameter ? static_cast<UScriptStruct*>(Parameter->Struct) : nullptr;
    FString Found;
    for (FPhysicsStateMember& Member : PhysicsStateMembers)
    {
        const UProperty* const Property = Struct ? Struct->FindPropertyByName(FName(Member.Name, FNAME_Find)) : nullptr;
        Member.bInBuild = Property && Property->GetOffset_ForInternal() == Member.Offset && Property->GetSize() == Member.NumFloats * static_cast<int32_t>(sizeof(float));
        Found += FString::Printf(L"%s%s %s", Found.IsEmpty() ? L"" : L", ", Member.Name, Member.bInBuild ? L"checked" : Property ? L"NOT checked (elsewhere in the struct)" : L"NOT checked (not in the struct)");
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: the driver's vehicle state is %s (0x%X bytes); numbers that aren't finite: %s"), Struct ? *Struct->GetName() : L"not found", Struct ? Struct->GetPropertiesSize() : 0, *Found);
}

static bool IsFinite(const FReplicatedAthenaVehiclePhysicsState& State)
{
    for (const FPhysicsStateMember& Member : PhysicsStateMembers)
    {
        const float* const Floats = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(&State) + Member.Offset);
        for (int32_t Index = 0; Member.bInBuild && Index < Member.NumFloats; ++Index)
        {
            if (!FMath::IsFinite(Floats[Index]))
            {
                return false;
            }
        }
    }
    return true;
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
    // Core's: the floats are the client's as sent (above), and one that isn't finite would go to the physics body and on
    // to every player.
    if (!IsFinite(InState))
    {
        return;
    }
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
    UpdateSurfaceTypeVehicleIsOn();
    // Not once it goes down: 0 is used up then.
    if (!SetupToggleableShapeCollisionOG && AFortHoagieVehicle::HasServerCriticalHealth() && IsA(AFortHoagieVehicle::StaticClass())
        && static_cast<AFortHoagieVehicle*>(this)->ServerCriticalHealth == 0.0f && GetHealth() > 1.0f)
    {
        InitServerCriticalHealth();
    }
    BindVehicleHit();
#endif
}

bool AFortAthenaVehicle::HasVehicleAttributes()
{
    return StaticClass() && FReplicatedAthenaVehicleAttributes::StaticStruct() && Member_VehicleAttributes.IsAvailable();
}

void AFortAthenaVehicle::SetVehicleAttribute(const FName& AttributeName, float Value)
{
    const UProperty* const Property = FReplicatedAthenaVehicleAttributes::StaticStruct()->FindPropertyByName(AttributeName);
    if (Property && Property->ElementSize == sizeof(float))
    {
        *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(&GetMember_VehicleAttributes()) + Property->GetOffset_ForInternal()) = Value;
    }
}

TOptional<float> AFortAthenaVehicle::GetVehicleAttribute(const FName& AttributeName) const
{
    const UProperty* const Property = HasVehicleAttributes() ? FReplicatedAthenaVehicleAttributes::StaticStruct()->FindPropertyByName(AttributeName) : nullptr;
    if (!Property || Property->ElementSize != sizeof(float))
    {
        return {};
    }
    return *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(&GetMember_VehicleAttributes()) + Property->GetOffset_ForInternal());
}

// The material each wheel's last trace hit (null in the air), as of the driver's last state.
static TMap<FWeakObjectPtr, TArray<FWeakObjectPtr>> WheelMaterials;

// Whether the vehicles' surface ability acts on a surface (ice and lava, by the build's own tag table).
static bool IsVehicleAbilitySurface(uint8_t Surface)
{
    static const TArray<uint8_t> Surfaces = []
    {
        TArray<uint8_t> Found;
        const UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
        UFortSurfaceTypeToSurfaceTypeTagMapping* const Mapping = GameData ? GameData->SurfaceTypeToSurfaceTypeTagMapping.LoadSynchronous() : nullptr;
        for (int32_t Index = 0; Mapping && Index < Mapping->TypeToTagMapping.Num(); ++Index)
        {
            const FFortSurfaceTypeToSurfaceTypeTag& Entry = Mapping->TypeToTagMapping[Index];
            const FName Tag = Entry.GetMember_SurfaceTypeTag().TagName;
            if (Tag == FName(L"Fort.SurfaceType.Ice") || Tag == FName(L"Fort.SurfaceType.Lava"))
            {
                Found.Add(Entry.SurfaceType);
            }
        }
        UE_LOG(LogFortVehicle, Log, TEXT("Vehicle surfaces: %d the vehicles' ability acts on"), Found.Num());
        return Found;
    }();
    return Surfaces.Contains(Surface);
}

static uint8_t GetVehicleSurfaceType(const UObject* Material)
{
    const UProperty* const Property = Material ? Material->GetClass()->FindPropertyByName(FName(L"SurfaceType", FNAME_Find)) : nullptr;
    return Property && Property->ElementSize == sizeof(uint8_t) ? *(reinterpret_cast<const uint8_t*>(Material) + Property->GetOffset_ForInternal()) : 0;
}

// 7.40 to 14.20 keep all of it but the writer of SurfaceTypeVehicleOn: OnRep_SurfaceTypeVehicleOn (14.10 0x1F65920,
// 12.61 0x190CDB0, 10.40 0x119C170, 7.40 0xD1AAC0) sends the vehicle's ability system Event.Vehicle.SurfaceType.Changed with the surface's tag,
// and GAB_SurfaceChange_Vehicle (the cars, quadcrasher, golf and shopping cart have it; boat and helicopter don't) answers it on
// the server with the ice's effect or the lava's bounce. The cars' road, dirt and grass aren't part of it: those are
// AFortDagwoodVehicle's TireSurfaces, which its own ComputeShocks (0x12E6900) fills.
//
// Epic's writer is this virtual, empty in 21.40's client too (0x148F468D0): Update (0x148F1FE20) calls it for every vehicle each
// time, driven or not, once it has the new speed (0x148F2D84B). Its slot isn't found here: Update's body is scrambled in these
// builds (14.10 slot 0x138, 15.21 slot 0x13A 0x20B0BA0), and the class has several empty virtuals without parameters (15.21:
// eight). The empty call at the end of 15.21's 0x20B0B20 isn't it: that is one shopping cart class's own Update and virtual. So the
// springs' hits are read when the driver's state arrives, on the game thread (ComputeShocks can run off it), and a vehicle that
// rolls without a driver keeps its last surface. A state that finds the wheels on the materials of the last one only compares them.
void AFortAthenaVehicle::UpdateSurfaceTypeVehicleIsOn()
{
#if WITH_SERVER_CODE
    if (SpringPhysMaterialOffset < 0)
    {
        return;
    }
    const int32_t NumSprings = Springs.Num();
    const FWeakObjectPtr Key(this);
    if (!WheelMaterials.Find(Key))
    {
        // Driven for the first time: the entries of the vehicles that are gone go.
        for (auto It = WheelMaterials.CreateIterator(); It; ++It)
        {
            if (!It.Key().IsValid())
            {
                It.RemoveCurrent();
            }
        }
    }
    TArray<FWeakObjectPtr>& Materials = WheelMaterials.FindOrAdd(Key);
    const auto GetMaterial = [this](int32_t Index) -> const FWeakObjectPtr&
    {
        return *reinterpret_cast<const FWeakObjectPtr*>(reinterpret_cast<const uint8_t*>(&Springs[Index]) + SpringPhysMaterialOffset);
    };
    bool bChanged = Materials.Num() != NumSprings;
    for (int32_t Index = 0; Index < NumSprings && !bChanged; ++Index)
    {
        bChanged = !(Materials[Index] == GetMaterial(Index));
    }
    if (!bChanged)
    {
        return;
    }

    bool bWasOnGround = false;
    for (const FWeakObjectPtr& Material : Materials)
    {
        bWasOnGround |= Material.IsValid();
    }
    Materials.Empty();
    // The surface most of the wheels on the ground are on, the first one's on a tie.
    TArray<uint8_t> Surfaces;
    for (int32_t Index = 0; Index < NumSprings; ++Index)
    {
        Materials.Add(GetMaterial(Index));
        if (const UObject* const Material = Materials[Index].Get())
        {
            Surfaces.Add(GetVehicleSurfaceType(Material));
        }
    }
    if (Surfaces.Num() == 0)
    {
        // In the air it keeps the last one: the ability counts the lava's bounces up while nothing else is touched.
        return;
    }
    uint8_t Surface = Surfaces[0];
    int32_t MostWheels = 0;
    for (const uint8_t Candidate : Surfaces)
    {
        int32_t Wheels = 0;
        for (const uint8_t Other : Surfaces)
        {
            Wheels += Other == Candidate ? 1 : 0;
        }
        if (Wheels > MostWheels)
        {
            Surface = Candidate;
            MostWheels = Wheels;
        }
    }

    // On the same surface the OnRep only sends the event for those the game data lets send it again
    // (UFortGameData::GetPhysicalSurfaceTypeAllowsEventRetriggering, the lava), so a vehicle that lands on it bounces again.
    const uint8_t PreviousSurfaceOn = SurfaceTypeVehicleOn;
    const bool bOnAbilitySurface = IsVehicleAbilitySurface(Surface);
    if (Surface == PreviousSurfaceOn && (!bOnAbilitySurface || bWasOnGround))
    {
        return;
    }
    // Every surface goes to the clients: the driftboard's trail turns to snow or water by it (7.40 0x15EC750, 10.40 0x1CA6E50,
    // 14.20 0x2E7B0FD: 8 is water, 23 and 24 snow).
    SurfaceTypeVehicleOn = Surface;
    // Core's: the server runs the OnRep only for a change to or from a surface the ability acts on. On the others it does nothing
    // but end what it did on ice or lava, so a car that goes from a road to the grass doesn't run it.
    if (!bOnAbilitySurface && !IsVehicleAbilitySurface(PreviousSurfaceOn))
    {
        return;
    }
    Reflection::FParams Params(FindStaticFunction_OnRep_SurfaceTypeVehicleOn());
    Params.Set<uint8_t>(L"PreviousSurfaceOn", PreviousSurfaceOn);
    Params.Call(this);
#endif
}

void AFortAthenaVehicle::HookSurfaceType()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !UFortVehicleMovementSet::StaticClass() || !HasVehicleAttributes() || !Member_SurfaceTypeVehicleOn.IsAvailable() || !Member_Springs.IsAvailable()
        || !FindStaticFunction_OnRep_SurfaceTypeVehicleOn() || !UFortGameData::HasSurfaceTypeToSurfaceTypeTagMapping())
    {
        return;
    }
    const UScriptStruct* const HitStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.HitResult");
    const UScriptStruct* const SpringStruct = FVehicleSpringInfo::StaticStruct();
    const UProperty* const MaterialProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"PhysMaterial", FNAME_Find)) : nullptr;
    const int32_t Offset = SpringStruct && MaterialProperty && MaterialProperty->ElementSize == sizeof(FWeakObjectPtr) ? Finder::VehicleSpringHitResultOffset(Member_Springs.GetOffsetChecked()) : -1;
    // Both halves or neither.
    if (Offset > 0 && Offset + HitStruct->GetPropertiesSize() <= SpringStruct->GetPropertiesSize() && UFortVehicleMovementSet::HookVTables())
    {
        SpringPhysMaterialOffset = Offset + MaterialProperty->GetOffset_ForInternal();
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: ice and lava under the vehicles' wheels are %s (a spring's hit 0x%X)"), SpringPhysMaterialOffset > 0 ? TEXT("restored") : TEXT("not restored"), Offset);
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
    FMemory::Memcpy(&GetMember_ReplicatedInputParams(), &InState, static_cast<size_t>(Size));
#endif
}

// 13.20 (CL-13777676) empties slot 0x104 (exec 0x2D27350); this is 13.00's body (CL-13649278 0x1D12320 -> 0x2F93520,
// IVehicleTeleportPortal::Execute_NotifyTeleportedVehicle).
void AFortAthenaVehicle::ServerUsingRiftPortal_Implementation(AActor* RiftPortal)
{
#if WITH_SERVER_CODE
    static UClass* const PortalInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.VehicleTeleportPortal");
    if (!RiftPortal || !PortalInterface || !UKismetSystemLibrary::DoesImplementInterface(RiftPortal, PortalInterface))
    {
        return;
    }
    if (UFunction* const NotifyTeleportedVehicle = RiftPortal->GetClass()->FindFunctionByName(FName(L"NotifyTeleportedVehicle", FNAME_Find)))
    {
        Reflection::FParams Params(NotifyTeleportedVehicle);
        Params.Set<AActor*>(L"VehicleActor", this);
        Params.Call(RiftPortal);
    }
#endif
}

// Swaps Implementation into every vehicle class whose slot for Function's _Implementation is the shared empty
// function (the stripped server side). Builds before 4.x have no vehicles; builds that keep the body are left alone.
static void RestoreStrippedImplementation(const wchar_t* Name, UFunction* Function, void* Implementation)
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
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: %s slot not found"), Name);
        return;
    }
    if (VehicleVTable[Index] != Natives::SharedEmptyFunction)
    {
        UE_LOG(LogFortVehicle, Log, TEXT("Finder: %s (slot 0x%X) is native in this build"), Name, Index);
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
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: %s slot 0x%X, restored in %d vehicle classes"), Name, Index, Swapped);
}

UFortVehicleConfigs* AFortAthenaVehicle::GetVehicleConfigs() const
{
    if (Natives::IFortVehicleInterface_GetVehicleConfigsIndex < 0)
    {
        // Found for 13.00+ only. 12.00 to 12.61 have the member the vehicle's own getters read.
        if (FortPhysicsVehicleConfigsOffset > 0)
        {
            return *reinterpret_cast<UFortVehicleConfigs* const*>(reinterpret_cast<const uint8_t*>(this) + FortPhysicsVehicleConfigsOffset);
        }
        // Before them the plane alone takes impacts, and it keeps its configs itself.
        const AFortAthenaFerretVehicle* const Plane = Cast<AFortAthenaFerretVehicle>(reinterpret_cast<UObject*>(const_cast<AFortAthenaVehicle*>(this)));
        return Plane ? Plane->FortFerretVehicleConfigs : nullptr;
    }
    uint8_t* const Interface = reinterpret_cast<uint8_t*>(const_cast<AFortAthenaVehicle*>(this)) + Natives::AFortAthenaVehicle_VehicleInterfaceOffset;
    return CallVirtual<UFortVehicleConfigs*>(Interface, Natives::IFortVehicleInterface_GetVehicleConfigsIndex);
}

USkinnedMeshComponent* AFortAthenaVehicle::GetBulletCollisionComponent() const
{
    const FName Tag = BulletCollisionComponentTag;
    for (UActorComponent* const Component : GetComponentsByClass(UPrimitiveComponent::StaticClass()))
    {
        if (Component && Component->ComponentHasTag(Tag))
        {
            // The build takes the first one, whatever it is.
            return Cast<USkinnedMeshComponent>(Component);
        }
    }
    return nullptr;
}

// The body the parts are in: OnRep_DamageableParts only asks the component for its root body, so its shapes are numbered in
// that body's setup. The Choppa's mesh has the one body.
static UBodySetup* GetDamageablePartsBodySetup(const USkinnedMeshComponent* Component)
{
    UPhysicsAsset* const PhysicsAsset = Component ? Component->GetPhysicsAsset() : nullptr;
    return PhysicsAsset && PhysicsAsset->SkeletalBodySetups.Num() == 1 ? PhysicsAsset->SkeletalBodySetups[0] : nullptr;
}

// From BeginPlay. All 13.00 (CL-13649278) keeps is OnRep_DamageableParts(DamageableParts) on an array nothing fills: only the
// constructors and the OnRep touch it. So no vehicle had a part to break, and the Choppa's windows (window_l, window_r and
// window_c in VehicleConfigsHoagie's DamageableParts) stayed whole. The array is sized here, before the vehicle first
// replicates; a client's PrepReceivedArray (0x4A99BA0) sizes the OnRep's Prev as the array, so its first OnRep is in bounds.
void AFortAthenaVehicle::SetupToggleableShapeCollision()
{
#if WITH_SERVER_CODE
    UFortVehicleConfigs* const Configs = Role == ROLE_Authority && DamageableParts.Num() == 0 ? GetVehicleConfigs() : nullptr;
    if (Configs && Configs->DamageableParts.Num() > 0)
    {
        USkinnedMeshComponent* const Component = GetBulletCollisionComponent();
        UBodySetup* const BodySetup = GetDamageablePartsBodySetup(Component);
        for (int32_t ConfigIndex = 0; BodySetup && ConfigIndex < Configs->DamageableParts.Num(); ++ConfigIndex)
        {
            const FVehicleDamageablePartConfig& Config = Configs->DamageableParts[ConfigIndex];
            const int32_t ShapeIndex = BodySetup->AggGeom.FindElementByName(Config.ShapeName);
            if (ShapeIndex == INDEX_NONE)
            {
                UE_LOG(LogFortVehicle, Warning, TEXT("Vehicle parts: %s has no shape %s"), *GetName(), *Config.ShapeName.ToString());
                continue;
            }
            FVehicleDamageablePart& Part = DamageableParts.AddDefaulted();
            Part.ConfigIndex = ConfigIndex;
            Part.BoneIndex = Component->GetBoneIndex(Config.BoneName);
            Part.ShapeIndex = ShapeIndex;
            Part.Health = Config.MaxHealth;
        }
        UE_LOG(LogFortVehicle, Log, TEXT("Vehicle parts: %s has %d of its %d breakable parts"), *GetName(), DamageableParts.Num(), Configs->DamageableParts.Num());
    }
#endif
    SetupToggleableShapeCollisionOG(this);
}

// 12.61 (CL-13498980) keeps its whole form: HandleDamaged (0x1909200) hands the ElementIndex of the effect context's hit, the
// number of the shape a trace struck, to 0x1911C60, which switches that shape off if it is one of the vehicle's
// ToggleableCollisionShapes. Any damage with a hit breaks a window; there is no health. 13.00's HandleDamaged (0x1D0B760)
// lost that call (21.40 has ShouldProcessDamageableParts and AbsorbDamageIntoDamagablePart(float& Damage, Tags, Context,
// ...) for it), so this runs from the one step it still takes with the hit, the fuel leak check. The damage isn't known
// there: a part whose MaxHealth isn't set, which is every one 13.00 has, breaks at a hit as in 12.61; one with a
// health of its own is left alone.
void AFortAthenaVehicle::AbsorbDamageIntoDamagablePart(const FHitResult& Hit)
{
#if WITH_SERVER_CODE
    const int32_t HitPart = Role == ROLE_Authority ? FindDamageablePart(Hit) : INDEX_NONE;
    // Not broken already (0), nor with a health.
    if (HitPart != INDEX_NONE && DamageableParts[HitPart].Health <= -1.0f)
    {
        SetDamageablePartHealth(HitPart, 0.0f);
    }
#endif
}

// 13.40's cars: glass has 50 health and a tyre 30 (VehicleConfigs_C's DamageableParts). 21.40 calls this from
// AFortAthenaVehicle::ModifyIncomingDamage (0x148EF2820), after the game mode's and before the clamp to the vehicle's health; its own
// body (0x148E86490) is stripped. How much a part absorbs is a best guess from the name and the float&: up to the health it
// has left, which comes off the vehicle's damage. 13.40 has no data for it (the structs hold only names and MaxHealth).
void AFortAthenaVehicle::AbsorbDamageIntoDamagablePart(float& Damage, const FGameplayTagContainer&, const FGameplayEffectContextHandle& EffectContext, AController*, AActor*, AFortPlayerPawn*)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || Damage <= 0.0f || DamageableParts.Num() == 0)
    {
        return;
    }
    int32_t HitPart = INDEX_NONE;
    UAbilitySystemBlueprintLibrary::EffectContextGetHitResult(EffectContext, [this, &HitPart](const FHitResult& Hit) { HitPart = FindDamageablePart(Hit); });
    const float Health = HitPart != INDEX_NONE ? static_cast<float>(DamageableParts[HitPart].Health) : 0.0f;
    if (Health > 0.0f)
    {
        const float Absorbed = FMath::Min(Damage, Health);
        SetDamageablePartHealth(HitPart, Health - Absorbed);
        Damage -= Absorbed;
    }
    else if (Health <= -1.0f)
    {
        SetDamageablePartHealth(HitPart, 0.0f);
    }
#endif
}

float AFortAthenaVehicle::GetHealth() const
{
    Reflection::FParams Params(FindStaticFunction_GetHealth(), true);
    return Params.Call(const_cast<AFortAthenaVehicle*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

void AFortAthenaVehicle::BreakDamageablePart(const FName& ShapeName)
{
#if WITH_SERVER_CODE
    const UFortVehicleConfigs* const Configs = Role == ROLE_Authority && DamageableParts.Num() > 0 ? GetVehicleConfigs() : nullptr;
    for (int32_t Index = 0; Configs && Index < DamageableParts.Num(); ++Index)
    {
        const int32_t ConfigIndex = DamageableParts[Index].ConfigIndex;
        const float Health = DamageableParts[Index].Health;
        // Not one that is broken already: the cars ask every frame.
        if ((Health > 0.0f || Health <= -1.0f) && ConfigIndex >= 0 && ConfigIndex < Configs->DamageableParts.Num() && Configs->DamageableParts[ConfigIndex].ShapeName == ShapeName)
        {
            SetDamageablePartHealth(Index, 0.0f);
            return;
        }
    }
#endif
}

// The vehicle's Blueprint calls it on the server when it explodes (Valet_BasicCar_Vehicle's OnExplode).
void AFortAthenaVehicle::DestroyAllDamageableParts()
{
#if WITH_SERVER_CODE
    if (Role == ROLE_Authority)
    {
        SetDamageablePartHealth(INDEX_NONE, 0.0f);
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaVehicle::execDestroyAllDamageableParts)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaVehicle*>(Context)->DestroyAllDamageableParts();
    P_NATIVE_END;
}

int32_t AFortAthenaVehicle::FindDamageablePart(const FHitResult& Hit) const
{
    if (DamageableParts.Num() == 0)
    {
        return INDEX_NONE;
    }
    // ElementIndex is replicated with the shooter's hit (FHitResult::NetSerialize, 13.00 0x464A630); 0xFF when the hit has
    // none. It numbers a shape of the hit's own Component, so a hit on another one (the ground or the building the vehicle
    // flew into) and the empty hit HandleDamaged starts from (all 0, no Component) name none of the vehicle's parts.
    static UScriptStruct* const HitStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.HitResult");
    static const UProperty* const ElementIndexProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"ElementIndex", FNAME_Find)) : nullptr;
    static const UProperty* const ComponentProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"Component", FNAME_Find)) : nullptr;
    if (!ElementIndexProperty || ElementIndexProperty->ElementSize != sizeof(uint8_t) || !ComponentProperty || ComponentProperty->ElementSize != sizeof(FWeakObjectPtr))
    {
        return INDEX_NONE;
    }
    FWeakObjectPtr HitComponent;
    FMemory::Memcpy(&HitComponent, reinterpret_cast<const uint8_t*>(&Hit) + ComponentProperty->GetOffset_ForInternal(), sizeof(HitComponent));
    const int32_t ElementIndex = *(reinterpret_cast<const uint8_t*>(&Hit) + ElementIndexProperty->GetOffset_ForInternal());

    int32_t HitPart = INDEX_NONE;
    const UObject* const Component = HitComponent.Get();
    const bool bStruck = Component && Component == GetBulletCollisionComponent();
    for (int32_t Index = 0; bStruck && Index < DamageableParts.Num() && HitPart == INDEX_NONE; ++Index)
    {
        HitPart = DamageableParts[Index].ShapeIndex == ElementIndex ? Index : HitPart;
    }
    if (HitPart == INDEX_NONE)
    {
        static int32_t Logged = 0;
        if (Logged < 20)
        {
            ++Logged;
            UE_LOG(LogFortVehicle, Log, TEXT("Vehicle parts: %s was hit on shape %d of %s, not a part (parts are shapes %d to %d)"), *GetName(), ElementIndex, Component ? *Component->GetName() : TEXT("nothing"),
                DamageableParts[0].ShapeIndex, DamageableParts[DamageableParts.Num() - 1].ShapeIndex);
        }
    }
    return HitPart;
}

void AFortAthenaVehicle::SetDamageablePartHealth(int32_t PartIndex, float Health)
{
#if WITH_SERVER_CODE
    if (DamageableParts.Num() == 0)
    {
        return;
    }
    TStructArray<FVehicleDamageablePart> Prev;
    const int32_t PartSize = DamageableParts.ElementSize();
    Prev.AddZeroed(DamageableParts.Num(), PartSize);
    FMemory::Memcpy(Prev.GetData(), DamageableParts.GetData(), static_cast<size_t>(DamageableParts.Num()) * PartSize);
    for (int32_t Index = 0; Index < DamageableParts.Num(); ++Index)
    {
        if (PartIndex == INDEX_NONE || PartIndex == Index)
        {
            DamageableParts[Index].Health = Health;
        }
    }
    // The server's own: the shape stops blocking shots, and the vehicle's OnDamageablePartHealthChanged runs.
    Natives::AFortAthenaVehicle_OnRep_DamageableParts(this, Prev);
    Prev.Empty();
    ForceNetUpdate();
    if (PartIndex == INDEX_NONE || Health <= 0.0f)
    {
        UE_LOG(LogFortVehicle, Log, TEXT("Vehicle parts: part %d of %s broke (shape %d)"), PartIndex, *GetName(), PartIndex != INDEX_NONE ? static_cast<int32_t>(DamageableParts[PartIndex].ShapeIndex) : INDEX_NONE);
    }
#endif
}

// AFortAthenaVehicle's impact buckets, which no build reflects.
// Every vehicle's together, so a destroyed vehicle's go with the next hit of any.
static TArray<TPair<FObjectKey, FVehicleImpactBucket>> ImpactBuckets;
// How long hits from one side are one impact, and how near their normals are. Not in the configs: best guesses.
static constexpr float ImpactBucketTimeout = 0.5f;
static constexpr float ImpactBucketDot = 0.7f;
static constexpr float CmsPerKmh = 100000.0f / 3600.0f;
// FIgnoredPawn::Time as IgnorePawnForDamage sets it (14.50 0x2021360, 14.60 0x2010850).
static constexpr float IgnoredPawnTime = 1.5f;
// What Core leaves there once a timer counts it, so a pawn gets one timer. An entry the game counted down itself is neither.
static constexpr float TimedIgnoredPawnTime = 1.499f;

// The members of FGameplayEventData a run-over pawn's event fills in, in place in SendGameplayEventToActor's parameters.
struct FVehicleDamageEventData
{
    DefineUnrealStruct(FGameplayEventData, GameplayAbilities)
    DefineUProperty(AActor*, Instigator)
    DefineUProperty(AActor*, Target)
};

// The slots Finder::VehicleGetImpactDamagePerImpulseSlot and VehicleApplyImpactDamageSlot find.
static int32_t GetImpactDamagePerImpulseIndex = -1;
static int32_t ApplyImpactDamageIndex = -1;
// AFortAthenaVehicle::PreviousLinearVelocity (21.40's name, unreflected; 13.00 0xBF8): the body's velocity as the vehicle's tick
// found it, so before the physics step that hit something.
static int32_t PreviousLinearVelocityOffset = -1;

// Empty in 12.61, 13.00 (slot 0x16C) and 21.40 (0x148e8a510) alike, so the sum is a best guess from the configs' names and
// values. ImpactDamagePerImpulse (0.017; the Choppa's 0.1) is per cm/s the vehicle loses in the hit: 100
// km/h straight into a wall is 47 of MaxImpactDamage's 100. The reduction is per km/h along the surface, so a scrape costs less.
void AFortAthenaVehicle::ApplyImpactDamage(const FVehicleImpactBucket& Impact, float TransverseSpeed)
{
#if WITH_SERVER_CODE
    const UFortPhysicsVehicleConfigs* const Configs = Cast<UFortPhysicsVehicleConfigs>(reinterpret_cast<UObject*>(GetVehicleConfigs()));
    UFortGameData* const GameData = UFortGameData::HasVehicleImpactDamageTemplateGE() ? UFortAssetManager::Get().GetGameData() : nullptr;
    if (!Configs || !GameData)
    {
        return;
    }
    // The Choppa's own is 0 on the ground, and DamagePerImpulseWhileCritical for the first impact of its fall. The slot
    // is found for 12.20+ only; the plane has no override.
    const float DamagePerImpulse = GetImpactDamagePerImpulseIndex >= 0 ? CallVirtual<float>(this, GetImpactDamagePerImpulseIndex) : Configs->ImpactDamagePerImpulse;
    const float Reduction = FMath::Min(TransverseSpeed / CmsPerKmh * Configs->ImpactReductionPerTransverseVelocity, Configs->MaxImpactDamageReduction);
    const float Damage = FMath::Min(Impact.CurrentImpact * DamagePerImpulse, Configs->MaxImpactDamage) - Reduction;
    UE_LOG(LogVehicles, Log, TEXT("%s hit something at %.0f km/h%s: %.1f damage (%.4f per cm/s, %.1f off for the scrape; its riders take %.3f of it)"), *GetName(), Impact.CurrentImpact / CmsPerKmh,
        Impact.bIsFallingImpact ? TEXT(", falling") : TEXT(""), FMath::Max(Damage, 0.0f), DamagePerImpulse, Reduction, Configs->PlayerImpactDamageMultiplier);
    if (Damage <= 0.0f)
    {
        return;
    }

    // The riders first: the vehicle's death puts them out.
    UClass* const DamageEffect = GameData->VehicleImpactDamageTemplateGE.LoadSynchronous();
    // 7.40 has the multiplier and no such flag.
    const float PlayerDamage = !Member_bCanPassengerPawnsTakeDamage.IsAvailable() || bCanPassengerPawnsTakeDamage ? Damage * Configs->PlayerImpactDamageMultiplier : 0.0f;
    Reflection::FParams Passengers(FindStaticFunction_GetAllPassengers(), true);
    if (PlayerDamage > 0.0f && Passengers.Call(this))
    {
        if (const TArray<AFortPlayerPawn*>* const Pawns = Passengers.Get<TArray<AFortPlayerPawn*>>(L"ReturnValue"))
        {
            for (AFortPlayerPawn* const Pawn : *Pawns)
            {
                UFortKismetLibrary::ApplyGlobalEnvironmentDamageToActor(reinterpret_cast<AActor*>(Pawn), PlayerDamage, DamageEffect);
            }
        }
    }
    if (!UFortKismetLibrary::ApplyGlobalEnvironmentDamageToActor(reinterpret_cast<AActor*>(this), Damage, DamageEffect))
    {
        UE_LOG(LogVehicles, Warning, TEXT("%s's impact damage couldn't be applied (effect %s)"), *GetName(), *GetNameSafe(DamageEffect));
        return;
    }
    // A BlueprintImplementableEvent: the native class only declares it, so the Blueprint's own is looked up by name.
    UFunction* const Event = FindStaticFunction_OnImpactDamageApplied();
    if (UFunction* const Function = Event ? FindFunction(Event->GetFName()) : nullptr)
    {
        Reflection::FParams Applied(Function, true);
        if (Applied.Set(L"Damage", Damage) && Applied.Set(L"ImpactNormal", Impact.BucketNormal))
        {
            Applied.Call(this);
        }
    }
#endif
}

bool AFortAthenaVehicle::HasAddImpact()
{
    return StaticClass() && UFortPhysicsVehicleConfigs::HasImpactDamage() && UFortGameData::HasVehicleImpactDamageTemplateGE() && Member_CachedSpeed.IsAvailable()
        && Member_bIgnoreNextFallingDamage.IsAvailable() && FindStaticFunction_GetAllPassengers() && FindStaticFunction_OnImpactDamageApplied();
}

// "return false" in 8.51 (0x31C010), 10.40, 11.31 and 21.40 (0x148E86890). Best guess, as the buckets' names have it: hits from
// one side within ImpactBucketTimeout are one impact.
bool AFortAthenaVehicle::AddImpact(float ImpactMagnitude, const FVector& ImpactNormal, float TransverseSpeed, bool bIsFallingImpact)
{
#if WITH_SERVER_CODE
    const UFortPhysicsVehicleConfigs* const Configs = Cast<UFortPhysicsVehicleConfigs>(reinterpret_cast<UObject*>(GetVehicleConfigs()));
    const UWorld* const World = GetWorld();
    // Not a number fails too.
    if (Role != ROLE_Authority || !Configs || !World || !(ImpactMagnitude >= Configs->MinImpactMagnitudeToDealDamageKmH * CmsPerKmh))
    {
        return false;
    }
    if (bIsFallingImpact && ((Member_bIgnoreAllFallingDamage.IsAvailable() && bIgnoreAllFallingDamage) || bIgnoreNextFallingDamage))
    {
        bIgnoreNextFallingDamage = false;
        return false;
    }

    const float Now = World->GetTimeSeconds();
    const FObjectKey Vehicle(reinterpret_cast<const UObject*>(this));
    for (int32_t Index = ImpactBuckets.Num() - 1; Index >= 0; --Index)
    {
        // Out of time, or from a world before this one.
        const FVehicleImpactBucket& Earlier = ImpactBuckets[Index].Value;
        if (Earlier.CurrentTimeout <= Now || Earlier.CurrentTimeout > Now + ImpactBucketTimeout)
        {
            ImpactBuckets.RemoveAt(Index);
        }
        else if (ImpactBuckets[Index].Key == Vehicle && (Earlier.BucketNormal | ImpactNormal) >= ImpactBucketDot)
        {
            return false;
        }
    }
    FVehicleImpactBucket Bucket;
    Bucket.CurrentImpact = ImpactMagnitude;
    Bucket.CurrentTimeout = Now + ImpactBucketTimeout;
    Bucket.BucketNormal = ImpactNormal;
    Bucket.bIsFallingImpact = bIsFallingImpact;
    Bucket.bHasBeenApplied = true;
    ImpactBuckets.Add({ Vehicle, Bucket });

    ApplyImpactDamage(Bucket, TransverseSpeed);
    // The Choppa's override: the empty Super, then bImpactedWhileCritical.
    if (ApplyImpactDamageIndex >= 0)
    {
        CallVirtual<void>(this, ApplyImpactDamageIndex, &Bucket);
    }
    return true;
#else
    return false;
#endif
}

// Epic fills the buckets in AFortAthenaVehicle::DispatchPhysicsCollisionHit (13.00 slot 0x91, 0x1D02670) and applies them
// from there or the tick. The builds keep that function without the step, and nothing calls ApplyImpactDamage any more, so
// there is no call to restore: Core hears the same hit from the OnActorHit its Super broadcasts at its end.
void AFortAthenaVehicle::OnVehicleHit(AActor* OtherActor, const FVector& NormalImpulse, const FHitResult& Hit)
{
#if WITH_SERVER_CODE
    // A pawn that is run over is HandleVehiclePawnImpact's.
    UObject* const Other = reinterpret_cast<UObject*>(OtherActor);
    const UPrimitiveComponent* const Body = Cast<UPrimitiveComponent>(reinterpret_cast<UObject*>(GetRootComponent()));
    const UFortPhysicsVehicleConfigs* const Configs = Cast<UFortPhysicsVehicleConfigs>(reinterpret_cast<UObject*>(GetVehicleConfigs()));
    if (Role != ROLE_Authority || !Configs || !Body || (Other && Other->IsA(AFortPawn::StaticClass())))
    {
        return;
    }
    static UScriptStruct* const HitStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.HitResult");
    static const UProperty* const NormalProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"ImpactNormal", FNAME_Find)) : nullptr;
    // An FVector_NetQuantizeNormal, an FVector. It points at the vehicle.
    if (!NormalProperty || NormalProperty->ElementSize != sizeof(FVector))
    {
        return;
    }
    // The speed lost along the hit, from the two velocities DispatchPhysicsCollisionHit itself compares along the impulse. The
    // impulse's size won't do: a boat stopped dead from 90 km/h came with 15 km/h of it.
    const float ImpulseSize = NormalImpulse.Size();
    FVector Normal = ImpulseSize > 1.0f ? NormalImpulse * (1.0f / ImpulseSize) : *reinterpret_cast<const FVector*>(reinterpret_cast<const uint8_t*>(&Hit) + NormalProperty->GetOffset_ForInternal());
    const auto PreviousVelocity = [](const UObject* Vehicle) { return *reinterpret_cast<const FVector*>(reinterpret_cast<const uint8_t*>(Vehicle) + PreviousLinearVelocityOffset); };
    const FVector PreviousLinearVelocity = PreviousVelocity(reinterpret_cast<const UObject*>(this));
    // Speed given in the same frame as a touch (a launch, a boost off a wall) is no impact: it can't be more than what ran into
    // the surface, or into the other vehicle, and a full bounce, the most DispatchPhysicsCollisionHit leaves a vehicle too.
    const bool bOtherVehicle = Other && Other->IsA(StaticClass());
    const FVector OtherVelocity = bOtherVehicle ? PreviousVelocity(Other) : FVector(0.0f, 0.0f, 0.0f);
    float ImpactSpeed = (OtherVelocity - PreviousLinearVelocity) | Normal;
    // Two vehicles are both told the one impulse, never turned round for the second, and 13.40's and 14.00's scene (14.00
    // 0x4D071D0) doesn't turn the contact's normal either. So for one of them it points away: they close in against it.
    if (bOtherVehicle && ImpactSpeed < 0.0f)
    {
        Normal = Normal * -1.0f;
        ImpactSpeed = -ImpactSpeed;
    }
    const FVector Velocity = Body->GetPhysicsLinearVelocity();
    const float Impact = FMath::Min((Velocity - PreviousLinearVelocity) | Normal, ImpactSpeed * 2.0f);
    if (Impact < Configs->MinImpactMagnitudeToDealDamageKmH * CmsPerKmh)
    {
        return;
    }

    // Coming down on the wheels, skids or hull is safe.
    const FVector Up = GetTransform().Rotation.RotateVector(FVector(0.0f, 0.0f, 1.0f));
    if ((Normal | Up) >= FMath::Cos(Configs->ImpactDamageSafeDegrees * (3.14159265f / 180.0f)))
    {
        return;
    }
    const FVector Transverse = Velocity - Normal * (Velocity | Normal);
    AddImpact(Impact, Normal, Transverse.Size(), Normal.Z >= ImpactBucketDot);
#endif
}

DEFINE_FUNCTION(AFortAthenaVehicle::execOnVehicleHit)
{
    // Called by the broadcast only: the parameters are the signature's struct at P_STACK.Locals.
    static const UProperty* const OtherActorProperty = OnVehicleHitFunction->FindPropertyByName(FName(L"OtherActor", FNAME_Find));
    static const UProperty* const NormalImpulseProperty = OnVehicleHitFunction->FindPropertyByName(FName(L"NormalImpulse", FNAME_Find));
    static const UProperty* const HitProperty = OnVehicleHitFunction->FindPropertyByName(FName(L"Hit", FNAME_Find));
    const uint8_t* const Parameters = P_STACK.Locals;
    P_FINISH;
    if (!Parameters || !OtherActorProperty || !NormalImpulseProperty || !HitProperty)
    {
        return;
    }
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaVehicle*>(Context)->OnVehicleHit(*reinterpret_cast<AActor* const*>(Parameters + OtherActorProperty->GetOffset_ForInternal()),
        *reinterpret_cast<const FVector*>(Parameters + NormalImpulseProperty->GetOffset_ForInternal()), *reinterpret_cast<const FHitResult*>(Parameters + HitProperty->GetOffset_ForInternal()));
    P_NATIVE_END;
}

// 12.00 to 12.61's BeginPlay (12.61 0x18FC8C0) has no emptied call left to bind from, as InitServerCriticalHealth says: the placed
// vehicles are bound as they are rolled, any other from its driver's first state.
void AFortAthenaVehicle::BindVehicleHit()
{
#if WITH_SERVER_CODE
    // The vehicles bound so far. The states come many times a second.
    static TSet<FObjectKey> Bound;
    const FObjectKey Vehicle(reinterpret_cast<const UObject*>(this));
    if (!OnVehicleHitFunction || SetupToggleableShapeCollisionOG || Role != ROLE_Authority || Bound.Contains(Vehicle))
    {
        return;
    }
    Bound.Add(Vehicle);
    OnActorHit.AddUniqueDynamic(this, OnVehicleHitFunction->GetFName());
#endif
}

void AFortAthenaVehicle::HookImpactDamage()
{
#if WITH_SERVER_CODE
    // Its vehicles are bound from the BeginPlay step HookDamageableParts restores. 12.00 (CL-11556442) to 12.61 have no damageable
    // parts, but the same stripped impact: ApplyImpactDamage (12.61 slot 0x166, 12.21 0x164) is empty and nothing calls it.
    const bool bBoundLater = !SetupToggleableShapeCollisionOG && Packed::Changelist() >= 11556442 && UFortPhysicsVehicleConfigs::HasLateralFriction();
    const UScriptStruct* const BucketStruct = SetupToggleableShapeCollisionOG || bBoundLater ? FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.VehicleImpactBucket") : nullptr;
    if (!BucketStruct || BucketStruct->GetPropertiesSize() != sizeof(FVehicleImpactBucket) || !UFortPhysicsVehicleConfigs::HasImpactDamage() || !UFortGameData::HasVehicleImpactDamageTemplateGE()
        || !Member_bIgnoreAllFallingDamage.IsAvailable() || !Member_bIgnoreNextFallingDamage.IsAvailable() || !Member_bCanPassengerPawnsTakeDamage.IsAvailable()
        || !FindStaticFunction_GetAllPassengers() || !FindStaticFunction_OnImpactDamageApplied()
        || !UPrimitiveComponent::FindStaticFunction_GetPhysicsLinearVelocity())
    {
        return;
    }
    GetImpactDamagePerImpulseIndex = Finder::VehicleGetImpactDamagePerImpulseSlot(UFortPhysicsVehicleConfigs::ImpactDamagePerImpulseOffset());
    for (TObjectIterator<UClass> It; It && ApplyImpactDamageIndex < 0; ++It)
    {
        UObject* const ClassDefault = *It != StaticClass() && It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        ApplyImpactDamageIndex = ClassDefault ? Finder::VehicleApplyImpactDamageSlot(*reinterpret_cast<void***>(ClassDefault)) : -1;
    }
    PreviousLinearVelocityOffset = Finder::VehiclePreviousLinearVelocityOffset();
    FortPhysicsVehicleConfigsOffset = bBoundLater ? Finder::VehiclePhysicsConfigsOffset(UFortPhysicsVehicleConfigs::LateralFrictionOffset()) : 0;
    // 12.00 has no Choppa, and no GetImpactDamagePerImpulse of its own: ApplyImpactDamage reads the configs.
    const bool bHasConfigs = bBoundLater ? FortPhysicsVehicleConfigsOffset > 0 : GetImpactDamagePerImpulseIndex >= 0;
    // OnDestroyed's binding sites are the ones that find the sparse delegates' storage; nothing in the image binds OnActorHit.
    const UFunction* const Signature = bHasConfigs && PreviousLinearVelocityOffset > 0 && HasOnDestroyed() && HasOnActorHit() ? AActor::StaticClass()->FindDelegateSignature(L"OnActorHit") : nullptr;
    OnVehicleHitFunction = Signature ? StaticClass()->AddNativeFunction(L"OnVehicleHit", &AFortAthenaVehicle::execOnVehicleHit, Signature) : nullptr;
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: the vehicles' impact damage is %s (GetImpactDamagePerImpulse slot 0x%X, ApplyImpactDamage slot 0x%X, PreviousLinearVelocity 0x%X, OnActorHit %s)"),
        OnVehicleHitFunction ? TEXT("restored") : TEXT("not restored"), GetImpactDamagePerImpulseIndex, ApplyImpactDamageIndex, PreviousLinearVelocityOffset, Signature ? TEXT("found") : TEXT("not found"));
#endif
}

// 15.00's Quest_Transient_Triggerfish_UC_Q04 (destroy boats) asks for a Destroy event whose target is a Building.Type.Prop.Boat or
// an Athena.Vehicle.Meatball. ScoreBuildingEvent sends the first; nothing in the build sends one for a vehicle, and the motorboat's
// Blueprint sends only its own ComplexCustom (Athena.Quests.DestroyVehicle.Meatball). Best guess: Epic sent it where the vehicle
// dies (0x201B180, which broadcasts OnHandleOutOfHealthDelegate first), to the player who destroyed it, as for a building.
void AFortAthenaVehicle::OnVehicleOutOfHealth(AController* EventInstigator)
{
#if WITH_SERVER_CODE
    // Once: a vehicle can be told to die again before it is gone.
    FMulticastScriptDelegate& OnOutOfHealth = OnHandleOutOfHealthDelegate;
    OnOutOfHealth.RemoveDynamic(this, OnVehicleOutOfHealthFunction->GetFName());
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(EventInstigator));
    UFortQuestManager* const QuestManager = PlayerController ? PlayerController->GetQuestManager(ESubGame::GetAthena()) : nullptr;
    const UAbilitySystemComponent* const AbilitySystem = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(reinterpret_cast<AActor*>(this));
    if (!QuestManager || !AbilitySystem)
    {
        return;
    }
    static const EFortQuestObjectiveStatEvent Destroy{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Destroy") };
    FGameplayTagContainer TargetTags;
    AbilitySystem->GetOwnedGameplayTags(TargetTags);
    FGameplayTagContainer SourceTags;
    FGameplayTagContainer ContextTags;
    QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
    QuestManager->SendStatEvent(Destroy, reinterpret_cast<UObject*>(this), TargetTags, SourceTags, ContextTags, 1, false);
#endif
}

DEFINE_FUNCTION(AFortAthenaVehicle::execOnVehicleOutOfHealth)
{
    // Called by the broadcast only: the parameters are the signature's struct at P_STACK.Locals.
    static const UProperty* const EventInstigatorProperty = OnVehicleOutOfHealthFunction->FindPropertyByName(FName(L"EventInstigator", FNAME_Find));
    const uint8_t* const Parameters = P_STACK.Locals;
    P_FINISH;
    if (!Parameters || !EventInstigatorProperty)
    {
        return;
    }
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaVehicle*>(Context)->OnVehicleOutOfHealth(*reinterpret_cast<AController* const*>(Parameters + EventInstigatorProperty->GetOffset_ForInternal()));
    P_NATIVE_END;
}

void AFortAthenaVehicle::HookOutOfHealth()
{
#if WITH_SERVER_CODE
    // Bound from the BeginPlay step HookDamageableParts restores. No objective before 15.00 (CL-14835335) is known to ask for a
    // destroyed vehicle.
    if (Packed::Changelist() < 14835335 || !SetupToggleableShapeCollisionOG || !Member_OnHandleOutOfHealthDelegate.IsAvailable()
        || EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"Destroy") == Reflection::InvalidEnumValue)
    {
        return;
    }
    const UFunction* const Signature = StaticClass()->FindDelegateSignature(L"OnHandleOutOfHealthDelegate");
    OnVehicleOutOfHealthFunction = Signature ? StaticClass()->AddNativeFunction(L"OnVehicleOutOfHealth", &AFortAthenaVehicle::execOnVehicleOutOfHealth, Signature) : nullptr;
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: a destroyed vehicle's Destroy event is %s"), OnVehicleOutOfHealthFunction ? TEXT("restored") : TEXT("not restored"));
#endif
}

// 14.50's body (0x200BBB0), which HandleVehiclePawnImpact calls for a pawn that isn't in PawnsToIgnoreForDamge. 14.60 has neither
// the body nor the call.
void AFortAthenaVehicle::DamageImpactedPawn(AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    const UFortPhysicsVehicleConfigs* const Configs = Cast<UFortPhysicsVehicleConfigs>(reinterpret_cast<UObject*>(GetVehicleConfigs()));
    if (Role != ROLE_Authority || !Configs || !Pawn)
    {
        return;
    }

    // IFortVehicleInterface::IgnorePawnForDamage (14.60 0x2010850).
    FIgnoredPawn& Ignored = PawnsToIgnoreForDamge.AddDefaulted();
    Ignored.Pawn = Pawn;
    Ignored.Time = IgnoredPawnTime;

    // A vehicle its driver has jumped out of is still that driver's.
    AFortPlayerPawn* Driver = Cast<AFortPlayerPawn>(GetPawnAtSeat(0));
    if (!Driver && UFortVehicleSeatComponent::StaticClass())
    {
        const TArray<UActorComponent*> SeatComponents = GetComponentsByClass(UFortVehicleSeatComponent::StaticClass());
        const UFortVehicleSeatComponent* const Seats = SeatComponents.Num() > 0 ? reinterpret_cast<const UFortVehicleSeatComponent*>(SeatComponents[0]) : nullptr;
        const TWeakObjectPtr<AFortPawn> PreviousDriver = Seats ? Seats->PreviousDriver : TWeakObjectPtr<AFortPawn>();
        Driver = Cast<AFortPlayerPawn>(PreviousDriver.Get());
    }

    FGameplayTagContainer DamageTags;
    for (const wchar_t* const TagName : { L"Gameplay.Damage.Environment", L"Gameplay.Damage.Vehicle" })
    {
        DamageTags.AddTag(FGameplayTag{ FName(TagName, FNAME_Find) });
    }

    // Thrown off a cliff, the pawn's fall is the driver's too.
    if (Driver && Pawn->IsA(AFortPlayerPawnAthena::StaticClass()))
    {
        static UFunction* const SetFallInstigator = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerPawnAthena:SetFallInstigator");
        Reflection::FParams Fall(SetFallInstigator, true);
        if (SetFallInstigator && Fall.Set(L"NewFallInstigator", static_cast<AController*>(Driver->Controller)) && Fall.Set(L"NewFallingDamageTags", DamageTags))
        {
            Fall.Call(Pawn);
        }
    }
    if (Driver && Pawn->IsA(AFortPlayerPawn::StaticClass()) && UFortKismetLibrary::OnSameTeam(reinterpret_cast<const AActor*>(Driver), reinterpret_cast<const AActor*>(Pawn)))
    {
        return;
    }

    UAbilitySystemComponent* const AbilitySystem = UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(reinterpret_cast<AActor*>(this));
    UAbilitySystemComponent* const PawnAbilitySystem = Pawn->AbilitySystemComponent;
    const float SpeedRange = Configs->MaxSpeedToDamage - Configs->MinSpeedToDamage;
    const float SpeedKmh = CachedSpeed / CmsPerKmh;
    const float Alpha = SpeedRange > 0.0f ? FMath::Min((SpeedKmh - Configs->MinSpeedToDamage) / SpeedRange, 1.0f) : 1.0f;
    // Not a number fails too.
    if (!AbilitySystem || !PawnAbilitySystem || !(Alpha >= 0.0f))
    {
        return;
    }
    const bool bHasPlayer = GetAllPassengers().Num() > 0;
    float MinDamage = bHasPlayer ? Configs->MinSpeedDamage : Configs->MinSpeedDamageNoPlayer;
    float MaxDamage = bHasPlayer ? Configs->MaxSpeedDamage : Configs->MaxSpeedDamageNoPlayer;
    if (Pawn->IsA(AFortAIPawn::StaticClass()))
    {
        MinDamage = bHasPlayer ? Configs->MinSpeedAIDamage : Configs->MinSpeedAIDamageNoPlayer;
        MaxDamage = bHasPlayer ? Configs->MaxSpeedAIDamage : Configs->MaxSpeedAIDamageNoPlayer;
    }
    const float Damage = MinDamage + (MaxDamage - MinDamage) * Alpha;

    UFortGameData* const GameData = UFortAssetManager::Get().GetGameData();
    UClass* const DamageEffect = GameData ? GameData->VehicleImpactDamageTemplateGE.LoadSynchronous() : nullptr;
    const auto FunctionAt = [](const wchar_t* Path) { return FindObject<UFunction>(nullptr, Path); };
    UObject* const AbilityLibrary = UAbilitySystemBlueprintLibrary::StaticClass()->GetDefaultObject(false);
    Reflection::FParams Context(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeEffectContext"), true);
    Reflection::FParams Outgoing(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:MakeOutgoingSpec"), true);
    if (!DamageEffect || !Context.Call(reinterpret_cast<UObject*>(AbilitySystem)))
    {
        UE_LOG(LogVehicles, Warning, TEXT("%s ran into %s: no damage effect (%s) or context"), *GetName(), *Pawn->GetName(), *GetNameSafe(DamageEffect));
        return;
    }
    // FGameplayEffectContext::AddInstigator(Driver, this). The handle's shared context follows its vtable.
    const void* const ContextHandle = Context.GetAddress(L"ReturnValue");
    uint8_t* const ContextData = ContextHandle ? static_cast<uint8_t* const*>(ContextHandle)[1] : nullptr;
    static const UScriptStruct* const ContextStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayEffectContext");
    if (Driver && ContextData && ContextStruct)
    {
        const auto SetMember = [ContextData](const wchar_t* Name, void* Object)
        {
            const UProperty* const Property = ContextStruct->FindPropertyByName(FName(Name, FNAME_Find));
            if (Property && Property->ElementSize == sizeof(FWeakObjectPtr))
            {
                *reinterpret_cast<FWeakObjectPtr*>(ContextData + Property->GetOffset_ForInternal()) = static_cast<UObject*>(Object);
            }
        };
        SetMember(L"Instigator", Driver);
        SetMember(L"EffectCauser", this);
        SetMember(L"InstigatorAbilitySystemComponent", static_cast<UAbilitySystemComponent*>(Driver->AbilitySystemComponent));
    }
    // The spec handle's first member is its spec, null when the effect class is.
    uint8_t* Spec = nullptr;
    const void* SpecHandle = nullptr;
    if (Outgoing.Set(L"GameplayEffectClass", DamageEffect) && Outgoing.Set(L"Level", 0.0f) && Outgoing.CopyStruct(L"Context", ContextHandle) && Outgoing.Call(reinterpret_cast<UObject*>(AbilitySystem)))
    {
        SpecHandle = Outgoing.GetAddress(L"ReturnValue");
        Spec = SpecHandle ? *static_cast<uint8_t* const*>(SpecHandle) : nullptr;
    }
    // CapturedSourceTags.GetSpecTags().AppendTags(DamageTags).
    static const UScriptStruct* const SpecStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.GameplayEffectSpec");
    static const UScriptStruct* const AggregatorStruct = FindObject<UScriptStruct>(nullptr, L"/Script/GameplayAbilities.TagContainerAggregator");
    static const UProperty* const SourceTagsProperty = SpecStruct ? SpecStruct->FindPropertyByName(FName(L"CapturedSourceTags", FNAME_Find)) : nullptr;
    static const UProperty* const SpecTagsProperty = AggregatorStruct ? AggregatorStruct->FindPropertyByName(FName(L"CapturedSpecTags", FNAME_Find)) : nullptr;
    if (Spec && SourceTagsProperty && SpecTagsProperty)
    {
        reinterpret_cast<FGameplayTagContainer*>(Spec + SourceTagsProperty->GetOffset_ForInternal() + SpecTagsProperty->GetOffset_ForInternal())->AppendTags(DamageTags);
    }
    Reflection::FParams SetByCaller(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:AssignSetByCallerMagnitude"), true);
    Reflection::FParams Apply(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemComponent:BP_ApplyGameplayEffectSpecToSelf"), true);
    const bool bApplied = Spec && SetByCaller.CopyStruct(L"SpecHandle", SpecHandle) && SetByCaller.Set(L"DataName", FName(L"EnvironmentDamage")) && SetByCaller.Set(L"Magnitude", Damage)
        && SetByCaller.Call(AbilityLibrary) && Apply.CopyStruct(L"SpecHandle", SpecHandle) && Apply.Call(reinterpret_cast<UObject*>(PawnAbilitySystem));
    UE_LOG(LogVehicles, Log, TEXT("%s ran into %s at %.0f km/h: %.0f damage%s, driver %s"), *GetName(), *Pawn->GetName(), SpeedKmh, Damage, bApplied ? TEXT("") : TEXT(" not applied"), *GetNameSafe(Driver));
    if (!bApplied)
    {
        return;
    }

    Reflection::FParams Event(FunctionAt(L"/Script/GameplayAbilities.AbilitySystemBlueprintLibrary:SendGameplayEventToActor"), true);
    FVehicleDamageEventData* const Payload = static_cast<FVehicleDamageEventData*>(Event.GetAddress(L"Payload"));
    if (Payload && Event.Set(L"Actor", reinterpret_cast<AActor*>(Pawn)) && Event.Set(L"EventTag", FGameplayTag{ FName(L"Event.Damage.Received", FNAME_Find) }))
    {
        // The vehicle's owner is its driver's controller.
        Payload->Instigator = reinterpret_cast<AActor*>(Cast<AFortPlayerController>(reinterpret_cast<UObject*>(GetOwner())));
        Payload->Target = reinterpret_cast<AActor*>(Pawn);
        Event.Call(AbilityLibrary);
    }
#endif
}

// 21.40's (0x148F3E660) takes the frame's seconds off each entry's Time and removes the ones that ran out, from
// AFortAthenaVehicle::Update. 14.50 and 14.60 have that step compiled out of Update without an emptied call, and nothing else
// touches Time there, so a vehicle damaged the same pawn only once. A timer per entry stands in for it.
void AFortAthenaVehicle::UpdateIgnoredPawnsForDamage(AFortPawn* Pawn)
{
#if WITH_SERVER_CODE
    UWorld* const World = Role == ROLE_Authority ? GetWorld() : nullptr;
    for (int32_t Index = 0; World && Index < PawnsToIgnoreForDamge.Num(); ++Index)
    {
        FIgnoredPawn& Ignored = PawnsToIgnoreForDamge[Index];
        if (Ignored.Pawn != Pawn || Ignored.Time != IgnoredPawnTime)
        {
            continue;
        }
        Ignored.Time = TimedIgnoredPawnTime;
        const FWeakObjectPtr WeakPawn(reinterpret_cast<const UObject*>(Pawn));
        FTimerHandle Handle;
        World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(this, [this, WeakPawn]()
        {
            const UObject* const IgnoredPawn = WeakPawn.Get();
            for (int32_t Entry = PawnsToIgnoreForDamge.Num() - 1; Entry >= 0; --Entry)
            {
                // A pawn that is gone leaves an empty entry.
                const UObject* const Listed = reinterpret_cast<const UObject*>(static_cast<AFortPawn*>(PawnsToIgnoreForDamge[Entry].Pawn));
                if (!Listed || (Listed == IgnoredPawn && PawnsToIgnoreForDamge[Entry].Time == TimedIgnoredPawnTime))
                {
                    PawnsToIgnoreForDamge.RemoveAt(Entry);
                }
            }
        }), IgnoredPawnTime, false);
        return;
    }
#endif
}

void AFortAthenaVehicle::PawnImpactHK(AFortAthenaVehicle* This, AFortPawn* Pawn)
{
    bool bIgnored = !bPawnImpactDamageStripped;
    for (int32_t Index = 0; Index < This->PawnsToIgnoreForDamge.Num() && !bIgnored; ++Index)
    {
        bIgnored = This->PawnsToIgnoreForDamge[Index].Pawn == Pawn;
    }
    if (!bIgnored)
    {
        This->DamageImpactedPawn(Pawn);
    }
    PawnImpactOG(This, Pawn);
    This->UpdateIgnoredPawnsForDamage(Pawn);
}

void AFortAthenaVehicle::HookPawnImpact()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || Natives::IFortVehicleInterface_GetVehicleConfigsIndex < 0 || !FIgnoredPawn::IsAvailable() || !Member_PawnsToIgnoreForDamge.IsAvailable()
        || !Member_PawnsToIgnoreForCollision.IsAvailable())
    {
        return;
    }
    // The damage's own call is compiled out of 14.60, so it goes before the call that followed it: the pawn's launch.
    uint8_t* const ImpactCall = Finder::VehiclePawnImpactCall(Member_PawnsToIgnoreForDamge.GetOffsetChecked(), Member_PawnsToIgnoreForCollision.GetOffsetChecked(), bPawnImpactDamageStripped);
    if (!ImpactCall)
    {
        return;
    }
    if (!UFortPhysicsVehicleConfigs::HasPawnImpactDamage() || !UFortGameData::HasVehicleImpactDamageTemplateGE() || !Member_CachedSpeed.IsAvailable() || !HasGetPawnAtSeat() || !FindStaticFunction_GetAllPassengers())
    {
        UE_CLOG(bPawnImpactDamageStripped, LogFortVehicle, Error, TEXT("Finder: a vehicle's damage to a pawn it runs into isn't restored, a member is missing"));
        return;
    }
    PawnImpactOG = reinterpret_cast<decltype(PawnImpactOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(ImpactCall), 1, 5));
    Hooks::RedirectCall(L"AFortAthenaVehicle::HandleVehiclePawnImpact's pawn", ImpactCall, reinterpret_cast<void*>(&PawnImpactHK));
#endif
}

// 21.40's AFortAthenaVehicle::BeginPlay (0x148E968B7) fills it from the configs' ServerExtraHealth, the later name. 12.21 to 14.20
// only take damage off it (12.61 0x84C8F0, 14.10 0xFF90A0) and read it (0x853990, 0xFFFF70): left at 0, the Choppa exploded as soon as
// its health was gone. 13.00+ runs this from BeginPlay's SetupToggleableShapeCollision. BeginPlay before it (12.61 0x18FC8C0, the
// Choppa's 0x84AFD0) has no emptied call left, so there the placed vehicles get it as they are rolled (RollGatedPlacedVehicles), any
// other Choppa from its driver's first state.
void AFortAthenaVehicle::InitServerCriticalHealth()
{
    AFortHoagieVehicle* const Choppa = Role == ROLE_Authority && AFortHoagieVehicle::HasServerCriticalHealth() && UFortHoagieVehicleConfigs::HasCriticalHealth()
        ? Cast<AFortHoagieVehicle>(reinterpret_cast<UObject*>(this)) : nullptr;
    if (!Choppa || Choppa->ServerCriticalHealth != 0.0f)
    {
        return;
    }
    // GetVehicleConfigs is found for 13.00+ only.
    const UFortHoagieVehicleConfigs* Configs = nullptr;
    if (Natives::IFortVehicleInterface_GetVehicleConfigsIndex >= 0)
    {
        Configs = Cast<UFortHoagieVehicleConfigs>(GetVehicleConfigs());
    }
    else
    {
        Configs = Choppa->FortHoagieVehicleConfigs;
    }
    if (Configs)
    {
        Choppa->ServerCriticalHealth = Configs->CriticalHealth;
        UE_LOG(LogFortVehicle, Log, TEXT("%s can take %.0f more damage once it goes down"), *GetName(), static_cast<float>(Choppa->ServerCriticalHealth));
    }
}

void AFortAthenaVehicle::SetupToggleableShapeCollisionHK(AFortAthenaVehicle* This)
{
    if (OnVehicleHitFunction && This->Role == ROLE_Authority)
    {
        This->OnActorHit.AddUniqueDynamic(This, OnVehicleHitFunction->GetFName());
    }
    if (OnVehicleOutOfHealthFunction && This->Role == ROLE_Authority)
    {
        FMulticastScriptDelegate& OnOutOfHealth = This->OnHandleOutOfHealthDelegate;
        OnOutOfHealth.AddUniqueDynamic(This, OnVehicleOutOfHealthFunction->GetFName());
    }
    This->InitServerCriticalHealth();
    This->SetupToggleableShapeCollision();
}

bool AFortAthenaVehicle::FuelLeakCheckHK(AFortAthenaVehicle* This, const FHitResult& Hit)
{
    This->AbsorbDamageIntoDamagablePart(Hit);
    return false;
}

// 13.40 (CL-14113327) keeps ModifyIncomingDamage (0x1E7B150; the cars' own, slot 0x106 0x124D210, ends in it) without
// AbsorbDamageIntoDamagablePart, which by 21.40's order stood at 0x1E7B2BE, before GetHealth. The vehicle binds the slot to its
// health set's DamageModifier (0x1E81850), whose answer is the damage the vehicle takes. The part gets the damage from before
// the clamp; 0 is a hit that doesn't count (the vehicle's own driver, a teammate) or a vehicle out of health.
float AFortAthenaVehicle::ModifyIncomingDamageHK(AFortAthenaVehicle* This, float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser)
{
    const FModifyIncomingDamageFunction* const OG = ModifyIncomingDamageOGs.Find(*reinterpret_cast<void***>(This));
    const float Modified = OG ? (*OG)(This, Damage, InTags, EffectContext, EventInstigator, DamageCauser) : Damage;
    if (Modified <= 0.0f || This->Role != ROLE_Authority)
    {
        return Modified;
    }
    float Remaining = Damage;
    This->AbsorbDamageIntoDamagablePart(Remaining, InTags, EffectContext, EventInstigator, DamageCauser, EventInstigator ? Cast<AFortPlayerPawn>(reinterpret_cast<UObject*>(EventInstigator->GetPawn())) : nullptr);
    if (Remaining >= Damage)
    {
        return Modified;
    }
    // What the part left over, with the game mode's factor on it. An answer cut down to the vehicle's health doesn't tell the factor.
    return Modified < This->GetHealth() ? Modified * (Remaining / Damage) : FMath::Min(Modified, Remaining);
}

// HandleDamaged calls it for every hit a player controller deals, with the vehicle's MetalOnHit (15.10 0x208CA19), whatever dealt
// it: what counts as a harvest is up to this function. No build has its body left; the pickaxe test is a best guess.
void AFortAthenaVehicle::TryGiveMetalOnHarvest(AActor* DamageCauser, AController* InController, int32_t MetalToGive)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(InController));
    const AFortWeapon* const Weapon = Cast<AFortWeapon>(reinterpret_cast<UObject*>(DamageCauser));
    const UFortWeaponItemDefinition* const WeaponData = Weapon ? static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData) : nullptr;
    if (Role != ROLE_Authority || !PlayerController || MetalToGive <= 0 || !WeaponData || WeaponData->ItemType != EFortItemType::GetWeaponHarvest())
    {
        return;
    }
    UFortWorldItemDefinition* const Metal = UFortKismetLibrary::K2_GetResourceItemDefinition(EFortResourceType::GetMetal());
    if (!Metal)
    {
        return;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Metal, MetalToGive, false);
    PlayerController->ClientReportGotResourceFromVehicle(this, MetalToGive);
    static bool bLogged = false;
    UE_CLOG(!bLogged, LogFortVehicle, Log, TEXT("Vehicle harvest: a pickaxe's hit on %s gives %d metal"), *GetName(), MetalToGive);
    bLogged = true;
#endif
}

void AFortAthenaVehicle::TryGiveMetalOnHarvestHK(IFortVehicleInterface* This, AActor* DamageCauser, AController* InController, int32_t MetalToGive)
{
    reinterpret_cast<AFortAthenaVehicle*>(reinterpret_cast<uint8_t*>(This) - Natives::AFortAthenaVehicle_VehicleInterfaceOffset)->TryGiveMetalOnHarvest(DamageCauser, InController, MetalToGive);
}

void AFortAthenaVehicle::HookMetalOnHarvest()
{
#if WITH_SERVER_CODE
    // HookDamageableParts finds the interface's offset (13.00+).
    const ptrdiff_t InterfaceOffset = Natives::AFortAthenaVehicle_VehicleInterfaceOffset;
    if (!StaticClass() || InterfaceOffset <= 0 || !UFortPhysicsVehicleConfigs::HasMetalOnHit())
    {
        return;
    }
    const int32_t Slot = Finder::VehicleTryGiveMetalOnHarvestSlot(UFortPhysicsVehicleConfigs::MetalOnHitOffset());
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; Slot >= 0 && It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(ClassDefault) + InterfaceOffset) : nullptr;
        if (VTable && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[Slot])))
        {
            Hooks::SwapVTable(L"IFortVehicleInterface::TryGiveMetalOnHarvest", VTable, Slot, reinterpret_cast<void*>(&TryGiveMetalOnHarvestHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: IFortVehicleInterface::TryGiveMetalOnHarvest is slot %d, restored in %d interface vtables"), Slot, Swapped);
#endif
}

void AFortAthenaVehicle::HookDamageableParts()
{
#if WITH_SERVER_CODE
    if (!StaticClass() || !Member_DamageableParts.IsAvailable() || !Member_BulletCollisionComponentTag.IsAvailable() || !UFortVehicleConfigs::HasDamageableParts()
        || !USkinnedMeshComponent::FindStaticFunction_GetBoneIndex()
        || !Finder::ResolveVehicleDamageableParts(Member_DamageableParts.GetOffsetChecked()))
    {
        return;
    }
    void** const VehicleVTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    const int32_t SetupIndex = Natives::AFortAthenaVehicle_SetupToggleableShapeCollisionIndex;
    const int32_t LeakIndex = Natives::AFortAthenaVehicle_FuelLeakCheckIndex;
    void* const Setup = VehicleVTable[SetupIndex];
    void* const LeakCheck = VehicleVTable[LeakIndex];
    SetupToggleableShapeCollisionOG = reinterpret_cast<decltype(SetupToggleableShapeCollisionOG)>(Setup);
    UFunction* const ModifyDamage = FindStaticFunction_ModifyIncomingDamage();
    const int32_t ModifyIndex = ModifyDamage && UAbilitySystemBlueprintLibrary::HasEffectContextGetHitResult() ? Finder::ImplementationIndex(ModifyDamage) : -1;
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        // A fuel leak check of its own (13.40's cars, 0x1248950) can't tell a hit: the damage itself does.
        if (VTable && ModifyIndex >= 0 && VTable[SetupIndex] == Setup && VTable[LeakIndex] != LeakCheck && VTable[LeakIndex] != reinterpret_cast<void*>(&FuelLeakCheckHK))
        {
            ModifyIncomingDamageOGs.Add(VTable, reinterpret_cast<FModifyIncomingDamageFunction>(VTable[ModifyIndex]));
            Hooks::SwapVTable(L"AFortAthenaVehicle::SetupToggleableShapeCollision", VTable, SetupIndex, reinterpret_cast<void*>(&SetupToggleableShapeCollisionHK));
            Hooks::SwapVTable(L"AFortAthenaVehicle::ModifyIncomingDamage", VTable, ModifyIndex, reinterpret_cast<void*>(&ModifyIncomingDamageHK));
            UE_LOG(LogFortVehicle, Log, TEXT("Finder: %s's damageable parts take their damage from ModifyIncomingDamage (slot 0x%X)"), *It->GetName(), ModifyIndex);
            ++Swapped;
            continue;
        }
        // A class with its own setup keeps both.
        if (VTable && VTable[SetupIndex] == Setup && VTable[LeakIndex] == LeakCheck)
        {
            Hooks::SwapVTable(L"AFortAthenaVehicle::SetupToggleableShapeCollision", VTable, SetupIndex, reinterpret_cast<void*>(&SetupToggleableShapeCollisionHK));
            Hooks::SwapVTable(L"AFortAthenaVehicle::HandleDamaged's hit", VTable, LeakIndex, reinterpret_cast<void*>(&FuelLeakCheckHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: the vehicles' damageable parts are restored in %d vehicle classes"), Swapped);
    if (UFunction* const DestroyParts = FindStaticFunction_DestroyAllDamageableParts(); DestroyParts && Finder::ExecRunsStub(DestroyParts) && (Natives::FFrame_Step || Finder::ResolveScriptFrame()))
    {
        DestroyParts->SetNativeFunc(&execDestroyAllDamageableParts);
        UE_LOG(LogFortVehicle, Log, TEXT("Hook AFortAthenaVehicle::DestroyAllDamageableParts: native"));
    }
#endif
}

void AFortAthenaVehicle::HookVTables()
{
    HookDamageableParts();
    HookImpactDamage();
    HookOutOfHealth();
    HookPawnImpact();
    HookMetalOnHarvest();
    HookSurfaceType();
    ResolvePhysicsStateMembers(FindStaticFunction_ServerMove() ? FindStaticFunction_ServerMove() : FindStaticFunction_ServerUpdatePhysicsParams());
    RestoreStrippedImplementation(L"AFortAthenaVehicle::ServerUpdatePhysicsParams_Implementation", FindStaticFunction_ServerUpdatePhysicsParams(), reinterpret_cast<void*>(&ServerUpdatePhysicsParams_ImplementationHK));
    RestoreStrippedImplementation(L"AFortPhysicsPawn::ServerMove_Implementation", FindStaticFunction_ServerMove(), reinterpret_cast<void*>(&ServerMove_ImplementationHK));
    RestoreStrippedImplementation(L"AFortAthenaVehicle::ServerUsingRiftPortal_Implementation", FindStaticFunction_ServerUsingRiftPortal(), reinterpret_cast<void*>(&ServerUsingRiftPortal_ImplementationHK));

    // ReplicatedInputParams is a reflected struct: without it (or its struct) there is nothing to restore into.
    if (FindStaticFunction_ServerUpdateInputParams())
    {
        if (!FReplicatedAthenaVehicleInputState::StaticStruct())
        {
            UE_LOG(LogFortVehicle, Error, TEXT("Finder: FReplicatedAthenaVehicleInputState not found, ServerUpdateInputParams stays empty"));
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
// 0xE9, also empty) are left out: they don't move anything. 13.00's ClientAckGoodMove_Implementation (slot 0xEC
// 0x1995650) ignores its key and only fills the report ServerUpdateStateSync takes back, at most every 1.5 s; the state's
// SyncKey isn't a sequence number either (21.40 AFortPhysicsPawn::SendPhysicsUpdateToServer 0x1488EA920).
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

void AFortAthenaVehicle::ServerUsingRiftPortal_ImplementationHK(AFortAthenaVehicle* This, AActor* RiftPortal)
{
    This->ServerUsingRiftPortal_Implementation(RiftPortal);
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
        UE_LOG(LogFortVehicle, Log, TEXT("Vehicle weapon: %s leaves seat %d of %s; its %s takes back what the seat gave"), Pawn ? *Pawn->GetName() : TEXT("nobody"), SeatIdx,
            *GetName(), *WeaponComponent->GetName());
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
    UE_LOG(LogFortVehicle, Log, TEXT("Vehicle weapon: %s moves out of seat %d of %s; its %s takes back what the seat gave"), *Pawn->GetName(), SeatIdx,
        *GetName(), *WeaponComponent->GetName());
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

AFortPawn* AFortAthenaVehicle::GetPawnAtSeat(int32_t SeatIdx) const
{
    Reflection::FParams Params(FindStaticFunction_GetPawnAtSeat(), true);
    if (!FindStaticFunction_GetPawnAtSeat() || !Params.Set<int32_t>(L"SeatIdx", SeatIdx) || !Params.Call(const_cast<AFortAthenaVehicle*>(this)))
    {
        return nullptr;
    }
    UObject** const Pawn = Params.Get<UObject*>(L"ReturnValue");
    return Pawn ? Cast<AFortPawn>(*Pawn) : nullptr;
}

USceneComponent* AFortAthenaVehicle::GetSkeletalMeshComponent() const
{
    UClass* const VehicleClass = AFortAthenaSKVehicle::StaticClass();
    return VehicleClass && reinterpret_cast<const UObject*>(this)->IsA(VehicleClass) ? static_cast<USceneComponent*>(static_cast<const AFortAthenaSKVehicle*>(this)->SkeletalMesh) : nullptr;
}

TArray<AFortPlayerPawn*> AFortAthenaVehicle::GetAllPassengers() const
{
    TArray<AFortPlayerPawn*> Riders;
    Reflection::FParams Params(FindStaticFunction_GetAllPassengers(), true);
    if (Params.Call(const_cast<AFortAthenaVehicle*>(this)))
    {
        if (const TArray<AFortPlayerPawn*>* const Pawns = Params.Get<TArray<AFortPlayerPawn*>>(L"ReturnValue"))
        {
            for (AFortPlayerPawn* const Pawn : *Pawns)
            {
                Riders.Add(Pawn);
            }
        }
    }
    return Riders;
}

bool AFortAthenaVehicle::HasAnyVehicleTag(const FGameplayTagContainer& Tags) const
{
    return Member_GameplayTags.IsAvailable() && static_cast<const FGameplayTagContainer&>(GameplayTags).HasAny(Tags);
}

void AFortAthenaVehicle::EjectAllPlayers()
{
    if (FindStaticFunction_EjectAllPlayers())
    {
        ProcessEvent(FindStaticFunction_EjectAllPlayers(), nullptr);
    }
}

bool AFortAthenaVehicle::IsInWater() const
{
    Reflection::FParams Params(FindStaticFunction_IsInWater());
    return FindStaticFunction_IsInWater() && Params.Call(const_cast<AFortAthenaVehicle*>(this)) && Params.Take<bool>(L"ReturnValue");
}

static UFunction* GetWaterDepthFunction()
{
    static UFunction* const Function = FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortVehicleInterface:GetWaterDepth");
    return Function;
}

bool AFortAthenaVehicle::HasGetWaterDepth()
{
    return GetWaterDepthFunction() && FindStaticFunction_IsInWater() && FindStaticFunction_EjectAllPlayers() && FindStaticFunction_GetHealth();
}

float AFortAthenaVehicle::GetWaterDepth() const
{
    Reflection::FParams Params(GetWaterDepthFunction());
    return GetWaterDepthFunction() && Params.Call(const_cast<AFortAthenaVehicle*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

bool AFortAthenaVehicle::HasPreviousLinearVelocity()
{
    return PreviousLinearVelocityOffset > 0;
}

FVector AFortAthenaVehicle::GetPreviousLinearVelocity() const
{
    return HasPreviousLinearVelocity() ? *reinterpret_cast<const FVector*>(reinterpret_cast<const uint8_t*>(this) + PreviousLinearVelocityOffset) : FVector(0.0f, 0.0f, 0.0f);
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

static int32_t HasBeenEnteredIndex()
{
    static const int32_t Index = Finder::VehicleHasBeenEnteredSlot();
    return Index;
}

bool AFortAthenaVehicle::CanTellIfEntered()
{
    return StaticClass() && HasBeenEnteredIndex() >= 0;
}

bool AFortAthenaVehicle::HasBeenEntered() const
{
    UClass* const VehicleInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortVehicleInterface");
    void* const Interface = CanTellIfEntered() ? Natives::UObject_GetInterfaceAddress(const_cast<AFortAthenaVehicle*>(this), VehicleInterface) : nullptr;
    return Interface && CallVirtual<bool>(Interface, HasBeenEnteredIndex());
}

void AFortAthenaVehicle::OnExitVehicleHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx)
{
    if (const FOnExitVehicleFunction* Original = OnExitVehicleOGs.Find(*reinterpret_cast<void***>(This)))
    {
        (*Original)(This, Pawn, SeatIdx);
    }
    AFortAthenaVehicle* const Vehicle = reinterpret_cast<AFortAthenaVehicle*>(reinterpret_cast<uint8_t*>(This) - VehicleInterfaceOffset);
    Vehicle->OnExitVehicle(Pawn, SeatIdx);
#if WITH_SERVER_CODE
    AFortVehicleManager::OnVehicleLeftByRider(Vehicle);
#endif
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
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: AFortAthenaVehicle::OnExitVehicle (interface %s, slot %d) or GetSeatWeaponComponent wasn't found, so vehicle seats keep their weapon in the player's hands"),
            (Interface != nullptr) ? TEXT("true") : TEXT("false"), Index);
        return;
    }
    VehicleInterfaceOffset = Interface - reinterpret_cast<uint8_t*>(Default);
    OnExitVehicleIndex = Index;
    // The slot the B.R.U.T.E.'s code calls HandleSeatChange (FortCharacterVehicle.cpp): the short one past OnExitVehicle that
    // shares its exit sound helper (11.20 0x18A41A0). 11.20's starts with the pawn's null check, and a lone match
    // without it is left alone. 13.30's (0x24F00B0) has it after a broadcast: the finder tells it from the slot it shares the
    // helper with.
    const int32_t SeatLeftIndex = Finder::VehicleHandleSeatChangeSlot(*reinterpret_cast<void***>(Interface), Index, true);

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
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortAthenaVehicle::OnExitVehicle (interface slot %d) and PostPawnExitSeat (slot %d) don't tell the seat's weapon component: restored in %d interface vtables, %d still do"),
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
