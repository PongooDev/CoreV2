#pragma once

#include "Components/ActorComponent.h"
#include "Containers/EnumAsByte.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Vector.h"
#include "Reflection.h"

namespace EComponentMobility
{
    enum Type
    {
        Static,
        Stationary,
        Movable,
    };
}

class USceneComponent : public UActorComponent
{
    DefineUnrealClass(USceneComponent, Engine)

public:
    DefineUProperty(TEnumAsByte<EComponentMobility::Type>, Mobility)
    DefineUProperty(USceneComponent*, AttachParent)
    DefineUProperty(FVector, RelativeLocation)
    DefineUProperty(FRotator, RelativeRotation)
    DefineUProperty(FVector, RelativeScale3D)
    DefineUFunction(K2_GetComponentLocation)
    DefineUFunction(K2_GetComponentRotation)
    DefineUFunction(GetSocketTransform)
    DefineUFunction(SetMobility)
    DefineUFunction(K2_SetRelativeTransform)
    DefineUFunction(K2_SetWorldTransform)

    // The component's location in world space (K2_GetComponentLocation); the origin where the build has no such function.
    FVector GetComponentLocation() const;
    // Its rotation in world space (K2_GetComponentRotation); none where the build has no such function.
    FRotator GetComponentRotation() const;

    // A socket's or bone's transform in world space (GetSocketTransform); the component's own where it has no such socket.
    FTransform GetSocketTransform(FName InSocketName) const;

    // K2_SetRelativeTransform, without a sweep, as a teleport. False where the build lacks it.
    bool SetRelativeTransform(const FTransform& NewTransform);

    // K2_SetWorldTransform, without a sweep. False where the build lacks it.
    bool SetWorldTransform(const FTransform& NewTransform);

    // Changes the component's mobility (the SetMobility UFunction); a Static root refuses every move once its actor is
    // initialized (CheckStaticMobilityAndWarn). Nothing where the build has no such function.
    void SetMobility(EComponentMobility::Type NewMobility);

    // The component's world space bounds. Not reflected: SceneComponent.h declares it right before RelativeLocation
    // (3.5.1: Bounds +0x140, RelativeLocation +0x15C).
    FBoxSphereBounds& GetBounds()
    {
        return *reinterpret_cast<FBoxSphereBounds*>(reinterpret_cast<uint8_t*>(&GetMember_RelativeLocation()) - sizeof(FBoxSphereBounds));
    }
};
