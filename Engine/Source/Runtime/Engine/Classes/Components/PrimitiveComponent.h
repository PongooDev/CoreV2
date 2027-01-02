#pragma once

#include "Components/SceneComponent.h"
#include "Reflection.h"
#include "UObject/SparseDelegate.h"

class AActor;
class UMaterialInterface;

class UPrimitiveComponent : public USceneComponent
{
    DefineUnrealClass(UPrimitiveComponent, Engine)

public:
    DefineUFunction(GetNumMaterials)
    DefineUFunction(GetMaterial)
    DefineUFunction(SetMaterial)
    DefineUFunction(SetPhysicsLinearVelocity)
    DefineUFunction(SetSimulatePhysics)
    DefineUFunction(SetNotifyRigidBodyCollision)
    DefineUFunction(SetPhysicsAngularVelocityInRadians)
    DefineUFunction(GetCollisionEnabled)
    DefineUFunction(SetCollisionEnabled)
    DefineUFunction(GetCollisionResponseToChannel)
    DefineUFunction(GetCollisionProfileName)
    DefineUFunction(GetPhysicsLinearVelocity)
    DefineUFunction(IsOverlappingActor)
    // FComponentHitSignature: HitComponent, OtherActor, OtherComp, NormalImpulse, Hit.
    DefineDynamicMulticastDelegateUProperty(OnComponentHit)
    // FComponentBeginOverlapSignature: OverlappedComponent, OtherActor, OtherComp, OtherBodyIndex, bFromSweep, SweepResult.
    DefineDynamicMulticastDelegateUProperty(OnComponentBeginOverlap)

    int32_t GetNumMaterials() const;
    UMaterialInterface* GetMaterial(int32_t ElementIndex) const;
    void SetMaterial(int32_t ElementIndex, UMaterialInterface* Material);
    void SetSimulatePhysics(bool bSimulate);
    void SetNotifyRigidBodyCollision(bool bNewNotifyRigidBodyCollision);
    void SetPhysicsLinearVelocity(const FVector& NewVel, bool bAddToCurrent = false, FName BoneName = FName());
    void SetPhysicsAngularVelocityInRadians(const FVector& NewAngVel, bool bAddToCurrent = false, FName BoneName = FName());
    // ECollisionEnabled::Type (0 NoCollision). Callers gate on FindStaticFunction_GetCollisionEnabled.
    uint8_t GetCollisionEnabled() const;
    void SetCollisionEnabled(uint8_t NewType);
    // ECollisionResponse (0 ignore, 1 overlap, 2 block) to an ECollisionChannel (2 Pawn). Callers gate on
    // FindStaticFunction_GetCollisionResponseToChannel.
    uint8_t GetCollisionResponseToChannel(uint8_t Channel) const;
    // None where the build has no such function.
    FName GetCollisionProfileName() const;
    FVector GetPhysicsLinearVelocity(FName BoneName = FName()) const;
    bool IsOverlappingActor(const AActor* Other) const;
};

class UPhysicsAsset;

class USkeletalMesh : public UObject
{
    DefineUnrealClass(USkeletalMesh, Engine)

public:
    DefineUProperty(UPhysicsAsset*, PhysicsAsset)
};

class UStaticMesh;

class UMeshComponent : public UPrimitiveComponent
{
    DefineUnrealClass(UMeshComponent, Engine)
};

class USkinnedMeshComponent : public UMeshComponent
{
    DefineUnrealClass(USkinnedMeshComponent, Engine)

public:
    DefineUFunction(GetBoneIndex)
    DefineUProperty(USkeletalMesh*, SkeletalMesh)
    DefineUProperty(UPhysicsAsset*, PhysicsAssetOverride)

    // INDEX_NONE when the mesh has no such bone.
    int32_t GetBoneIndex(FName BoneName) const;
    // The override, or the mesh's own (USkeletalMeshComponent::GetPhysicsAsset).
    UPhysicsAsset* GetPhysicsAsset() const;
};

class UStaticMeshComponent : public UMeshComponent
{
    DefineUnrealClass(UStaticMeshComponent, Engine)

public:
    DefineUFunction(GetLocalBounds)
    DefineUProperty(UStaticMesh*, StaticMesh)

    // The mesh's box in the component's own space. False if there is no mesh or no GetLocalBounds.
    bool GetLocalBounds(FVector& Min, FVector& Max) const;
};
