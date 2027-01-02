#include "pch.h"
#include "Items/FortHeldObjectComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "Weapons/FortProjectileAthena.h"
#include "Weapons/FortProjectileMovementComponent.h"
#include "Weapons/FortWaterInteractionComponent.h"
#include "Weapons/FortWeapon.h"
#include "UObject/Class.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortInventory, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortInventory)

static bool IsOwningPawnWeak()
{
    static const bool bWeak = []
    {
        const UProperty* Property = UFortHeldObjectComponent::StaticClass()->FindPropertyByName(FName(L"OwningPawn", FNAME_Find));
        return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UWeakObjectProperty);
    }();
    return bWeak;
}

AFortPlayerPawn* UFortHeldObjectComponent::GetOwningPawn() const
{
    TWeakObjectPtr<AFortPlayerPawn>& Member = GetMember_OwningPawn();
    return IsOwningPawnWeak() ? Member.Get() : reinterpret_cast<AFortPlayerPawn*&>(Member);
}

void UFortHeldObjectComponent::SetOwningPawn(AFortPlayerPawn* Pawn)
{
    TWeakObjectPtr<AFortPlayerPawn>& Member = GetMember_OwningPawn();
    if (IsOwningPawnWeak())
    {
        Member = TWeakObjectPtr<AFortPlayerPawn>(Pawn);
    }
    else
    {
        reinterpret_cast<AFortPlayerPawn*&>(Member) = Pawn;
    }
}

AFortPlayerController* UFortHeldObjectComponent::GetOwningController() const
{
    AFortPlayerPawn* Pawn = GetOwningPawn();
    return Pawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
}

bool UFortHeldObjectComponent::CanInteract(const AFortPlayerPawn* RequestingPawn) const
{
    Reflection::FParams Params(StaticFunction_CanInteract(), true);
    Params.Set(L"RequestingPawn", const_cast<AFortPlayerPawn*>(RequestingPawn));
    return Params.Call(const_cast<UFortHeldObjectComponent*>(this)) && Params.Take<bool>(L"ReturnValue");
}

// 21.40 0x14AAF1370: a body that still simulates stays where the physics has it, and an actor whose root simulates replicates
// that movement instead of its attachment, so the object fell out of the hand on the server and was never in it on a client.
void UFortPhysicsSimulationLibrary::StopSimulatingPhysicsObject(UFortPhysicsObjectComponent* PhysicsObject)
{
#if WITH_SERVER_CODE
    UPrimitiveComponent* const Simulating = PhysicsObject ? static_cast<UPrimitiveComponent*>(PhysicsObject->SimulatingComponent) : nullptr;
    if (!Simulating)
    {
        return;
    }
    if (Simulating->IsSimulatingPhysics())
    {
        Simulating->SetSimulatePhysics(false);
    }
    Simulating->SetNotifyRigidBodyCollision(false);
#endif
}

// 21.40 0x14AAF10C0, without its collision object type: the presets' profile (FortHeldObjectPhysics) is a physics body.
void UFortPhysicsSimulationLibrary::StartSimulatingPhysicsObject(UFortPhysicsObjectComponent* PhysicsObject)
{
#if WITH_SERVER_CODE
    UPrimitiveComponent* const Simulating = PhysicsObject ? static_cast<UPrimitiveComponent*>(PhysicsObject->SimulatingComponent) : nullptr;
    if (!Simulating)
    {
        return;
    }
    if (!Simulating->IsSimulatingPhysics())
    {
        Simulating->SetSimulatePhysics(true);
    }
    Simulating->SetNotifyRigidBodyCollision(true);
#endif
}

void UFortHeldObjectComponent::SetHoldingObject(AFortPlayerController* Controller, bool bHolding)
{
#if WITH_SERVER_CODE
    // Best guess at the place: only stripped code writes it in any build. Every build with the flag needs it, physics object
    // or not: 12.60's OnRep_HoldingObject (0x239D940) pushes the HeldObjectsInputComponent from it as 14.60's does.
    if (Controller && AFortPlayerController::HasHoldingObject())
    {
        Controller->bHoldingObject = bHolding;
        Controller->ForceNetUpdate();
    }
#endif
}

float UFortHeldObjectComponent::GetMaxSpeed() const
{
    Reflection::FParams Params(StaticFunction_GetMaxSpeed());
    return Params.Call(const_cast<UFortHeldObjectComponent*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float UFortHeldObjectComponent::GetGravityScale() const
{
    Reflection::FParams Params(StaticFunction_GetGravityScale());
    return Params.Call(const_cast<UFortHeldObjectComponent*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

// Intact: with an owning pawn it turns the object's collision off (TurnOffCollisionSettings), without one back on. The
// server doesn't get the call from replication, so each change of OwningPawn makes it.
void UFortHeldObjectComponent::OnRep_OwningPawn(AFortPlayerPawn* LastOwningPawn)
{
    Reflection::FParams Params(StaticFunction_OnRep_OwningPawn());
    if (Params.Has(L"LastOwningPawn"))
    {
        Params.Set(L"LastOwningPawn", LastOwningPawn);
    }
    Params.Call(this);
}

// The server's half of the attach the build keeps in UFortHeldObjectComponent::PostRepNotifies (11.30 0x...92281920, the
// component vtable's slot 60), whose authority branch is this: the object snaps to the holder's mesh at "root" with
// AttachmentOffset as its relative location, and the object and pawn are unhidden and sent at once. Each client's
// PostRepNotifies then moves it to "weapon_r", keeping the replicated relative offset (the hands, over the head for the
// snowball's 20 cm). The pawn's root (Core's first restoration) put the object at the chest: wherever a client didn't move
// it to the hands it showed in the body, and released from there it starts in the air.
// 13.20 (CL-13777676) has neither ReplicateAttachToOwningPawn nor that PostRepNotifies, so no client moves the object: the
// server attaches it to "weapon_r" itself, snapped to the hand's rotation too, as 21.40's AttachToOwningPawn (0x149840EF0) does.
void UFortHeldObjectComponent::AttachToOwningPawn()
{
#if WITH_SERVER_CODE
    AActor* HeldActor = GetOwner();
    AFortPlayerPawn* Pawn = GetOwningPawn();
    if (!HeldActor || !Pawn)
    {
        return;
    }
    HeldActor->FlushNetDormancy();
    UFortPhysicsSimulationLibrary::StopSimulatingPhysicsObject(PhysicsObjectComponent);
    USceneComponent* Mesh = static_cast<ACharacter*>(static_cast<APawn*>(Pawn))->Mesh;
    if (Mesh && AActor::FindStaticFunction_K2_AttachToComponent() && AActor::FindStaticFunction_K2_SetActorRelativeLocation())
    {
        if (Member_ReplicateAttachToOwningPawn.IsAvailable())
        {
            HeldActor->AttachToComponent(Mesh, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, EAttachmentRule::SnapToTarget, FName(L"root"));
        }
        else
        {
            HeldActor->AttachToComponent(Mesh, EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget,
                Member_PlayerAttachmentScaleRule.IsAvailable() ? static_cast<EAttachmentRule>(PlayerAttachmentScaleRule) : EAttachmentRule::SnapToTarget, FName(L"weapon_r"));
        }
        HeldActor->SetActorRelativeLocation(AttachmentOffset);
    }
    else
    {
        HeldActor->SetActorLocationAndRotation(Pawn->GetTransform().GetLocation() + AttachmentOffset, Pawn->GetActorRotation(), false, true);
        HeldActor->AttachToActor(Pawn, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld);
    }
    ReplicateAttachToOwningPawn = ReplicateAttachToOwningPawn + 1;
    HeldActor->SetActorHiddenInGame(false);
    HeldActor->ForceNetUpdate();
    Pawn->ForceNetUpdate();
    // From 16.00 (CL-15685441 +0x1F0), last as in 21.40: a Spire runestone tracks its obelisk and lightens its holder from it.
    if (Member_OnHeldObjectAttached.IsAvailable())
    {
        OnHeldObjectAttached.ProcessMulticastDelegate(nullptr);
    }
#endif
}

// The stripped PickupHeldObject binds OnWeaponUnequipped to the holder's OnWeaponUnEquippedDelegate: 11.30 has no
// AddDynamic of it left anywhere (only BeginPlay's HandleOwnerDestroyed bindings, 0x...9227F650), yet the UFunction and
// bDroppedFromWeaponSwap exist only for it. Without it a weapon swap left the object on the holder (#995). Unbound when
// the object leaves the pawn.
void UFortHeldObjectComponent::BindOwningPawnWeaponUnequipped(bool bBind)
{
#if WITH_SERVER_CODE
    AFortPlayerPawn* Pawn = GetOwningPawn();
    UFunction* Handler = FindStaticFunction_OnWeaponUnequipped();
    if (!Pawn || !Handler || !AFortPawn::HasOnWeaponUnEquippedDelegate())
    {
        return;
    }
    FMulticastScriptDelegate& Unequipped = static_cast<AFortPawn*>(Pawn)->OnWeaponUnEquippedDelegate;
    if (bBind)
    {
        Unequipped.AddUniqueDynamic(this, Handler->GetFName());
    }
    else
    {
        Unequipped.RemoveDynamic(this, Handler->GetFName());
    }
#endif
}

void UFortHeldObjectComponent::PickupHeldObject(AFortPlayerPawn* PlayerPawn)
{
#if WITH_SERVER_CODE
    AActor* HeldActor = GetOwner();
    AFortPlayerController* Controller = PlayerPawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(PlayerPawn->Controller))) : nullptr;
    if (!HeldActor || !Controller || !CanInteract(PlayerPawn))
    {
        return;
    }

    // HandleEquippedWeaponItemDefLoaded's item: BeginPlay started loading it, so it is normally in memory already.
    UFortWeaponItemDefinition* WeaponDefinition = static_cast<TAssetPtr<UFortWeaponItemDefinition>&>(EquippedWeaponItemDefinition).LoadSynchronous();
    if (!WeaponDefinition)
    {
        UE_LOG(LogFortInventory, Warning, TEXT("Held object: %s has no weapon to hand %s"), *HeldActor->GetName(), *Controller->GetName());
        return;
    }

    // The projectile stops moving the object while it rides on the pawn.
    if (UProjectileMovementComponent* Projectile = ProjectileMovementComponent)
    {
        Projectile->Velocity = FVector();
        Projectile->SetUpdatedComponent(nullptr);
    }

    // Picked up again while it still rides on one.
    DestroyGuideProjectile();

    AFortPlayerPawn* const LastOwningPawn = GetOwningPawn();
    PreviousOwningPawn = TWeakObjectPtr<AFortPlayerPawn>(LastOwningPawn);
    SetOwningPawn(PlayerPawn);
    HeldObjectState = EHeldObjectState::GetHeld();
    bDroppedFromWeaponSwap = false;
    SetHoldingObject(Controller, true);

    // GetHeldObjectAttachedToPlayer finds the object among the pawn's attached actors, so the throw and place abilities need
    // it attached.
    AttachToOwningPawn();
    OnRep_OwningPawn(LastOwningPawn);

    UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(Controller, nullptr), WeaponDefinition, 1, false);
    AFortInventory* Inventory = static_cast<AFortInventory*>(Controller->WorldInventory);
    UFortWorldItem* GrantedItem = nullptr;
    if (Inventory)
    {
        TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
        for (int32_t Index = 0; Index < Instances.Num() && !GrantedItem; ++Index)
        {
            if (Instances[Index] && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry).ItemDefinition) == WeaponDefinition)
            {
                GrantedItem = Instances[Index];
            }
        }
    }
    GrantedWeaponItem = TWeakObjectPtr<UFortWorldItem>(GrantedItem);
    AFortWeapon* Weapon = GrantedItem ? PlayerPawn->EquipWeaponDefinition(WeaponDefinition, static_cast<FFortItemEntry&>(GrantedItem->ItemEntry).ItemGuid) : nullptr;
    GrantedWeapon = TWeakObjectPtr<AFortWeapon>(Weapon);
    // After the equip: EquipWeapon broadcasts the unequip of the weapon the holder had before.
    BindOwningPawnWeaponUnequipped(true);

    static_cast<FMulticastScriptDelegate&>(OnHeldObjectPickedUp).ProcessMulticastDelegate(nullptr);
    HeldActor->FlushNetDormancy();
    HeldActor->ForceNetUpdate();
#endif
}

void UFortHeldObjectComponent::RemoveGrantedWeapon(AFortPlayerController* Controller)
{
#if WITH_SERVER_CODE
    UFortWorldItem* Item = GrantedWeaponItem.Get();
    GrantedWeaponItem = TWeakObjectPtr<UFortWorldItem>();
    AFortWeapon* const Weapon = GrantedWeapon.Get();
    GrantedWeapon = TWeakObjectPtr<AFortWeapon>();
    if (!Controller || !Item)
    {
        return;
    }
    // Best guess, in the order of the game's own cleanup of an ability's weapon (UFortGameplayAbility::EndAbility, 7.00
    // 0x9ECFE0): out of CurrentWeaponList, then the item, then a lifespan of 3 s, in which the client swaps to another weapon.
    // Left in the list, the weapon without its item was the first one EquipDefaultWeapon equips (#1295).
    if (AFortPawn* const Pawn = Weapon ? static_cast<AFortPawn*>(Controller->MyFortPawn) : nullptr)
    {
        static_cast<TArray<AFortWeapon*>&>(Pawn->CurrentWeaponList).RemoveSingle(Weapon);
        Weapon->SetLifeSpan(3.0f);
    }
    Controller->RemoveInventoryItem(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemGuid, -1, true, true);
    // Best guess at bDroppedFromWeaponSwap's use: dropped from inside the swap's EquipWeapon, which is already equipping the
    // weapon the player chose, so nothing else is forced into the hands.
    if (!bDroppedFromWeaponSwap)
    {
        Controller->ForceEquipValidWeapon();
    }
#endif
}

// Through SetVelocity where the component has it: it replicates the velocity (ReplicatedVelocityData), so each client flies
// the object itself between the owner's ReplicatedMovement updates. Best guess at the stripped throw's call (21.40's
// ApplyMovementHeldObjectData; 12.21 doesn't replicate HeldObjectMovementReplicatedData). Velocity written alone moved it on
// the server only, and clients saw just the movement snaps at the BuildingActor's NetUpdateFrequency of 1 (12.21 ctor
// 0x...5F1E12EE) (#1072).
static void LaunchProjectile(UProjectileMovementComponent* Projectile, const FVector& Velocity, float GravityScale)
{
    if (GravityScale > 0.0f)
    {
        Projectile->ProjectileGravityScale = GravityScale;
    }
    UFortProjectileMovementComponent* FortProjectile = Cast<UFortProjectileMovementComponent>(Projectile);
    if (!FortProjectile || !FortProjectile->SetVelocity(Velocity))
    {
        Projectile->Velocity = Velocity;
    }
}

// The server's half of 21.40's (0x14983EFF0): an object with a GuideProjectileClass rides on a projectile of that class, any
// other flies with its own ProjectileMovementComponent under the held object's gravity (GetGravityZ divides it back out).
void UFortHeldObjectComponent::ApplyMovementHeldObjectData()
{
#if WITH_SERVER_CODE
    AActor* const HeldActor = GetOwner();
    const FHeldObjectMovementReplicatedData& Movement = HeldObjectMovementReplicatedData;
    const FVector Velocity = Movement.MovementVelocity;
    UClass* const GuideClass = Member_GuideProjectileClass.IsAvailable() && Member_GuideProjectile.IsAvailable() ? static_cast<TSubclassOf<AFortProjectileBase>>(GuideProjectileClass).Get() : nullptr;
    UWorld* const World = GuideClass && !static_cast<AFortProjectileBase*>(GuideProjectile) ? HeldActor->GetWorld() : nullptr;
    if (World)
    {
        FActorSpawnParameters SpawnParameters;
        SpawnParameters.Owner = HeldActor;
        SpawnParameters.Instigator = GetOwningPawn();
        FTransform Transform;
        Transform.Rotation = static_cast<FRotator>(Movement.DetachRotation).Quaternion();
        Transform.SetLocation(Movement.DetachLocation);
        AFortProjectileBase* const Guide = Cast<AFortProjectileBase>(World->SpawnActor(GuideClass, &Transform, SpawnParameters));
        UProjectileMovementComponent* const GuideMovement = Guide ? static_cast<UProjectileMovementComponent*>(Guide->ProjectileMovementComponent) : nullptr;
        GuideProjectile = Guide;
        if (GuideMovement)
        {
            HeldActor->AttachToActor(Guide, EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, Member_PlayerAttachmentScaleRule.IsAvailable() ? static_cast<EAttachmentRule>(PlayerAttachmentScaleRule) : EAttachmentRule::KeepWorld);
            HeldActor->SetActorRelativeLocation(GuideAttachLocationOffset);
            HeldActor->SetActorRelativeRotation(GuideAttachRotationOffset);
            HeldActor->SetActorHiddenInGame(false);
            LaunchProjectile(GuideMovement, Velocity, GetGravityScale());
            if (UFunction* const Destroyed = FindStaticFunction_HandleGuideProjectileDestroyed(); Destroyed && AActor::HasOnDestroyed())
            {
                Guide->OnDestroyed.AddUniqueDynamic(this, Destroyed->GetFName());
            }
            if (Member_OnHeldObjectGuideProjectileStarted.IsAvailable())
            {
                static_cast<FMulticastScriptDelegate&>(OnHeldObjectGuideProjectileStarted).ProcessMulticastDelegate(nullptr);
            }
            // 16.00 has no GuideProjectileStopped yet.
            if (UFunction* const Stopped = FindStaticFunction_GuideProjectileStopped() ? FindStaticFunction_GuideProjectileStopped() : FindStaticFunction_ThrownObjectStopped())
            {
                static_cast<FMulticastScriptDelegate&>(GuideMovement->OnProjectileStop).AddUniqueDynamic(this, Stopped->GetFName());
            }
            UFortWaterInteractionComponent* const Water = Guide->WaterInteractionComponent;
            if (UFunction* const EnteredWater = FindStaticFunction_ThrownObjectEnteredWater(); EnteredWater && Water && UFortWaterInteractionComponent::HasOnEnterWaterEvent())
            {
                // 21.40 overlaps the detach location with the guide's collision before it spawns one; in water the object stays
                // there, started and stopped at once.
                if (Water->IsInWater())
                {
                    EndGuideProjectile();
                    return;
                }
                static_cast<FMulticastScriptDelegate&>(Water->OnEnterWaterEvent).AddUniqueDynamic(this, EnteredWater->GetFName());
            }
            return;
        }
        UE_LOG(LogFortInventory, Warning, TEXT("Held object: failed to spawn the guide projectile of %s"), *HeldActor->GetName());
    }
    if (UFortPhysicsObjectComponent* const PhysicsObject = PhysicsObjectComponent)
    {
        UFortPhysicsSimulationLibrary::StartSimulatingPhysicsObject(PhysicsObject);
        if (UPrimitiveComponent* const Simulating = PhysicsObject->SimulatingComponent)
        {
            Simulating->SetPhysicsLinearVelocity(Velocity);
        }
        return;
    }
    if (UProjectileMovementComponent* Projectile = ProjectileMovementComponent)
    {
        Projectile->SetUpdatedComponent(HeldActor->GetRootComponent());
        LaunchProjectile(Projectile, Velocity, GetGravityScale());
    }
#endif
}

bool UFortHeldObjectComponent::DestroyGuideProjectile()
{
#if WITH_SERVER_CODE
    AFortProjectileBase* const Guide = Member_GuideProjectile.IsAvailable() ? static_cast<AFortProjectileBase*>(GuideProjectile) : nullptr;
    if (!Guide)
    {
        return false;
    }
    GuideProjectile = nullptr;
    if (AActor* const HeldActor = GetOwner())
    {
        HeldActor->DetachFromActor(EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld);
        HeldActor->ForceNetUpdate();
    }
    Guide->K2_DestroyActor();
    return true;
#else
    return false;
#endif
}

void UFortHeldObjectComponent::EndGuideProjectile()
{
#if WITH_SERVER_CODE
    if (DestroyGuideProjectile() && Member_OnHeldObjectGuideProjectileStopped.IsAvailable())
    {
        static_cast<FMulticastScriptDelegate&>(OnHeldObjectGuideProjectileStopped).ProcessMulticastDelegate(nullptr);
    }
#endif
}

// Best guess at the stripped body (16.10 on; 21.40's 0x149852FD0 is empty too). From 16.10 the chicken's Blueprint no longer
// ends its guide itself (16.00's KillGuideProjectile, B_Prj_NugGuide's PrimeToKillOnStop are gone) and waits for
// OnHeldObjectGuideProjectileStopped after a throw, a drop and a placement alike.
void UFortHeldObjectComponent::GuideProjectileStopped(const FHitResult& ImpactResult)
{
    EndGuideProjectile();
}

// Best guess at the stripped body, from what 21.40 does with an object let go of in water (ApplyMovementHeldObjectData).
void UFortHeldObjectComponent::ThrownObjectEnteredWater(AFortWaterBodyActor* WaterBody, UFortWaterInteractionComponent* WaterInteractionComponent, bool bIsFirstBody)
{
#if WITH_SERVER_CODE
    if (Member_OnHeldObjectEnteredWater.IsAvailable())
    {
        static_cast<FMulticastScriptDelegate&>(OnHeldObjectEnteredWater).ProcessMulticastDelegate(nullptr);
    }
    EndGuideProjectile();
#endif
}

// Best guess at the stripped body: the object leaves the guide where it is. A dropped or placed chicken's guide destroys itself
// once it stops on 16.00 (B_Prj_NugGuide's PrimeToKillOnStop, from the chicken's KillGuideProjectile).
void UFortHeldObjectComponent::HandleGuideProjectileDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    if (!DestroyedActor || static_cast<AFortProjectileBase*>(GuideProjectile) != DestroyedActor)
    {
        return;
    }
    EndGuideProjectile();
#endif
}

void UFortHeldObjectComponent::DetachFromOwningPawn(const FVector& DetachLocation, const FRotator& DetachRotation, const FVector& Velocity, EHeldObjectState NewState)
{
#if WITH_SERVER_CODE
    AActor* HeldActor = GetOwner();
    if (!HeldActor)
    {
        return;
    }
    HeldActor->DetachFromActor(EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld);
    HeldActor->SetActorLocationAndRotation(DetachLocation, DetachRotation, false, true);

    FHeldObjectMovementReplicatedData& Movement = HeldObjectMovementReplicatedData;
    Movement.RepIncrement = static_cast<uint8_t>(Movement.RepIncrement + 1);
    Movement.DetachLocation = DetachLocation;
    Movement.DetachRotation = DetachRotation;
    Movement.MovementVelocity = Velocity;
    ApplyMovementHeldObjectData();

    BindOwningPawnWeaponUnequipped(false);
    SetHoldingObject(GetOwningController(), false);
    HeldObjectState = NewState;
    AFortPlayerPawn* const LastOwningPawn = GetOwningPawn();
    PreviousOwningPawn = TWeakObjectPtr<AFortPlayerPawn>(LastOwningPawn);
    SetOwningPawn(nullptr);
    OnRep_OwningPawn(LastOwningPawn);
    HeldActor->FlushNetDormancy();
    HeldActor->ForceNetUpdate();
#endif
}

void UFortHeldObjectComponent::ThrowHeldObject(const FVector& DetachLocation, const FRotator& ThrowDirection)
{
#if WITH_SERVER_CODE
    if (!IsHeld())
    {
        return;
    }
    // GetInstigator answers PreviousOwningPawn from here on, so the thrower is who the hit is from. The weapon stays until
    // the throw ability's OnThrowComplete, or the ability would end under its own montage.
    // The projectile clamps to its own MaxSpeed; HeldObjectThrownData's (Default.Snowball.MaxSpeed) is the throw's.
    const float Speed = GetMaxSpeed();
    if (UProjectileMovementComponent* Projectile = ProjectileMovementComponent; Projectile && Speed > 0.0f)
    {
        Projectile->MaxSpeed = Speed;
    }
    // Best guess at the stripped throw's bind: nothing the build keeps binds ThrownObjectStopped, whose parameter is
    // OnProjectileStop's.
    if (UProjectileMovementComponent* Projectile = ProjectileMovementComponent; Projectile && FindStaticFunction_ThrownObjectStopped() && Member_OnHeldObjectThrownLanded.IsAvailable())
    {
        FMulticastScriptDelegate& StopDelegate = Projectile->OnProjectileStop;
        StopDelegate.AddUniqueDynamic(this, FindStaticFunction_ThrownObjectStopped()->GetFName());
    }
    DetachFromOwningPawn(DetachLocation, ThrowDirection, ThrowDirection.Vector() * Speed, EHeldObjectState::GetThrown());
    static_cast<FMulticastScriptDelegate&>(OnHeldObjectThrown).ProcessMulticastDelegate(nullptr);
#endif
}

void UFortHeldObjectComponent::ThrownObjectStopped(const FHitResult& ImpactResult)
{
#if WITH_SERVER_CODE
    // The bind outlives the throw: a dropped or placed object that comes to rest hasn't landed from one.
    if (HeldObjectState == EHeldObjectState::GetThrown() && Member_OnHeldObjectThrownLanded.IsAvailable())
    {
        static_cast<FMulticastScriptDelegate&>(OnHeldObjectThrownLanded).ProcessMulticastDelegate(nullptr);
        // Best guess: nothing else ends a thrown object's guide (the chicken's Blueprint does it for a drop and a place only).
        DestroyGuideProjectile();
    }
#endif
}

void UFortHeldObjectComponent::OnThrowComplete()
{
#if WITH_SERVER_CODE
    // After the throw the object has no owner, so the thrower is PreviousOwningPawn.
    if (IsHeld() || !GrantedWeaponItem.Get())
    {
        return;
    }
    AFortPlayerPawn* Thrower = PreviousOwningPawn.Get();
    RemoveGrantedWeapon(Thrower ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Thrower->Controller))) : nullptr);
#endif
}

void UFortHeldObjectComponent::DropHeldObject()
{
#if WITH_SERVER_CODE
    AActor* HeldActor = GetOwner();
    if (!IsHeld() || !HeldActor)
    {
        return;
    }
    // Detached first: taking the weapon ends GA_HeldObject_Component_Passive, whose cancelled end calls DropHeldObject again.
    AFortPlayerController* Controller = GetOwningController();
    const FTransform Transform = HeldActor->GetTransform();
    DetachFromOwningPawn(Transform.GetLocation(), HeldActor->GetActorRotation(), FVector(), EHeldObjectState::GetDropped());
    RemoveGrantedWeapon(Controller);
    static_cast<FMulticastScriptDelegate&>(OnHeldObjectDropped).ProcessMulticastDelegate(nullptr);
#endif
}

void UFortHeldObjectComponent::DropHeldObjectCall(UFortHeldObjectComponent* This)
{
    This->DropHeldObject();
}

UFortHeldObjectComponent* UFortHeldObjectComponent::GetHeldObjectToDropCall(const AFortPlayerPawn* Pawn)
{
    Reflection::FParams Params(UFortKismetLibrary::StaticFunction_GetHeldObjectComponentAttachedToPlayer());
    Params.Set(L"FortPawn", const_cast<AFortPlayerPawn*>(Pawn));
    UFortHeldObjectComponent* const Component = Params.Call(UFortKismetLibrary::StaticClass()->GetDefaultObject()) ? Params.Take<UFortHeldObjectComponent*>(L"ReturnValue") : nullptr;
    if (Component)
    {
        Component->DropHeldObject();
    }
    return Component;
}

void UFortHeldObjectComponent::PlaceHeldObject()
{
#if WITH_SERVER_CODE
    // Best guess: 21.40's PlaceHeldObject traces for a spot first (PerformPlacementTrace, ValidateDetachLocation), which this
    // build doesn't have; the object is set down where it is carried and settles under gravity.
    AActor* HeldActor = GetOwner();
    if (!IsHeld() || !HeldActor)
    {
        return;
    }
    // Detached first: taking the weapon ends GA_HeldObject_Component_Passive, whose cancelled end calls DropHeldObject again.
    AFortPlayerController* Controller = GetOwningController();
    const FTransform Transform = HeldActor->GetTransform();
    DetachFromOwningPawn(Transform.GetLocation(), HeldActor->GetActorRotation(), FVector(), EHeldObjectState::GetPlaced());
    RemoveGrantedWeapon(Controller);
    static_cast<FMulticastScriptDelegate&>(OnHeldObjectPlaced).ProcessMulticastDelegate(nullptr);
#endif
}

void UFortHeldObjectComponent::OnWeaponUnequipped()
{
#if WITH_SERVER_CODE
    if (IsHeld())
    {
        bDroppedFromWeaponSwap = true;
        DropHeldObject();
    }
#endif
}

void UFortHeldObjectComponent::HandleOwnerDestroyed(AActor* DestroyedActor)
{
#if WITH_SERVER_CODE
    // The held object went: its holder loses the weapon it gave.
    if (IsHeld())
    {
        AFortPlayerController* Controller = GetOwningController();
        BindOwningPawnWeaponUnequipped(false);
        SetHoldingObject(Controller, false);
        SetOwningPawn(nullptr);
        HeldObjectState = EHeldObjectState::GetUnheld();
        RemoveGrantedWeapon(Controller);
    }
    DestroyGuideProjectile();
    static_cast<FMulticastScriptDelegate&>(OnHeldObjectDestroy).ProcessMulticastDelegate(nullptr);
#endif
}

void UFortHeldObjectComponent::HandleOwnerAsBuildingActorDestroyed(AActor* DamagedActor, float Damage, AController* InstigatedBy, AActor* DamageCauser, const FVector& HitLocation,
    UPrimitiveComponent* FHitComponent, FName BoneName, const FVector& Momentum)
{
    HandleOwnerDestroyed(DamagedActor);
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execPickupHeldObject)
{
    P_GET_OBJECT(AFortPlayerPawn, Z_Param_PlayerPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->PickupHeldObject(Z_Param_PlayerPawn);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execThrowHeldObject)
{
    P_GET_STRUCT(FVector, Z_Param_DetachLocation);
    P_GET_STRUCT(FRotator, Z_Param_ThrowDirection);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->ThrowHeldObject(Z_Param_DetachLocation, Z_Param_ThrowDirection);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execDropHeldObject)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->DropHeldObject();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execPlaceHeldObject)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->PlaceHeldObject();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execOnThrowComplete)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->OnThrowComplete();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execOnWeaponUnequipped)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->OnWeaponUnequipped();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execThrownObjectStopped)
{
    // Only the projectile's delegate calls it (not BlueprintCallable): no bytecode to step, the one parameter is the frame's
    // first bytes. FHitResult's size differs by build.
    const FHitResult& Z_Param_Out_ImpactResult = *reinterpret_cast<const FHitResult*>(P_STACK.Locals);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->ThrownObjectStopped(Z_Param_Out_ImpactResult);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execGuideProjectileStopped)
{
    // As execThrownObjectStopped.
    const FHitResult& Z_Param_Out_ImpactResult = *reinterpret_cast<const FHitResult*>(P_STACK.Locals);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->GuideProjectileStopped(Z_Param_Out_ImpactResult);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execThrownObjectEnteredWater)
{
    P_GET_OBJECT(AFortWaterBodyActor, Z_Param_WaterBody);
    P_GET_OBJECT(UFortWaterInteractionComponent, Z_Param_WaterInteractionComponent);
    P_GET_UBOOL(Z_Param_bIsFirstBody);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->ThrownObjectEnteredWater(Z_Param_WaterBody, Z_Param_WaterInteractionComponent, Z_Param_bIsFirstBody);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execHandleGuideProjectileDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->HandleGuideProjectileDestroyed(Z_Param_DestroyedActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execHandleOwnerDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->HandleOwnerDestroyed(Z_Param_DestroyedActor);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortHeldObjectComponent::execHandleOwnerAsBuildingActorDestroyed)
{
    P_GET_OBJECT(AActor, Z_Param_DamagedActor);
    P_GET_PROPERTY(UFloatProperty, Z_Param_Damage);
    P_GET_OBJECT(AController, Z_Param_InstigatedBy);
    P_GET_OBJECT(AActor, Z_Param_DamageCauser);
    P_GET_STRUCT(FVector, Z_Param_HitLocation);
    P_GET_OBJECT(UPrimitiveComponent, Z_Param_FHitComponent);
    P_GET_PROPERTY(UNameProperty, Z_Param_BoneName);
    P_GET_STRUCT(FVector, Z_Param_Momentum);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortHeldObjectComponent*>(Context)->HandleOwnerAsBuildingActorDestroyed(Z_Param_DamagedActor, Z_Param_Damage, Z_Param_InstigatedBy, Z_Param_DamageCauser, Z_Param_HitLocation,
        Z_Param_FHitComponent, Z_Param_BoneName, Z_Param_Momentum);
    P_NATIVE_END;
}

void UFortHeldObjectComponent::HookNatives()
{
#if WITH_SERVER_CODE
    // 11.20 (CL-10297577) adds the class in an earlier shape (no HeldObjectState, OnRep_OwningPawn or OnThrowComplete;
    // OnRep_HeldObjectThrownReplicatedData) that this restoration doesn't cover; 11.30 (CL-10708866) has the shape
    // above and the first content using it (the Sneaky Snowman's snowball).
    if (!StaticClass() || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    struct FRestore
    {
        UFunction* Function;
        FNativeFuncPtr Native;
    };
    const FRestore Restores[] = {
        { FindStaticFunction_PickupHeldObject(), &execPickupHeldObject },
        { FindStaticFunction_ThrowHeldObject(), &execThrowHeldObject },
        { FindStaticFunction_DropHeldObject(), &execDropHeldObject },
        { FindStaticFunction_PlaceHeldObject(), &execPlaceHeldObject },
        { FindStaticFunction_OnThrowComplete(), &execOnThrowComplete },
        { FindStaticFunction_OnWeaponUnequipped(), &execOnWeaponUnequipped },
        { FindStaticFunction_GuideProjectileStopped(), &execGuideProjectileStopped },
        { FindStaticFunction_ThrownObjectEnteredWater(), &execThrownObjectEnteredWater },
        { FindStaticFunction_HandleGuideProjectileDestroyed(), &execHandleGuideProjectileDestroyed },
        { FindStaticFunction_HandleOwnerDestroyed(), &execHandleOwnerDestroyed },
        { FindStaticFunction_HandleOwnerAsBuildingActorDestroyed(), &execHandleOwnerAsBuildingActorDestroyed },
        { FindStaticFunction_ThrownObjectStopped(), &execThrownObjectStopped },
    };
    if (!FindStaticFunction_CanInteract() || !FindStaticFunction_OnRep_OwningPawn() || !FindStaticFunction_GetMaxSpeed() || !FindStaticFunction_GetGravityScale()
        || !Member_EquippedWeaponItemDefinition.IsAvailable() || !Member_OwningPawn.IsAvailable() || !Member_PreviousOwningPawn.IsAvailable() || !Member_HeldObjectState.IsAvailable()
        || !Member_GrantedWeaponItem.IsAvailable() || !Member_GrantedWeapon.IsAvailable() || !Member_ProjectileMovementComponent.IsAvailable() || !FHeldObjectMovementReplicatedData::StaticStruct())
    {
        UE_LOG(LogFortInventory, Log, TEXT("Finder: UFortHeldObjectComponent has the pre-11.30 shape (no HeldObjectState or OnRep_OwningPawn); left as it is"));
        return;
    }
    int32_t Restored = 0;
    for (const FRestore& Restore : Restores)
    {
        // Each one's exec steps its parameters and ends in the build's empty function; a build with the body keeps it.
        if (Restore.Function && Finder::ExecRunsStub(Restore.Function))
        {
            Restore.Function->SetNativeFunc(Restore.Native);
            ++Restored;
        }
    }
    UE_LOG(LogFortInventory, Log, TEXT("Finder: UFortHeldObjectComponent's held object natives: %d of %d stripped, restored (natives)"), Restored, static_cast<int32_t>(std::size(Restores)));
    // AFortPlayerController::DropCarriedObject (a knock, a zipline, the drop RPC) calls DropHeldObject directly, not
    // through its UFunction.
    if (uint8_t* const Call = Restored > 0 ? Finder::DropCarriedObjectDropHeldObjectCall() : nullptr)
    {
        Hooks::RedirectCall(L"AFortPlayerController::DropCarriedObject -> UFortHeldObjectComponent::DropHeldObject", Call, reinterpret_cast<void*>(&UFortHeldObjectComponent::DropHeldObjectCall));
    }
    else if (uint8_t* const Getter = Restored > 0 && UFortKismetLibrary::FindStaticFunction_GetHeldObjectComponentAttachedToPlayer() ? Finder::DropCarriedObjectGetHeldObjectCall() : nullptr)
    {
        Hooks::RedirectCall(L"AFortPlayerController::DropCarriedObject -> GetHeldObjectComponentAttachedToPlayer, DropHeldObject", Getter, reinterpret_cast<void*>(&UFortHeldObjectComponent::GetHeldObjectToDropCall));
    }
#endif
}
