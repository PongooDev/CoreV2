#include "pch.h"
#include "Components/PrimitiveComponent.h"
#include "Misc/CoreMiscDefines.h"
#include "ReflectionParams.h"

int32_t UPrimitiveComponent::GetNumMaterials() const
{
    Reflection::FParams Params(StaticFunction_GetNumMaterials());
    return Params.Call(const_cast<UPrimitiveComponent*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

UMaterialInterface* UPrimitiveComponent::GetMaterial(int32_t ElementIndex) const
{
    Reflection::FParams Params(StaticFunction_GetMaterial());
    Params.Set(L"ElementIndex", ElementIndex);
    return Params.Call(const_cast<UPrimitiveComponent*>(this)) ? Params.Take<UMaterialInterface*>(L"ReturnValue") : nullptr;
}

void UPrimitiveComponent::SetMaterial(int32_t ElementIndex, UMaterialInterface* Material)
{
    Reflection::FParams Params(StaticFunction_SetMaterial());
    Params.Set(L"ElementIndex", ElementIndex);
    Params.Set(L"Material", Material);
    Params.Call(this);
}

FVector UPrimitiveComponent::GetPhysicsLinearVelocity(FName BoneName) const
{
    Reflection::FParams Params(StaticFunction_GetPhysicsLinearVelocity());
    Params.Set(L"BoneName", BoneName);
    return Params.Call(const_cast<UPrimitiveComponent*>(this)) ? Params.Take<FVector>(L"ReturnValue") : FVector();
}

bool UPrimitiveComponent::IsOverlappingActor(const AActor* Other) const
{
    Reflection::FParams Params(StaticFunction_IsOverlappingActor());
    Params.Set(L"Other", const_cast<AActor*>(Other));
    return Params.Call(const_cast<UPrimitiveComponent*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void UPrimitiveComponent::SetCollisionEnabled(uint8_t NewType)
{
    Reflection::FParams Params(StaticFunction_SetCollisionEnabled());
    Params.Set(L"NewType", NewType);
    Params.Call(this);
}

void UPrimitiveComponent::SetSimulatePhysics(bool bSimulate)
{
    Reflection::FParams Params(StaticFunction_SetSimulatePhysics());
    Params.Set(L"bSimulate", bSimulate);
    Params.Call(this);
}

void UPrimitiveComponent::SetNotifyRigidBodyCollision(bool bNewNotifyRigidBodyCollision)
{
    Reflection::FParams Params(StaticFunction_SetNotifyRigidBodyCollision());
    Params.Set(L"bNewNotifyRigidBodyCollision", bNewNotifyRigidBodyCollision);
    Params.Call(this);
}

void UPrimitiveComponent::SetPhysicsLinearVelocity(const FVector& NewVel, bool bAddToCurrent, FName BoneName)
{
    Reflection::FParams Params(StaticFunction_SetPhysicsLinearVelocity());
    Params.Set(L"NewVel", NewVel);
    Params.Set(L"bAddToCurrent", bAddToCurrent);
    Params.Set(L"BoneName", BoneName);
    Params.Call(this);
}

void UPrimitiveComponent::SetPhysicsAngularVelocityInRadians(const FVector& NewAngVel, bool bAddToCurrent, FName BoneName)
{
    Reflection::FParams Params(StaticFunction_SetPhysicsAngularVelocityInRadians());
    Params.Set(L"NewAngVel", NewAngVel);
    Params.Set(L"bAddToCurrent", bAddToCurrent);
    Params.Set(L"BoneName", BoneName);
    Params.Call(this);
}

uint8_t UPrimitiveComponent::GetCollisionEnabled() const
{
    Reflection::FParams Params(StaticFunction_GetCollisionEnabled());
    return Params.Call(const_cast<UPrimitiveComponent*>(this)) ? Params.Take<uint8_t>(L"ReturnValue") : 0;
}

FName UPrimitiveComponent::GetCollisionProfileName() const
{
    Reflection::FParams Params(FindStaticFunction_GetCollisionProfileName(), true);
    return FindStaticFunction_GetCollisionProfileName() && Params.Call(const_cast<UPrimitiveComponent*>(this)) ? Params.Take<FName>(L"ReturnValue") : FName();
}

uint8_t UPrimitiveComponent::GetCollisionResponseToChannel(uint8_t Channel) const
{
    Reflection::FParams Params(StaticFunction_GetCollisionResponseToChannel());
    Params.Set(L"Channel", Channel);
    return Params.Call(const_cast<UPrimitiveComponent*>(this)) ? Params.Take<uint8_t>(L"ReturnValue") : 0;
}

bool UStaticMeshComponent::GetLocalBounds(FVector& Min, FVector& Max) const
{
    // Without a mesh the function leaves both zero.
    Reflection::FParams Params(StaticFunction_GetLocalBounds());
    if (!Params.Call(const_cast<UStaticMeshComponent*>(this)))
    {
        return false;
    }
    Min = Params.Take<FVector>(L"Min");
    Max = Params.Take<FVector>(L"Max");
    return Max.X > Min.X || Max.Y > Min.Y || Max.Z > Min.Z;
}

int32_t USkinnedMeshComponent::GetBoneIndex(FName BoneName) const
{
    Reflection::FParams Params(StaticFunction_GetBoneIndex());
    Params.Set(L"BoneName", BoneName);
    return Params.Call(const_cast<USkinnedMeshComponent*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : INDEX_NONE;
}

UPhysicsAsset* USkinnedMeshComponent::GetPhysicsAsset() const
{
    return PhysicsAssetOverride ? PhysicsAssetOverride : SkeletalMesh ? SkeletalMesh->PhysicsAsset : nullptr;
}
