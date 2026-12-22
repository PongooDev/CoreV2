#include "pch.h"
#include "Athena/FortAthenaVehicle.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "PhysicsEngine/BodySetup.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"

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
    // own simulation between them, so the large ones are logged, each against the state the server last took.
    struct FAppliedPhysicsState
    {
        FVector Translation;
        FQuat Rotation;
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
        if (Gap >= NewDriveGap || ServerDrift > MaxServerDrift || ServerTurn > MaxServerTurn || DriverStep > MaxDriverStep || DriverTurn > MaxDriverTurn)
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
    if (Role != ROLE_Authority || DamageableParts.Num() == 0)
    {
        return;
    }
    // ElementIndex is replicated with the shooter's hit (FHitResult::NetSerialize, 13.00 0x464A630); 0xFF when the hit has
    // none. It numbers a shape of the hit's own Component, so a hit on another one (the ground or the building the vehicle
    // flew into) and the empty hit HandleDamaged starts from (all 0, no Component) name none of the vehicle's parts.
    static UScriptStruct* const HitStruct = FindObject<UScriptStruct>(nullptr, L"/Script/Engine.HitResult");
    static const UProperty* const ElementIndexProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"ElementIndex", FNAME_Find)) : nullptr;
    static const UProperty* const ComponentProperty = HitStruct ? HitStruct->FindPropertyByName(FName(L"Component", FNAME_Find)) : nullptr;
    if (!ElementIndexProperty || ElementIndexProperty->ElementSize != sizeof(uint8_t) || !ComponentProperty || ComponentProperty->ElementSize != sizeof(FWeakObjectPtr))
    {
        return;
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
        return;
    }
    // Broken already (0), or with a health.
    if (DamageableParts[HitPart].Health > -1.0f)
    {
        return;
    }

    TStructArray<FVehicleDamageablePart> Prev;
    const int32_t PartSize = DamageableParts.ElementSize();
    Prev.AddZeroed(DamageableParts.Num(), PartSize);
    FMemory::Memcpy(Prev.GetData(), DamageableParts.GetData(), static_cast<size_t>(DamageableParts.Num()) * PartSize);
    DamageableParts[HitPart].Health = 0.0f;
    // The server's own: the shape stops blocking shots, and the vehicle's OnDamageablePartHealthChanged runs.
    Natives::AFortAthenaVehicle_OnRep_DamageableParts(this, Prev);
    Prev.Empty();
    ForceNetUpdate();
    UE_LOG(LogFortVehicle, Log, TEXT("Vehicle parts: part %d of %s broke (shape %d)"), HitPart, *GetName(), ElementIndex);
#endif
}

void AFortAthenaVehicle::SetupToggleableShapeCollisionHK(AFortAthenaVehicle* This)
{
    This->SetupToggleableShapeCollision();
}

bool AFortAthenaVehicle::FuelLeakCheckHK(AFortAthenaVehicle* This, const FHitResult& Hit)
{
    This->AbsorbDamageIntoDamagablePart(Hit);
    return false;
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
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        // A class with its own of either keeps both.
        if (VTable && VTable[SetupIndex] == Setup && VTable[LeakIndex] == LeakCheck)
        {
            Hooks::SwapVTable(L"AFortAthenaVehicle::SetupToggleableShapeCollision", VTable, SetupIndex, reinterpret_cast<void*>(&SetupToggleableShapeCollisionHK));
            Hooks::SwapVTable(L"AFortAthenaVehicle::HandleDamaged's hit", VTable, LeakIndex, reinterpret_cast<void*>(&FuelLeakCheckHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: the vehicles' damageable parts are restored in %d vehicle classes"), Swapped);
#endif
}

void AFortAthenaVehicle::HookVTables()
{
    HookDamageableParts();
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
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: AFortAthenaVehicle::OnExitVehicle (interface %s, slot %d) or GetSeatWeaponComponent wasn't found, so vehicle seats keep their weapon in the player's hands"),
            (Interface != nullptr) ? TEXT("true") : TEXT("false"), Index);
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
    if (!SeatLeft || FMemory::Memcmp(reinterpret_cast<const void*>(SeatLeft), TestPawn, sizeof(TestPawn)) != 0)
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
