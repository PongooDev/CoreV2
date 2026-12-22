#pragma once

#include "Containers/Array.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"

class UPrimitiveComponent;
struct FTransform;

// One collision shape of a body setup. It has a vtable, so it is only made through its script struct.
struct FKShapeElem
{
    DefineUnrealStruct(FKShapeElem, Engine)

public:
    DefineUProperty(FName, Name)
};

struct FKSphereElem : FKShapeElem
{
    DefineUnrealStruct(FKSphereElem, Engine)
};

struct FKSphylElem : FKShapeElem
{
    DefineUnrealStruct(FKSphylElem, Engine)
};

struct FKBoxElem : FKShapeElem
{
    DefineUnrealStruct(FKBoxElem, Engine)

public:
    DefineUProperty(FVector, Center)
    DefineUProperty(FRotator, Rotation)
    DefineUProperty(float, X)
    DefineUProperty(float, Y)
    DefineUProperty(float, Z)
};

struct FKConvexElem : FKShapeElem
{
    DefineUnrealStruct(FKConvexElem, Engine)
};

// A body setup's simple collision shapes.
struct FKAggregateGeom
{
    DefineUnrealStruct(FKAggregateGeom, Engine)

public:
    DefineUStructArrayProperty(FKSphereElem, SphereElems)
    DefineUStructArrayProperty(FKBoxElem, BoxElems)
    DefineUStructArrayProperty(FKSphylElem, SphylElems)
    DefineUStructArrayProperty(FKConvexElem, ConvexElems)

    // The number of a shape by its name, counted as FKAggregateGeom::GetElement does (13.00 0x49EA6A0: spheres, boxes,
    // sphyls, convexes): what FBodyInstance::SetShapeCollisionEnabled takes. INDEX_NONE when there is none.
    int32_t FindElementByName(const FName& ShapeName) const;
};

// The physics state of one rigid body (UPrimitiveComponent::BodyInstance and the like).
struct FBodyInstance
{
    DefineUnrealStruct(FBodyInstance, Engine)

public:
    // FBodyInstance::InitBody: creates the body's physics actor at Transform from Setup's shapes. A null InRBScene keeps
    // it out of every physics scene, for overlap tests only (AFortPoiVolume::PostInitializeComponents does so). Null
    // when the build has no caller Core finds it through.
    void InitBody(class UBodySetup* Setup, const FTransform& Transform, UPrimitiveComponent* PrimComp, void* InRBScene);
};

// The collision shapes a component's body is made from.
class UBodySetup : public UObject
{
    DefineUnrealClass(UBodySetup, Engine)

public:
    DefineUStructProperty(FKAggregateGeom, AggGeom)
};

// A skeletal mesh's bodies, one USkeletalBodySetup each.
class UPhysicsAsset : public UObject
{
    DefineUnrealClass(UPhysicsAsset, Engine)

public:
    DefineUProperty(TArray<UBodySetup*>, SkeletalBodySetups)
};
