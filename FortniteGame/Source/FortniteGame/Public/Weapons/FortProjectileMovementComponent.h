#pragma once

#include "GameFramework/ProjectileMovementComponent.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "ReflectionParams.h"

// Fortnite's projectile movement. Its velocity reaches the clients through ReplicatedVelocityData: SetVelocity (intact;
// 12.21 0x...5F34C630) bumps its RepIncrement, takes the owner's root as UpdatedComponent if it has none and sets
// Velocity, and each client's OnRep_ReplicatedVelocity (0x...5F345010) does the same, so the client flies the projectile
// itself between the owner's ReplicatedMovement updates. Writing Velocity directly moves it on the server only.
class UFortProjectileMovementComponent : public UProjectileMovementComponent
{
    DefineUnrealClass(UFortProjectileMovementComponent, FortniteGame)
    DefineUFunction(SetVelocity)

public:
    // False where the build has no SetVelocity (before its held objects and replicated velocity).
    bool SetVelocity(const FVector& InReplicatedVelocity)
    {
        UFunction* Function = FindStaticFunction_SetVelocity();
        if (!Function)
        {
            return false;
        }
        Reflection::FParams Params(Function);
        return Params.Set(L"InReplicatedVelocity", InReplicatedVelocity) && Params.Call(this);
    }
};
