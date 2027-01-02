#pragma once

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/ScriptDelegates.h"
#include "Templates/SubclassOf.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AController;
class AFortPlayerController;
class AFortPlayerPawn;
class AFortProjectileBase;
class AFortWaterBodyActor;
class AFortWeapon;
class UFortWaterInteractionComponent;
class UFortWeaponItemDefinition;
class UFortWorldItem;
class UPrimitiveComponent;
class UProjectileMovementComponent;
struct FHitResult;

class EHeldObjectState
{
    DefineUnrealEnum(EHeldObjectState, FortniteGame)
    DefineUEnumValue(Unheld)
    DefineUEnumValue(Held)
    DefineUEnumValue(Thrown)
    DefineUEnumValue(Placed)
    DefineUEnumValue(Dropped)
};

// Where the object left its holder and how it moves from there, for the clients (RepIncrement counts each release).
struct FHeldObjectMovementReplicatedData
{
    DefineUnrealStruct(FHeldObjectMovementReplicatedData, FortniteGame)

public:
    DefineUProperty(uint8_t, RepIncrement)
    DefineUProperty(FVector, DetachLocation)
    DefineUProperty(FRotator, DetachRotation)
    DefineUProperty(FVector, MovementVelocity)
};

// What makes an actor a physics object (a held object can have one from 14.20 on; 16.00, CL-15685441: the Spire's runestone).
class UFortPhysicsObjectComponent : public UActorComponent
{
    DefineUnrealClass(UFortPhysicsObjectComponent, FortniteGame)

public:
    DefineOptionalUProperty(UPrimitiveComponent*, SimulatingComponent)
};

// 21.40's library. 16.00 has no such class yet, so its two functions take the actor's component instead of the actor
// (IFortPhysicsObjectInterface's getter answers it there).
class UFortPhysicsSimulationLibrary
{
public:
    static void StartSimulatingPhysicsObject(UFortPhysicsObjectComponent* PhysicsObject);
    static void StopSimulatingPhysicsObject(UFortPhysicsObjectComponent* PhysicsObject);
};

// A building actor a player carries, throws, drops or places (11.30 CL-10708866 on: BGA_HeldObject_Parent, the Sneaky
// Snowman's B_HeldObject_Snowball). The Blueprint's BlueprintOnInteract calls PickupHeldObject; WID_HeldObject_Component's
// abilities call ThrowHeldObject and OnThrowComplete (GA_HeldObject_Throw_Component), PlaceHeldObject
// (GA_HeldObject_Place_Component) and DropHeldObject (GA_HeldObject_Component_Passive's cancelled end). The getters,
// CanInteract, OnRep_OwningPawn and BeginPlay (which binds HandleOwnerDestroyed and HandleOwnerAsBuildingActorDestroyed)
// are intact; those eight and ThrownObjectStopped are stripped (11.30: execs ending in the shared empty function 0x...92b85450, 0x...915f4130,
// 0x...92d2f4b0, 0x...92c50ee0), so nothing could be picked up.
class UFortHeldObjectComponent : public UActorComponent
{
    DefineUnrealClass(UFortHeldObjectComponent, FortniteGame)
    DefineUFunction(CanInteract)
    DefineUFunction(DropHeldObject)
    DefineUFunction(GetGravityScale)
    DefineUFunction(GetMaxSpeed)
    DefineUFunction(GuideProjectileStopped)
    DefineUFunction(HandleGuideProjectileDestroyed)
    DefineUFunction(HandleOwnerAsBuildingActorDestroyed)
    DefineUFunction(HandleOwnerDestroyed)
    DefineUFunction(OnRep_OwningPawn)
    DefineUFunction(OnThrowComplete)
    DefineUFunction(OnWeaponUnequipped)
    DefineUFunction(PickupHeldObject)
    DefineUFunction(PlaceHeldObject)
    DefineUFunction(ThrowHeldObject)
    DefineUFunction(ThrownObjectEnteredWater)
    DefineUFunction(ThrownObjectStopped)

public:
    DefineUProperty(TAssetPtr<UFortWeaponItemDefinition>, EquippedWeaponItemDefinition)
    DefineUProperty(FVector, AttachmentOffset)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectPickedUp)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectPlaced)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectAttached)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectDropped)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectThrown)
    // The propane tank's Blueprint (BGA_HeldObject_Explosive) turns its water interaction back on here.
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectThrownLanded)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectDestroy)
    // Gone from 13.20 (CL-13777676): the attachment replicates by itself.
    DefineOptionalUProperty(uint32_t, ReplicateAttachToOwningPawn)
    DefineBitfieldUProperty(bDroppedFromWeaponSwap)
    DefineUProperty(EHeldObjectState, HeldObjectState)
    // A TWeakObjectPtr up to 14.10, from 14.20 (CL-14354056) a plain pointer of the same size: read and written only through
    // GetOwningPawn and SetOwningPawn.
    DefineUProperty(TWeakObjectPtr<AFortPlayerPawn>, OwningPawn)
    DefineUProperty(TWeakObjectPtr<AFortPlayerPawn>, PreviousOwningPawn)
    DefineUStructProperty(FHeldObjectMovementReplicatedData, HeldObjectMovementReplicatedData)
    DefineUProperty(TWeakObjectPtr<UFortWorldItem>, GrantedWeaponItem)
    DefineUProperty(TWeakObjectPtr<AFortWeapon>, GrantedWeapon)
    DefineUProperty(UProjectileMovementComponent*, ProjectileMovementComponent)
    DefineOptionalUProperty(EAttachmentRule, PlayerAttachmentScaleRule)
    // From 14.20 (14.60 CL-14786821 +0x228). 16.00 (CL-15685441): BeginPlay finds it on the owner.
    DefineOptionalUProperty(UFortPhysicsObjectComponent*, PhysicsObjectComponent)
    // 16.00 (CL-15685441): the projectile that carries an object that isn't one itself, the Irwin chicken (B_Prj_NugGuide).
    DefineOptionalUProperty(TSubclassOf<AFortProjectileBase>, GuideProjectileClass)
    DefineOptionalUProperty(FVector, GuideAttachLocationOffset)
    DefineOptionalUProperty(FRotator, GuideAttachRotationOffset)
    DefineOptionalUProperty(AFortProjectileBase*, GuideProjectile)
    // 16.10 (CL-15913292) on. The chicken's Blueprint (NPC_Pawn_Irwin_Prey_Nug) is thrown from Started to Stopped: only
    // Stopped gives it its legs and collision back and lets it be picked up again.
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectGuideProjectileStarted)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectGuideProjectileStopped)
    DefineUProperty(FMulticastScriptDelegate, OnHeldObjectEnteredWater)

    void PickupHeldObject(AFortPlayerPawn* PlayerPawn);
    void ThrowHeldObject(const FVector& DetachLocation, const FRotator& ThrowDirection);
    void DropHeldObject();
    // For AFortPlayerController::DropCarriedObject's direct call.
    static void DropHeldObjectCall(UFortHeldObjectComponent* This);
    // The same where only the getter's call before it is left (16.00 on).
    static UFortHeldObjectComponent* GetHeldObjectToDropCall(const AFortPlayerPawn* Pawn);
    void PlaceHeldObject();
    void ThrownObjectStopped(const FHitResult& ImpactResult);
    void OnThrowComplete();
    void GuideProjectileStopped(const FHitResult& ImpactResult);
    void ThrownObjectEnteredWater(AFortWaterBodyActor* WaterBody, UFortWaterInteractionComponent* WaterInteractionComponent, bool bIsFirstBody);
    void HandleGuideProjectileDestroyed(AActor* DestroyedActor);
    void OnWeaponUnequipped();
    void HandleOwnerDestroyed(AActor* DestroyedActor);
    void HandleOwnerAsBuildingActorDestroyed(AActor* DamagedActor, float Damage, AController* InstigatedBy, AActor* DamageCauser, const FVector& HitLocation, UPrimitiveComponent* FHitComponent,
        FName BoneName, const FVector& Momentum);

    bool CanInteract(const AFortPlayerPawn* RequestingPawn) const;
    float GetMaxSpeed() const;
    float GetGravityScale() const;
    bool IsHeld() const { return HeldObjectState == EHeldObjectState::GetHeld(); }

    DECLARE_FUNCTION(execPickupHeldObject);
    DECLARE_FUNCTION(execThrowHeldObject);
    DECLARE_FUNCTION(execDropHeldObject);
    DECLARE_FUNCTION(execPlaceHeldObject);
    DECLARE_FUNCTION(execThrownObjectStopped);
    DECLARE_FUNCTION(execOnThrowComplete);
    DECLARE_FUNCTION(execGuideProjectileStopped);
    DECLARE_FUNCTION(execThrownObjectEnteredWater);
    DECLARE_FUNCTION(execHandleGuideProjectileDestroyed);
    DECLARE_FUNCTION(execOnWeaponUnequipped);
    DECLARE_FUNCTION(execHandleOwnerDestroyed);
    DECLARE_FUNCTION(execHandleOwnerAsBuildingActorDestroyed);

    static void HookNatives();

private:
    // The holder lets go of the object: it leaves the pawn with Velocity. 21.40's DetachFromOwningPawn takes nothing and only
    // takes the object off the pawn; its callers do the rest, which Core has here in one place.
    void DetachFromOwningPawn(const FVector& DetachLocation, const FRotator& DetachRotation, const FVector& Velocity, EHeldObjectState NewState);
    // Core's names, this one and BindOwningPawnWeaponUnequipped: the pawn's granted weapon goes.
    void RemoveGrantedWeapon(AFortPlayerController* Controller);
    void AttachToOwningPawn();
    void ApplyMovementHeldObjectData();
    // Core's names, these two: the guide projectile goes and leaves the object where it is (false without one); and that with
    // OnHeldObjectGuideProjectileStopped.
    bool DestroyGuideProjectile();
    void EndGuideProjectile();
    void BindOwningPawnWeaponUnequipped(bool bBind);
    // LastOwningPawn: a parameter from 14.20, whose body (0x23D05D0) tells that pawn it no longer holds the object.
    void OnRep_OwningPawn(AFortPlayerPawn* LastOwningPawn);
    AFortPlayerPawn* GetOwningPawn() const;
    void SetOwningPawn(AFortPlayerPawn* Pawn);
    AFortPlayerController* GetOwningController() const;
    // Core's name: the holder's bHoldingObject (in every build looked at from 11.31 to 16.00).
    static void SetHoldingObject(AFortPlayerController* Controller, bool bHolding);
};
