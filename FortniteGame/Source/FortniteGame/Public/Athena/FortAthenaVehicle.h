#pragma once

#include "GameFramework/Pawn.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

class AController;
class AFortPawn;
class AFortPlayerPawn;
class IFortVehicleInterface;
class UFortVehicleSeatWeaponComponent;
class UFortWeaponItemDefinition;
class USkinnedMeshComponent;
struct FGameplayEffectContextHandle;
struct FHitResult;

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

// The values of the vehicle's UFortVehicleMovementSet, one float for each attribute, by its name.
struct FReplicatedAthenaVehicleAttributes
{
    DefineUnrealStruct(FReplicatedAthenaVehicleAttributes, FortniteGame)
};

// A wheel (or another of the vehicle's contacts). Its last trace's FHitResult is unreflected.
struct FVehicleSpringInfo
{
    DefineUnrealStruct(FVehicleSpringInfo, FortniteGame)
};

// 13.00+: a part of a vehicle that can break: the collision shape that goes and the bone that hides with it. MaxHealth is
// -1 unless it is set (the struct's constructor, 13.00 0x2F8D4C0).
struct FVehicleDamageablePartConfig
{
    DefineUnrealStruct(FVehicleDamageablePartConfig, FortniteGame)

public:
    DefineUProperty(FName, ShapeName)
    DefineUProperty(FName, BoneName)
    DefineUProperty(float, MaxHealth)
};

// Its replicated state. OnRep_DamageableParts takes a part as broken when its Health is above -1 and not above 0.
struct FVehicleDamageablePart
{
    DefineUnrealStruct(FVehicleDamageablePart, FortniteGame)

public:
    DefineUProperty(int32_t, ConfigIndex)
    DefineUProperty(int32_t, BoneIndex)
    DefineUProperty(int32_t, ShapeIndex)
    DefineUProperty(float, Health)
};

class UFortVehicleConfigs : public UObject
{
    DefineUnrealClass(UFortVehicleConfigs, FortniteGame)

public:
    DefineUStructArrayProperty(FVehicleDamageablePartConfig, DamageableParts)
    static bool HasDamageableParts() { return StaticClass() && Member_DamageableParts.IsAvailable(); }
};

class UFortPhysicsVehicleConfigs : public UFortVehicleConfigs
{
    // 7.40's and 8.51's UFortVehicleConfigs has these members itself.
    DefineRenamedUnrealClass(UFortPhysicsVehicleConfigs, UFortVehicleConfigs, FortniteGame)

public:
    DefineUProperty(float, ImpactDamageSafeDegrees)
    DefineUProperty(float, MinImpactMagnitudeToDealDamageKmH)
    DefineUProperty(float, MaxImpactDamage)
    DefineUProperty(float, ImpactDamagePerImpulse)
    DefineUProperty(float, ImpactReductionPerTransverseVelocity)
    DefineUProperty(float, MaxImpactDamageReduction)
    DefineUProperty(float, PlayerImpactDamageMultiplier)
    // All of them, or none: they came together.
    static bool HasImpactDamage()
    {
        return StaticClass() && Member_ImpactDamageSafeDegrees.IsAvailable() && Member_MinImpactMagnitudeToDealDamageKmH.IsAvailable() && Member_MaxImpactDamage.IsAvailable()
            && Member_ImpactDamagePerImpulse.IsAvailable() && Member_ImpactReductionPerTransverseVelocity.IsAvailable() && Member_MaxImpactDamageReduction.IsAvailable()
            && Member_PlayerImpactDamageMultiplier.IsAvailable();
    }
    // What a pawn the vehicle runs into takes: the speeds in km/h, and the damage at each of the two.
    DefineUProperty(float, MinSpeedToDamage)
    DefineUProperty(float, MaxSpeedToDamage)
    DefineUProperty(float, MinSpeedDamage)
    DefineUProperty(float, MaxSpeedDamage)
    DefineUProperty(float, MinSpeedDamageNoPlayer)
    DefineUProperty(float, MaxSpeedDamageNoPlayer)
    DefineUProperty(float, MinSpeedAIDamage)
    DefineUProperty(float, MaxSpeedAIDamage)
    DefineUProperty(float, MinSpeedAIDamageNoPlayer)
    DefineUProperty(float, MaxSpeedAIDamageNoPlayer)
    static bool HasPawnImpactDamage()
    {
        return StaticClass() && Member_MinSpeedToDamage.IsAvailable() && Member_MaxSpeedToDamage.IsAvailable() && Member_MinSpeedDamage.IsAvailable() && Member_MaxSpeedDamage.IsAvailable()
            && Member_MinSpeedDamageNoPlayer.IsAvailable() && Member_MaxSpeedDamageNoPlayer.IsAvailable() && Member_MinSpeedAIDamage.IsAvailable() && Member_MaxSpeedAIDamage.IsAvailable()
            && Member_MinSpeedAIDamageNoPlayer.IsAvailable() && Member_MaxSpeedAIDamageNoPlayer.IsAvailable();
    }
    // The metal a pickaxe's hit gives (FScalableFloat; the cars' row Default.Valet.MetalHarvestedPerHit is 2).
    DefineUStructProperty(FScalableFloat, MetalOnHit)
    static bool HasMetalOnHit() { return StaticClass() && Member_MetalOnHit.IsAvailable(); }
    static int32_t MetalOnHitOffset() { return Member_MetalOnHit.GetOffsetChecked(); }
    static int32_t ImpactDamagePerImpulseOffset() { return Member_ImpactDamagePerImpulse.GetOffsetChecked(); }
    DefineUProperty(float, LateralFriction)
    static bool HasLateralFriction() { return StaticClass() && Member_LateralFriction.IsAvailable(); }
    static int32_t LateralFrictionOffset() { return Member_LateralFriction.GetOffsetChecked(); }
};

// The impacts of one direction, which deal damage once (13.00's reflected layout; HookImpactDamage checks its size).
struct FVehicleImpactBucket
{
    // cm/s
    float CurrentImpact = 0.0f;
    // Core keeps the world time it runs out at: Epic's tick that would count it down is stripped.
    float CurrentTimeout = 0.0f;
    FVector BucketNormal;
    bool bIsFallingImpact = false;
    bool bHasBeenApplied = false;
};
static_assert(sizeof(FVehicleImpactBucket) == 0x18);

// A pawn the vehicle has just damaged, which it doesn't damage again while Time (seconds) lasts.
struct FIgnoredPawn
{
    DefineUnrealStruct(FIgnoredPawn, FortniteGame)

public:
    DefineUProperty(AFortPawn*, Pawn)
    DefineUProperty(float, Time)
    static bool IsAvailable() { return StaticStruct() && Member_Pawn.IsAvailable() && Member_Time.IsAvailable(); }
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
    DefineUStructArrayProperty(FVehicleDamageablePart, DamageableParts)
    DefineUProperty(FName, BulletCollisionComponentTag)
    DefineBitfieldUProperty(bIgnoreAllFallingDamage)
    DefineBitfieldUProperty(bIgnoreNextFallingDamage)
    DefineBitfieldUProperty(bCanPassengerPawnsTakeDamage)
    // cm/s
    DefineOptionalUProperty(float, CachedSpeed)
    DefineUFunction(GetAllPassengers)
    // Epic's spelling.
    DefineUStructArrayProperty(FIgnoredPawn, PawnsToIgnoreForDamge)
    DefineUProperty(TArray<AFortPawn*>, PawnsToIgnoreForCollision)
    DefineUProperty(FGameplayTagContainer, GameplayTags)
    // 13.00+: the seats' riders have left or taken one (dynamic; the vehicle's interface, the pawn, the seat).
    DefineUProperty(FMulticastScriptDelegate, OnPawnEnteredVehicleAtSeat)
    DefineUProperty(FMulticastScriptDelegate, OnPawnExitedVehicleFromSeat)
    // The same for every seat, a change of seats too. 14.40 broadcasts the first from OnEnterVehicle (0x275E9D0) and the
    // second from PostPawnExitSeat (0x2762250), which also runs after OnExitVehicle.
    DefineUProperty(FMulticastScriptDelegate, OnPawnEnteredVehicleSeat)
    DefineUProperty(FMulticastScriptDelegate, OnPawnExitedVehicleSeat)
    DefineUFunction(OnImpactDamageApplied)
    DefineUFunction(ModifyIncomingDamage)
    DefineUFunction(DestroyAllDamageableParts)
    DefineUFunction(GetHealth)
    DefineUFunction(EjectAllPlayers)
    DefineUFunction(IsInWater)
    DefineUStructProperty(FReplicatedAthenaVehicleAttributes, VehicleAttributes)
    DefineUStructArrayProperty(FVehicleSpringInfo, Springs)
    // EPhysicalSurface
    DefineUProperty(uint8_t, SurfaceTypeVehicleOn)
    DefineUFunction(OnRep_SurfaceTypeVehicleOn)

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
    // Whether a pawn ever took a seat (IFortVehicleInterface's, unreflected; the name is Core's). False where the slot
    // wasn't found (CanTellIfEntered).
    bool HasBeenEntered() const;
    static bool CanTellIfEntered();

    // 13.00+: the replicated DamageableParts (the Choppa's windows), whose server side the client builds strip.
    void SetupToggleableShapeCollision();
    // Core's name, for a step of 21.40's BeginPlay: the Choppa's ServerCriticalHealth, if nothing has set it. Nothing for other vehicles.
    void InitServerCriticalHealth();
    // Core's name. 12.00 to 12.61: OnVehicleHit hears the vehicle's hits from now on. Nothing on the builds that bind it from BeginPlay.
    void BindVehicleHit();
    // 13.40+: 21.40's name and signature. Takes what the struck part absorbs off Damage.
    void AbsorbDamageIntoDamagablePart(float& Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser,
        AFortPlayerPawn* FortPlayerPawn);
    // The same for the vehicles whose damage only shows its hit (see the .cpp).
    void AbsorbDamageIntoDamagablePart(const FHitResult& Hit);
    float GetHealth() const;
    // IFortVehicleInterface's. Usually the configs class's default object, which every vehicle of the type shares.
    UFortVehicleConfigs* GetVehicleConfigs() const;
    void EjectAllPlayers();
    // VehicleAttributes' member of that name, if it has one.
    void SetVehicleAttribute(const FName& AttributeName, float Value);
    TOptional<float> GetVehicleAttribute(const FName& AttributeName) const;
    static bool HasVehicleAttributes();
    bool IsInWater() const;
    // How deep the vehicle is under the surface of the water it is in, IFortVehicleInterface's (13.40).
    float GetWaterDepth() const;
    static bool HasGetWaterDepth();
    // The body's velocity at the last physics step, so before a hit that is being reported; HookImpactDamage finds it.
    FVector GetPreviousLinearVelocity() const;
    static bool HasPreviousLinearVelocity();
    TArray<AFortPlayerPawn*> GetAllPassengers() const;
    // Null for an empty seat, or where the build has no such function. The driver sits in seat 0.
    AFortPawn* GetPawnAtSeat(int32_t SeatIdx) const;
    static bool HasGetPawnAtSeat() { return FindStaticFunction_GetPawnAtSeat(); }
    // Core's: AFortAthenaSKVehicle's SkeletalMesh, with the seats' sockets; null on a vehicle of another kind.
    USceneComponent* GetSkeletalMeshComponent() const;
    static bool HasSeatDelegates() { return StaticClass() && Member_OnPawnEnteredVehicleAtSeat.IsAvailable() && Member_OnPawnExitedVehicleFromSeat.IsAvailable() && FindStaticFunction_GetAllPassengers(); }
    static bool HasEverySeatDelegates() { return StaticClass() && Member_OnPawnEnteredVehicleSeat.IsAvailable() && Member_OnPawnExitedVehicleSeat.IsAvailable() && HasGetPawnAtSeat(); }
    // Whether the vehicle has one of the tags; false where the build doesn't reflect its GameplayTags.
    bool HasAnyVehicleTag(const FGameplayTagContainer& Tags) const;
    void DestroyAllDamageableParts();
    // 21.40's name and signature: the part of that shape goes, whatever health it has left.
    void BreakDamageablePart(const FName& ShapeName);

    // What a collision does to the vehicle's health and its riders', stripped. 21.40's names; its ApplyImpactDamage takes the
    // bucket alone, and nothing is left to tell what it did with AddImpact's TransverseSpeed. Speeds in cm/s.
    bool AddImpact(float ImpactMagnitude, const FVector& ImpactNormal, float TransverseSpeed, bool bIsFallingImpact);
    void ApplyImpactDamage(const FVehicleImpactBucket& Impact, float TransverseSpeed);
    // Core's name: the damage HandleVehiclePawnImpact deals the pawn the vehicle ran into, stripped in 14.60 and in 21.40.
    void DamageImpactedPawn(AFortPawn* Pawn);
    // Whether the build reflects what AddImpact needs (7.00+).
    static bool HasAddImpact();

    // IFortVehicleInterface's (21.40's name and signature): what a player's hit on the vehicle gives, stripped.
    void TryGiveMetalOnHarvest(AActor* DamageCauser, AController* InController, int32_t MetalToGive);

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
    // The component tagged BulletCollisionComponentTag, whose body the parts' shapes are in.
    USkinnedMeshComponent* GetBulletCollisionComponent() const;
    // The part whose shape Hit struck, else INDEX_NONE.
    int32_t FindDamageablePart(const FHitResult& Hit) const;
    // INDEX_NONE: every part.
    void SetDamageablePartHealth(int32_t PartIndex, float Health);
    static void HookDamageableParts();
    static void HookImpactDamage();
    static void HookPawnImpact();
    static void HookMetalOnHarvest();
    static void TryGiveMetalOnHarvestHK(IFortVehicleInterface* This, AActor* DamageCauser, AController* InController, int32_t MetalToGive);
    static inline bool bPawnImpactDamageStripped = false;
    // The last call of HandleVehiclePawnImpact.
    static inline void (*PawnImpactOG)(AFortAthenaVehicle* This, AFortPawn* Pawn) = nullptr;
    static void PawnImpactHK(AFortAthenaVehicle* This, AFortPawn* Pawn);
    // 21.40's name; its own takes the frame's seconds. Takes the pawn off PawnsToIgnoreForDamge once its Time is over.
    void UpdateIgnoredPawnsForDamage(AFortPawn* Pawn);
    // Keeps SurfaceTypeVehicleOn, the surface the wheels are on.
    void UpdateSurfaceTypeVehicleIsOn();
    static void HookSurfaceType();
    // The offset in FVehicleSpringInfo of its hit's PhysMaterial; -1 where SurfaceTypeVehicleOn isn't restored.
    static inline int32_t SpringPhysMaterialOffset = -1;
    // OnActorHit's (FActorHitSignature).
    void OnVehicleHit(AActor* OtherActor, const FVector& NormalImpulse, const FHitResult& Hit);
    DECLARE_FUNCTION(execOnVehicleHit);
    static inline UFunction* OnVehicleHitFunction = nullptr;
    // FortPhysicsVehicleConfigs (21.40's name), which no build reflects; 0 when not found. Only looked for on 12.00 to 12.61.
    static inline int32_t FortPhysicsVehicleConfigsOffset = 0;
    // OnHandleOutOfHealthDelegate's.
    void OnVehicleOutOfHealth(AController* EventInstigator);
    DECLARE_FUNCTION(execOnVehicleOutOfHealth);
    static inline UFunction* OnVehicleOutOfHealthFunction = nullptr;
    static void HookOutOfHealth();
    static inline void (*SetupToggleableShapeCollisionOG)(AFortAthenaVehicle* This) = nullptr;
    static void SetupToggleableShapeCollisionHK(AFortAthenaVehicle* This);
    static bool FuelLeakCheckHK(AFortAthenaVehicle* This, const FHitResult& Hit);
    using FModifyIncomingDamageFunction = float (*)(AFortAthenaVehicle* This, float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator,
        AActor* DamageCauser);
    // Each class's own, by its vtable.
    static inline TMap<void**, FModifyIncomingDamageFunction> ModifyIncomingDamageOGs;
    static float ModifyIncomingDamageHK(AFortAthenaVehicle* This, float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser);
    DECLARE_FUNCTION(execDestroyAllDamageableParts);
    static void ServerUpdatePhysicsParams_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehiclePhysicsState& InState);
    static void ServerMove_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehiclePhysicsState& InState);
    static void ServerUpdateInputParams_ImplementationHK(AFortAthenaVehicle* This, const FReplicatedAthenaVehicleInputState& InState);
    static void ServerUsingRiftPortal_ImplementationHK(AFortAthenaVehicle* This, AActor* RiftPortal);
};

// The vehicles with a skeletal mesh (the cars, the quad and most others).
class AFortAthenaSKVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortAthenaSKVehicle, FortniteGame)

public:
    DefineOptionalUProperty(USceneComponent*, SkeletalMesh)
};
