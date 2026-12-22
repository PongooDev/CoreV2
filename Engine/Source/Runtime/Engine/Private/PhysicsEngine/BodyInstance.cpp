#include "pch.h"
#include "PhysicsEngine/BodySetup.h"
#include "Math/Transform.h"
#include "Misc/CoreMiscDefines.h"
#include "Natives.h"

template <typename ElemType>
static int32_t FindElementIn(const TStructArray<ElemType>& Elems, const FName& ShapeName)
{
    for (int32_t Index = 0; Index < Elems.Num(); ++Index)
    {
        if (Elems[Index].Name == ShapeName)
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

int32_t FKAggregateGeom::FindElementByName(const FName& ShapeName) const
{
    int32_t First = 0;
    int32_t Index = FindElementIn(SphereElems, ShapeName);
    if (Index == INDEX_NONE)
    {
        First += SphereElems.Num();
        Index = FindElementIn(BoxElems, ShapeName);
    }
    if (Index == INDEX_NONE)
    {
        First += BoxElems.Num();
        Index = FindElementIn(SphylElems, ShapeName);
    }
    if (Index == INDEX_NONE)
    {
        First += SphylElems.Num();
        Index = FindElementIn(ConvexElems, ShapeName);
    }
    return Index == INDEX_NONE ? INDEX_NONE : First + Index;
}

void FBodyInstance::InitBody(UBodySetup* Setup, const FTransform& Transform, UPrimitiveComponent* PrimComp, void* InRBScene)
{
    if (!Natives::FBodyInstance_InitBody || !Natives::FInitBodySpawnParams_Construct)
    {
        return;
    }
    // FInitBodySpawnParams: bStaticPhysics, bPhysicsTypeDeterminesSimulation, bDynamicActorScene? and the aggregate.
    alignas(8) uint8_t SpawnParams[0x10] = {};
    Natives::FInitBodySpawnParams_Construct(SpawnParams, PrimComp);
    Natives::FBodyInstance_InitBody(this, Setup, Transform, PrimComp, InRBScene, SpawnParams);
}
