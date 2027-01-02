#include "pch.h"
#include "ReflectionParams.h"
#include "GameFramework/Actor.h"
#include "Engine/DemoNetDriver.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "Templates/Casts.h"

ULevel* AActor::GetLevel() const
{
    return Cast<ULevel>(GetOuter());
}

UWorld* AActor::GetWorld() const
{
    if (!HasAnyFlags(RF_ClassDefaultObject) && !GetOuter()->HasAnyFlags(RF_BeginDestroyed) && !GetOuter()->IsUnreachable())
    {
        if (ULevel* Level = GetLevel())
        {
            return Level->OwningWorld;
        }
    }
    return nullptr;
}

FTransform AActor::GetTransform() const
{
    Reflection::FParams Params(StaticFunction_GetTransform());
    return Params.Call(const_cast<AActor*>(this)) ? Params.Take<FTransform>(L"ReturnValue") : FTransform();
}

void AActor::GetActorBounds(bool bOnlyCollidingComponents, FVector& Origin, FVector& BoxExtent) const
{
    Reflection::FParams Params(StaticFunction_GetActorBounds());
    Params.Set(L"bOnlyCollidingComponents", bOnlyCollidingComponents);
    const bool bCalled = Params.Call(const_cast<AActor*>(this));
    Origin = bCalled ? Params.Take<FVector>(L"Origin") : FVector(0, 0, 0);
    BoxExtent = bCalled ? Params.Take<FVector>(L"BoxExtent") : FVector(0, 0, 0);
}

TArray<UActorComponent*> AActor::GetComponentsByClass(UClass* ComponentClass) const
{
    UFunction* Function = FindStaticFunction_GetComponentsByClass();
    Reflection::FParams Params(Function ? Function : StaticFunction_K2_GetComponentsByClass());
    Params.Set(L"ComponentClass", ComponentClass);
    return Params.Call(const_cast<AActor*>(this)) ? Params.Take<TArray<UActorComponent*>>(L"ReturnValue") : TArray<UActorComponent*>();
}

void AActor::SetLifeSpan(float InLifespan)
{
    Reflection::FParams Params(StaticFunction_SetLifeSpan());
    if (Params.Set(L"InLifespan", InLifespan))
    {
        Params.Call(this);
    }
}

bool AActor::SetActorLocation(const FVector& NewLocation, bool bSweep, bool bTeleport)
{
    Reflection::FParams Params(StaticFunction_K2_SetActorLocation(), true);
    Params.Set(L"NewLocation", NewLocation);
    Params.Set(L"bSweep", bSweep);
    Params.Set(L"bTeleport", bTeleport);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

bool AActor::SetActorLocationAndRotation(const FVector& NewLocation, const FRotator& NewRotation, bool bSweep, bool bTeleport)
{
    Reflection::FParams Params(StaticFunction_K2_SetActorLocationAndRotation(), true);
    Params.Set(L"NewLocation", NewLocation);
    Params.Set(L"NewRotation", NewRotation);
    Params.Set(L"bSweep", bSweep);
    Params.Set(L"bTeleport", bTeleport);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

FRotator AActor::GetActorRotation() const
{
    Reflection::FParams Params(StaticFunction_K2_GetActorRotation());
    return Params.Call(const_cast<AActor*>(this)) ? Params.Take<FRotator>(L"ReturnValue") : FRotator();
}

bool AActor::TeleportTo(const FVector& DestLocation, const FRotator& DestRotation)
{
    Reflection::FParams Params(StaticFunction_K2_TeleportTo());
    Params.Set(L"DestLocation", DestLocation);
    Params.Set(L"DestRotation", DestRotation);
    return Params.Call(this) && Params.Take<bool>(L"ReturnValue");
}

void AActor::SetActorScale3D(const FVector& NewScale3D)
{
    Reflection::FParams Params(StaticFunction_SetActorScale3D());
    Params.Set(L"NewScale3D", NewScale3D);
    Params.Call(this);
}

FVector AActor::GetActorScale3D() const
{
    Reflection::FParams Params(StaticFunction_GetActorScale3D());
    return Params.Call(const_cast<AActor*>(this)) ? Params.Take<FVector>(L"ReturnValue") : FVector(1.0f, 1.0f, 1.0f);
}

float AActor::GetDistanceTo(const AActor* OtherActor) const
{
    Reflection::FParams Params(StaticFunction_GetDistanceTo());
    Params.Set(L"OtherActor", const_cast<AActor*>(OtherActor));
    return Params.Call(const_cast<AActor*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float AActor::GetGameTimeSinceCreation() const
{
    Reflection::FParams Params(StaticFunction_GetGameTimeSinceCreation());
    return Params.Call(const_cast<AActor*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

bool AActor::IsOverlappingActor(const AActor* Other) const
{
    Reflection::FParams Params(StaticFunction_IsOverlappingActor());
    Params.Set(L"Other", const_cast<AActor*>(Other));
    return Params.Call(const_cast<AActor*>(this)) && Params.Take<bool>(L"ReturnValue");
}

void AActor::SetReplicates(bool bInReplicates)
{
    Reflection::FParams Params(StaticFunction_SetReplicates());
    Params.Set(L"bInReplicates", bInReplicates);
    Params.Call(this);
}

void AActor::SetOwner(AActor* NewOwner)
{
    Reflection::FParams Params(StaticFunction_SetOwner());
    Params.Set(L"NewOwner", NewOwner);
    Params.Call(this);
}

void AActor::SetActorEnableCollision(bool bNewActorEnableCollision)
{
    Reflection::FParams Params(StaticFunction_SetActorEnableCollision());
    Params.Set(L"bNewActorEnableCollision", bNewActorEnableCollision);
    Params.Call(this);
}

void AActor::SetActorHiddenInGame(bool bNewHidden)
{
    Reflection::FParams Params(StaticFunction_SetActorHiddenInGame());
    Params.Set(L"bNewHidden", bNewHidden);
    Params.Call(this);
}

void AActor::SetActorTickEnabled(bool bEnabled)
{
    Reflection::FParams Params(StaticFunction_SetActorTickEnabled());
    Params.Set(L"bEnabled", bEnabled);
    Params.Call(this);
}

void AActor::AttachToActor(AActor* Parent, EAttachmentRule LocationRule, EAttachmentRule RotationRule, EAttachmentRule ScaleRule)
{
    Reflection::FParams Params(StaticFunction_K2_AttachToActor(), true);
    Params.Set(L"ParentActor", Parent);
    Params.Set(L"SocketName", FName());
    Params.Set(L"LocationRule", LocationRule);
    Params.Set(L"RotationRule", RotationRule);
    Params.Set(L"ScaleRule", ScaleRule);
    Params.Set(L"bWeldSimulatedBodies", false);
    Params.Call(this);
}

void AActor::AttachToComponent(USceneComponent* Parent, EAttachmentRule LocationRule, EAttachmentRule RotationRule, EAttachmentRule ScaleRule, FName SocketName)
{
    Reflection::FParams Params(StaticFunction_K2_AttachToComponent(), true);
    Params.Set(L"Parent", Parent);
    Params.Set(L"SocketName", SocketName);
    Params.Set(L"LocationRule", LocationRule);
    Params.Set(L"RotationRule", RotationRule);
    Params.Set(L"ScaleRule", ScaleRule);
    Params.Set(L"bWeldSimulatedBodies", false);
    Params.Call(this);
}

void AActor::SetActorRelativeLocation(const FVector& NewRelativeLocation, bool bSweep, bool bTeleport)
{
    Reflection::FParams Params(StaticFunction_K2_SetActorRelativeLocation(), true);
    Params.Set(L"NewRelativeLocation", NewRelativeLocation);
    Params.Set(L"bSweep", bSweep);
    Params.Set(L"bTeleport", bTeleport);
    Params.Call(this);
}

void AActor::SetActorRelativeRotation(const FRotator& NewRelativeRotation, bool bSweep, bool bTeleport)
{
    Reflection::FParams Params(StaticFunction_K2_SetActorRelativeRotation(), true);
    Params.Set(L"NewRelativeRotation", NewRelativeRotation);
    Params.Set(L"bSweep", bSweep);
    Params.Set(L"bTeleport", bTeleport);
    Params.Call(this);
}

void AActor::DetachFromActor(EAttachmentRule LocationRule, EAttachmentRule RotationRule, EAttachmentRule ScaleRule)
{
    Reflection::FParams Params(StaticFunction_K2_DetachFromActor(), true);
    Params.Set(L"LocationRule", LocationRule);
    Params.Set(L"RotationRule", RotationRule);
    Params.Set(L"ScaleRule", ScaleRule);
    Params.Call(this);
}

void AActor::K2_DestroyActor()
{
    Reflection::FParams Params(StaticFunction_K2_DestroyActor());
    Params.Call(this);
}

bool AActor::Destroy(bool bNetForce, bool bShouldModifyLevel)
{
    if (Finder::ResolveActorDestroyLive())
    {
        return Natives::AActor_Destroy(this, bNetForce, bShouldModifyLevel);
    }
    K2_DestroyActor();
    return IsPendingKill();
}

FVector AActor::GetVelocity() const
{
    FVector Velocity;
    CallVirtual<FVector*>(this, Natives::AActor_GetVelocityIndex, &Velocity);
    return Velocity;
}

void AActor::CallPreReplication(UNetDriver* NetDriver)
{
    Natives::AActor_CallPreReplication(this, NetDriver);
}

bool AActor::IsRelevancyOwnerFor(const AActor* ReplicatedActor, const AActor* ActorOwner, const AActor* ConnectionActor) const
{
    return CallVirtual<bool>(this, Natives::AActor_IsRelevancyOwnerForIndex, ReplicatedActor, ActorOwner, ConnectionActor);
}

void AActor::ForceNetUpdate()
{
    CallVirtual<void>(this, Natives::AActor_ForceNetUpdateIndex);
}

void AActor::SetNetDormancy(ENetDormancy NewDormancy)
{
    Natives::AActor_SetNetDormancy(this, NewDormancy);
}

void AActor::FlushNetDormancy()
{
    Natives::AActor_FlushNetDormancy(this);
}

static UNetDriver* GetNetDriver_Internal(UWorld* World, FName NetDriverName)
{
    if (NetDriverName == NAME_GameNetDriver)
    {
        return World ? World->GetNetDriver() : nullptr;
    }

    return GEngine->FindNamedNetDriver(World, NetDriverName);
}

ENetMode AActor::InternalGetNetMode() const
{
    UWorld* World = GetWorld();
    if (UNetDriver* NetDriver = GetNetDriver_Internal(World, NetDriverName))
    {
        return NetDriver->GetNetMode();
    }

    if (World && World->DemoNetDriver)
    {
        return World->DemoNetDriver->GetNetMode();
    }

    return NM_Standalone;
}

UNetDriver* AActor::GetNetDriver() const
{
    return GetNetDriver_Internal(GetWorld(), NetDriverName);
}

void AActor::ReceiveTick(float DeltaSeconds)
{
    Natives::AActor_ReceiveTick(this, DeltaSeconds);
}

void AActor::Hook()
{
    if (Sites::ActorTickReceiveTick)
    {
        Hooks::RedirectCall(L"AActor::Tick IsRunningDedicatedServer", Sites::ActorTickReceiveTick, reinterpret_cast<void*>(&TickReceiveTickHK));
    }
    else if (Sites::ActorTickWorldSettings)
    {
        // 16.00 (CL 15685441): the call gets the actor (rdi) for the world, xor edx, edx; mov rcx, rax -> mov rcx, rdi; nop.
        const uint8_t Actor[] = { 0x48, 0x8B, 0xCF, 0x66, 0x90 };
        if (Hooks::RedirectCall(L"AActor::Tick IsRunningDedicatedServer", Sites::ActorTickWorldSettings + sizeof(Actor), reinterpret_cast<void*>(&TickWorldSettingsHK)))
        {
            Hooks::WriteBytes(L"AActor::Tick IsRunningDedicatedServer (argument)", Sites::ActorTickWorldSettings, Actor);
        }
    }
    for (uint8_t* const Site : Sites::ActorTickInlinedWorldSettings)
    {
        // 16.10 (CL-15913292, 0xD0096A): the settings read in place become mov rcx, (the actor); the call; mov rcx, rax; nop. The
        // actor's move is the one of the GetWorld call before it (rbx on 16.10, rdi on 16.20; 16.30 calls it directly, E8). 16.40
        // (CL-16218553, 0xD6AF04) has the inlined GetWorld's end between them: test rax, rax; je; mov rax, [rax+OwningWorld].
        const bool bInlinedWorld = Site[-7] == 0x48 && Site[-6] == 0x8B && Site[-5] == 0x80 && Site[-21] == 0xE8;
        const uint8_t Actor[] = { 0x48, 0x8B, bInlinedWorld ? Site[-22] : Site[-5] == 0xE8 ? Site[-6] : Site[-7] };
        const uint8_t Settings[] = { 0x48, 0x8B, 0xC8, 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00 };
        uint8_t* const Return = Site + sizeof(Actor) + 10;
        if (Hooks::InsertCall(L"AActor::Tick IsRunningDedicatedServer", Site, Actor, sizeof(Actor), reinterpret_cast<void*>(&TickWorldSettingsHK), Return))
        {
            Hooks::WriteBytes(L"AActor::Tick IsRunningDedicatedServer (result)", Return, Settings);
        }
    }
}

// AActor::Tick's `WorldSettings != NULL && (bAllowReceiveTickEventOnDedicatedServer || !IsRunningDedicatedServer())`.
AWorldSettings* AActor::TickWorldSettingsHK(AActor* This)
{
    UWorld* const World = This->bAllowReceiveTickEventOnDedicatedServer || !IsRunningDedicatedServer() ? This->GetWorld() : nullptr;
    return World ? World->GetWorldSettings() : nullptr;
}

void AActor::TickReceiveTickHK(AActor* This, float DeltaSeconds)
{
    if (This->bAllowReceiveTickEventOnDedicatedServer || !IsRunningDedicatedServer())
    {
        This->ReceiveTick(DeltaSeconds);
    }
}
