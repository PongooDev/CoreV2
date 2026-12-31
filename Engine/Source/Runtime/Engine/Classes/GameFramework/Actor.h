#pragma once

#include "Containers/Array.h"
#include "Containers/EnumAsByte.h"
#include "CoreGlobals.h"
#include "Engine/EngineBaseTypes.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "ObjectLayout.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealNames.h"
#include "UObject/Object.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/SparseDelegate.h"

class APawn;
class AWorldSettings;
class ULevel;
class UNetDriver;
class UActorChannel;
class UWorld;
class USceneComponent;
class UActorComponent;

enum ENetRole
{
    ROLE_None,
    ROLE_SimulatedProxy,
    ROLE_AutonomousProxy,
    ROLE_Authority,
    ROLE_MAX,
};

enum class EAttachmentRule : uint8_t
{
    KeepRelative,
    KeepWorld,
    SnapToTarget,
};

enum ENetDormancy
{
    DORM_Never,
    DORM_Awake,
    DORM_DormantAll,
    DORM_DormantPartial,
    DORM_Initial,
    DORM_MAX,
};

class AActor : public UObject
{
    DefineUnrealClass(AActor, Engine)

public:
    DefineBitfieldUProperty(bNetTemporary)
    DefineBitfieldUProperty(bNetStartup)
    DefineBitfieldUProperty(bOnlyRelevantToOwner)
    DefineBitfieldUProperty(bAlwaysRelevant)
    DefineBitfieldUProperty(bTearOff)
    DefineBitfieldUProperty(bReplicates)
    DefineBitfieldUProperty(bReplicateMovement)
    DefineBitfieldUProperty(bHidden)
    DefineBitfieldUProperty(bCanBeDamaged)
    static ptrdiff_t CanBeDamagedOffset() { return Member_bCanBeDamaged.IsAvailable() ? Member_bCanBeDamaged.GetOffsetChecked() : -1; }
    static uint8_t CanBeDamagedMask() { return Member_bCanBeDamaged.IsAvailable() ? Member_bCanBeDamaged.GetFieldMask() : 0; }
    DefineBitfieldUProperty(bActorEnableCollision)
    DefineBitfieldUProperty(bAllowReceiveTickEventOnDedicatedServer)
    // Set as DestroyActor begins, before EndPlay.
    DefineBitfieldUProperty(bActorIsBeingDestroyed)
    static bool HasActorIsBeingDestroyed() { return Member_bActorIsBeingDestroyed.IsAvailable(); }
    DefineUProperty(FName, NetDriverName)
    DefineUProperty(float, CustomTimeDilation)
    DefineUProperty(TEnumAsByte<ENetRole>, Role)
    static ptrdiff_t RoleOffset() { return Member_Role.GetOffsetChecked(); }
    DefineUProperty(TEnumAsByte<ENetRole>, RemoteRole)
    DefineUProperty(AActor*, Owner)
    // The actors this one owns. AActor::SetOwner and the destruction of an owned actor keep it up to date.
    DefineOptionalUProperty(TArray<AActor*>, Children)
    // The pawn responsible for what the actor does (a game mode's is the one its spawns are instigated by).
    DefineUProperty(APawn*, Instigator)
    DefineUProperty(int32_t, NetTag)
    DefineUProperty(TArray<FName>, Tags)
    DefineUProperty(float, NetUpdateFrequency)
    DefineUProperty(float, MinNetUpdateFrequency)
    DefineOptionalUProperty(float, NetCullDistanceSquared)
    // SetLifeSpan's lifespan (0 for none).
    DefineUProperty(float, InitialLifeSpan)
    DefineNativeMember(TEnumAsByte<ENetDormancy>, NetDormancy, AActor_NetDormancy)
    DefineNativeBitfield(bActorInitialized, AActor_bActorInitialized, Natives::AActor_bActorInitializedMask)
    DefineUProperty(USceneComponent*, RootComponent)
    // The components a level saved with this one actor. The garbage collector finds them through it.
    DefineOptionalUProperty(TArray<UActorComponent*>, InstanceComponents)
    static bool HasInstanceComponents() { return Member_InstanceComponents.IsAvailable(); }
    // What AActor::EndPlay broadcasts as the actor leaves play (FActorEndPlaySignature: Actor, EndPlayReason): destroyed
    // (AActor::Destroyed routes EndPlay before its OnDestroyed, while the actor is still valid), or its level or world
    // going away. Sparse from 8.20 (SparseDelegate.h), as is OnDestroyed.
    DefineDynamicMulticastDelegateUProperty(OnEndPlay)
    // What AActor::Destroyed broadcasts as the actor goes (one parameter, DestroyedActor), after the class's own
    // Destroyed (a player state's takes it out of the game state's PlayerArray first).
    DefineDynamicMulticastDelegateUProperty(OnDestroyed)
    // What AActor::DispatchPhysicsCollisionHit broadcasts for each physics hit of a body that notifies them
    // (FActorHitSignature: SelfActor, OtherActor, NormalImpulse, Hit).
    DefineDynamicMulticastDelegateUProperty(OnActorHit)
    DefineUFunction(GetTransform)
    DefineUFunction(GetActorBounds)
    DefineUFunction(K2_SetActorLocation)
    DefineUFunction(K2_SetActorLocationAndRotation)
    DefineUFunction(K2_GetActorRotation)
    DefineUFunction(K2_TeleportTo)
    DefineUFunction(SetActorScale3D)
    DefineUFunction(GetActorScale3D)
    DefineUFunction(SetReplicates)
    DefineUFunction(SetOwner)
    DefineUFunction(SetActorEnableCollision)
    DefineUFunction(SetActorHiddenInGame)
    DefineUFunction(SetActorTickEnabled)
    DefineUFunction(K2_AttachToActor)
    DefineUFunction(K2_AttachToComponent)
    DefineUFunction(K2_SetActorRelativeLocation)
    DefineUFunction(K2_SetActorRelativeRotation)
    DefineUFunction(K2_DetachFromActor)
    DefineUFunction(K2_DestroyActor)
    DefineUFunction(SetLifeSpan)
    DefineUFunction(GetComponentsByClass)
    // UE 4.24 (11.00) reflects it as K2_GetComponentsByClass; GetComponentsByClass is C++-only from then on.
    DefineUFunction(K2_GetComponentsByClass)
    DefineUFunction(GetDistanceTo)
    DefineUFunction(GetGameTimeSinceCreation)
    DefineUFunction(IsOverlappingActor)

    ENetRole GetRemoteRole() const { return RemoteRole; }
    // Destroys the actor after InLifespan seconds, 0 for never.
    void SetLifeSpan(float InLifespan);
    AActor* GetOwner() const { return Owner; }
    bool IsNetStartupActor() const { return bNetStartup; }
    bool IsActorInitialized() const { return bActorInitialized; }
    const FName& GetNetDriverName() const { return NetDriverName; }

    ULevel* GetLevel() const;
    UWorld* GetWorld() const;
    UNetDriver* GetNetDriver() const;

    ENetMode GetNetMode() const;
    bool IsNetMode(ENetMode Mode) const;

    FTransform GetTransform() const;
    USceneComponent* GetRootComponent() const { return RootComponent; }
    void GetActorBounds(bool bOnlyCollidingComponents, FVector& Origin, FVector& BoxExtent) const;
    bool SetActorLocation(const FVector& NewLocation, bool bSweep = false, bool bTeleport = false);
    bool SetActorLocationAndRotation(const FVector& NewLocation, const FRotator& NewRotation, bool bSweep = false, bool bTeleport = false);
    FRotator GetActorRotation() const;
    bool TeleportTo(const FVector& DestLocation, const FRotator& DestRotation);
    void SetActorScale3D(const FVector& NewScale3D);
    FVector GetActorScale3D() const;
    // Server: replicates from now on (an actor that didn't joins the net driver's list), or stops.
    void SetReplicates(bool bInReplicates);
    void SetOwner(AActor* NewOwner);
    void SetActorEnableCollision(bool bNewActorEnableCollision);
    // Server: hides the actor (its components, not the actors attached to it) for everyone; bHidden replicates.
    void SetActorHiddenInGame(bool bNewHidden);
    void SetActorTickEnabled(bool bEnabled);
    // The actor's root follows Parent's root from now on. Clients attach it too when the actor replicates its movement.
    void AttachToActor(AActor* Parent, EAttachmentRule LocationRule, EAttachmentRule RotationRule, EAttachmentRule ScaleRule);
    // The actor's root follows Parent (at SocketName) from now on (K2_AttachToComponent).
    void AttachToComponent(USceneComponent* Parent, EAttachmentRule LocationRule, EAttachmentRule RotationRule, EAttachmentRule ScaleRule, FName SocketName = FName());
    // The root's location relative to its parent (or the world when it has none), K2_SetActorRelativeLocation.
    void SetActorRelativeLocation(const FVector& NewRelativeLocation, bool bSweep = false, bool bTeleport = false);
    void SetActorRelativeRotation(const FRotator& NewRelativeRotation, bool bSweep = false, bool bTeleport = false);
    // The actor's root stops following its parent. EDetachmentRule has AttachmentRule's values (KeepRelative, KeepWorld).
    void DetachFromActor(EAttachmentRule LocationRule, EAttachmentRule RotationRule, EAttachmentRule ScaleRule);
    void K2_DestroyActor();
    // Server: the world's DestroyActor (AActor::Destroy, Natives::AActor_Destroy): what K2_DestroyActor does for an actor
    // whose class doesn't override it. A controller's K2_DestroyActor does nothing, so a controller goes through this.
    // K2_DestroyActor where the build's Destroy isn't found. True once the actor is pending kill.
    bool Destroy(bool bNetForce = false, bool bShouldModifyLevel = true);
    TArray<UActorComponent*> GetComponentsByClass(UClass* ComponentClass) const;
    FVector GetVelocity() const;
    // The distance between the two actors' locations, in cm; 0 without OtherActor.
    float GetDistanceTo(const AActor* OtherActor) const;
    // The seconds since the actor was made, in the world's time; 0 on builds without it.
    float GetGameTimeSinceCreation() const;
    bool IsOverlappingActor(const AActor* Other) const;
    float GetNetPriority(const FVector& ViewPos, const FVector& ViewDir, AActor* Viewer, AActor* ViewTarget, UActorChannel* InChannel, float Time, bool bLowBandwidth);
    bool GetNetDormancy(const FVector& ViewPos, const FVector& ViewDir, AActor* Viewer, AActor* ViewTarget, UActorChannel* InChannel, float Time, bool bLowBandwidth);
    bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const;
    bool IsRelevancyOwnerFor(const AActor* ReplicatedActor, const AActor* ActorOwner, const AActor* ConnectionActor) const;
    const AActor* GetNetOwner() const;
    void ForceNetUpdate();
    void CallPreReplication(UNetDriver* NetDriver);

    void FlushNetDormancy();
    void SetNetDormancy(ENetDormancy NewDormancy);

    void ReceiveTick(float DeltaSeconds);

    static void Hook();

private:
    ENetMode InternalGetNetMode() const;

    static void TickReceiveTickHK(AActor* This, float DeltaSeconds);
    static AWorldSettings* TickWorldSettingsHK(AActor* This);
};

inline ENetMode AActor::GetNetMode() const
{
    if (IsRunningDedicatedServer() && (NetDriverName == NAME_None || NetDriverName == NAME_GameNetDriver))
    {
        return NM_DedicatedServer;
    }

    return InternalGetNetMode();
}

inline bool AActor::IsNetMode(ENetMode Mode) const
{
    if (Mode == NM_DedicatedServer)
    {
        return IsRunningDedicatedServer();
    }

    if (NetDriverName == NAME_None || NetDriverName == NAME_GameNetDriver)
    {
        return !IsRunningDedicatedServer() && InternalGetNetMode() == Mode;
    }

    return InternalGetNetMode() == Mode;
}
