#include "pch.h"
#include "Athena/FortOctopusVehicle.h"
#include "Building/BuildingActor.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Log.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include <intrin.h>
#include <type_traits>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicle)

// FTowhookAttachState keeps the point in the component's body space: the world getter (8.20 CL-5625478 0xF57770)
// takes Component->GetBodyInstance(NAME_None, true) and its GetUnrealWorldTransform(true, false), and gives nothing
// for a component without a body.
static bool GetBodyWorldTransform(UPrimitiveComponent* Component, FTransform& OutTransform)
{
    if (!Component || Natives::UPrimitiveComponent_GetBodyInstanceIndex < 0 || !Natives::FBodyInstance_GetUnrealWorldTransform)
    {
        return false;
    }
    using FGetBodyInstance = void* (*)(UPrimitiveComponent* This, uint64_t BoneName, bool bGetWelded);
    const auto GetBodyInstance = reinterpret_cast<FGetBodyInstance>((*reinterpret_cast<void***>(Component))[Natives::UPrimitiveComponent_GetBodyInstanceIndex]);
    void* BodyInstance = GetBodyInstance(Component, 0, true);
    if (!BodyInstance)
    {
        return false;
    }
    Natives::FBodyInstance_GetUnrealWorldTransform(BodyInstance, &OutTransform, true, false);
    return true;
}

// The Baller's grapple let go at full length (#564). When the towhook hits, AFortAttachableProjectileBase::
// ServerAttachToActor_Implementation attaches the projectile and calls OnRep_ReplicatedAttachedInfo, whose
// AFortOctopusTowhookAttachableProjectile override hands the hit to its OwningVehicle here (8.20 0x1723E7C, 8.00
// 0x161C3BD). The client builds compile this out: the call goes into the shared empty function, and the UFunction
// SetTowhookAttachState's native (8.20 0xEB25F0) only makes the TWeakObjectPtr. Nothing then sets the vehicle's attach
// state, so its towhook model (the vehicle's tick, 8.20 0xEBA520) never attaches and retracts once the projectile is out
// of range. The state is set the way the game's own ServerSetTowhookAttachState_Implementation does it (8.20 0xEB1470:
// ReplicatedAttachState and the cached world copy the tick reads), from the point in the hit component's body space.
void AFortOctopusVehicle::SetTowhookAttachState(const TWeakObjectPtr<UPrimitiveComponent>& Component, const FVector& WorldLocation, const FVector& WorldNormal)
{
#if WITH_SERVER_CODE
    FNetTowhookAttachState NewState;
    NewState.Component = Component.Get();
    FTransform BodyTransform;
    if (GetBodyWorldTransform(NewState.Component, BodyTransform))
    {
        NewState.LocalLocation = BodyTransform.InverseTransformPosition(WorldLocation);
        NewState.LocalNormal = BodyTransform.InverseTransformVectorNoScale(WorldNormal);
    }
    ServerSetTowhookAttachState(NewState);
#endif
}

// On the server the RPC runs its _Implementation (its _Validate, 8.20 0x2C3B40, accepts every state).
void AFortOctopusVehicle::ServerSetTowhookAttachState(const FNetTowhookAttachState& InTowhookAttachState)
{
    Reflection::FParams Params(StaticFunction_ServerSetTowhookAttachState());
    Params.Set(L"InTowhookAttachState", InTowhookAttachState);
    Params.Call(this);
}

// The Baller's driver aims the towhook on his client (12.30 CL-12624643 0x1960A50, from the vehicle's tick) and, once
// enough time has passed, sends the aim with ServerUpdateTowhook (12.30 0x2900AD0). The client builds compile its
// _Implementation out (12.30: slot 0x1D4 is the shared empty function; 8.30 CL-5793395: nothing but the constructor
// writes NetTowhookAimDir, +0x13D4), so NetTowhookAimDir never replicates and the other players see the Baller's
// towhook aimed straight ahead. Best guess at Epic's body: keep the aim for replication, and take it on the server as
// every other machine does in OnRep_NetTowhookAimDir (12.30 0x19428F0: the aim the towhook model uses, unless the
// vehicle is locally controlled).
void AFortOctopusVehicle::ServerUpdateTowhook_Implementation(const FVector& InNetTowhookAimDir)
{
#if WITH_SERVER_CODE
    NetTowhookAimDir = InNetTowhookAimDir;
    OnRep_NetTowhookAimDir();
#endif
}

void AFortOctopusVehicle::OnRep_NetTowhookAimDir()
{
    Reflection::FParams Params(StaticFunction_OnRep_NetTowhookAimDir());
    Params.Call(this);
}

void AFortOctopusVehicle::ServerUpdateTowhook_ImplementationHK(AFortOctopusVehicle* This, const FVector& InNetTowhookAimDir)
{
    This->ServerUpdateTowhook_Implementation(InNetTowhookAimDir);
}

void AFortOctopusVehicle::HookVTables()
{
#if WITH_SERVER_CODE
    // 8.10+: the RPC, its replicated aim and the OnRep (7.20 to 7.40's AFortOctopusVehicle has none of them).
    UFunction* Function = StaticClass() ? FindStaticFunction_ServerUpdateTowhook() : nullptr;
    if (!Function || !FindStaticFunction_OnRep_NetTowhookAimDir()
        || !StaticClass()->FindPropertyByName(FName(L"NetTowhookAimDir", FNAME_Find)))
    {
        return;
    }
    UObject* Default = StaticClass()->GetDefaultObject(false);
    void** DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t Index = Finder::ImplementationIndex(Function);
    if (!DefaultVTable || Index < 0 || DefaultVTable[Index] != Natives::SharedEmptyFunction)
    {
        UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortOctopusVehicle::ServerUpdateTowhook_Implementation is native in this build"));
        return;
    }
    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Natives::SharedEmptyFunction)
        {
            Hooks::SwapVTable(L"AFortOctopusVehicle::ServerUpdateTowhook_Implementation", VTable, Index,
                reinterpret_cast<void*>(&ServerUpdateTowhook_ImplementationHK));
            ++Swapped;
        }
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortOctopusVehicle::ServerUpdateTowhook_Implementation (slot 0x%X) is stripped, restored in %d classes"), Index, Swapped);
#endif
}

static Finder::FOctopusCollisionCalls CollisionCalls;

// AFortOctopusVehicle::DispatchPhysicsCollisionHit (13.00 0x1DBE4A0) ends, for a building, with "may the vehicle do damage,
// can the building be damaged, hasn't it the tag NoVehicleDamage" and nothing behind it (0x1DBEBA1 to 0x1DBEBCE; the same
// from 8.51 to 13.20): the damage is cut, and nothing was found that reads the configs' eight BuildingDamage numbers (13.00: 20 to
// 100 between 20 and 80 km/h; 180 to 200 while it boosts, from 10 km/h). The other vehicles smash through
// UFortVehicleImminentCollisionComponent, which is intact.
// IncomingSpeedKmh is only the speed into the surface: minus the last tick's velocity (+0xBF8) along the normalized
// TotalNormalImpulse, in km/h (0x1DBE68D to 0x1DBE6EC). Rolling contacts come in here too (nothing filters them), with next to none.
// Best guess at the body: the damage by that speed, clamped to the range. Below the range's first speed there is none, or
// the Baller would wear down the floor it rolls on.
void AFortOctopusVehicle::DamageBuilding(AActor* Building, float IncomingSpeedKmh)
{
#if WITH_SERVER_CODE
    static const FName NoVehicleDamage(L"NoVehicleDamage");
    const UClass* const ConfigsClass = FortOctopusVehicleConfigsClass;
    const UFortOctopusVehicleConfigs* const Configs = ConfigsClass ? Cast<UFortOctopusVehicleConfigs>(ConfigsClass->GetDefaultObject()) : nullptr;
    const UWorld* const World = GetWorld();
    using FAnswer = bool (*)(void*);
    const bool bCanDealDamage = CollisionCalls.CanDealDamageIndex >= 0 ? CallVirtual<bool>(this, CollisionCalls.CanDealDamageIndex) : reinterpret_cast<FAnswer>(CollisionCalls.CanDealDamage)(this);
    if (Role != ROLE_Authority || !Configs || !World || !bCanDealDamage || !Building->bCanBeDamaged || Building->Tags.Contains(NoVehicleDamage))
    {
        return;
    }
    uint8_t* const Boost = reinterpret_cast<uint8_t*>(this) + CollisionCalls.BoostOffset;
    const bool bBoosting = CollisionCalls.IsBoostingIndex >= 0 ? CallVirtual<bool>(Boost, CollisionCalls.IsBoostingIndex) : reinterpret_cast<FAnswer>(CollisionCalls.IsBoosting)(Boost);
    const float MinSpeed = bBoosting ? Configs->MinBuildingDamageSpeedWhileBoostingKmh : Configs->MinBuildingDamageSpeedKmh;
    const float MaxSpeed = bBoosting ? Configs->MaxBuildingDamageSpeedWhileBoostingKmh : Configs->MaxBuildingDamageSpeedKmh;
    const float MinDamage = bBoosting ? Configs->MinBuildingDamageWhileBoosting : Configs->MinBuildingDamage;
    const float MaxDamage = bBoosting ? Configs->MaxBuildingDamageWhileBoosting : Configs->MaxBuildingDamage;
    // Not a number fails too.
    if (!(IncomingSpeedKmh >= MinSpeed))
    {
        return;
    }

    // One crash can bring several hits: one a physics step and shape in a frame, and again in the next frames while the driver's
    // states, from before he hit it, give the vehicle its speed back (ServerUpdatePhysicsParams). A best guess, as the time is in
    // no config.
    static constexpr float SameHitTime = 0.25f;
    struct FBuildingHit
    {
        FObjectKey Vehicle;
        FObjectKey Building;
        float Time;
    };
    static TArray<FBuildingHit> Hits;
    const float Now = World->GetTimeSeconds();
    // Time starts again with a new world.
    for (int32_t Index = Hits.Num() - 1; Index >= 0; --Index)
    {
        if (Now - Hits[Index].Time >= SameHitTime || Now < Hits[Index].Time)
        {
            Hits.RemoveAt(Index);
        }
    }
    const FObjectKey VehicleKey(reinterpret_cast<const UObject*>(this));
    const FObjectKey BuildingKey(reinterpret_cast<const UObject*>(Building));
    if (Hits.ContainsByPredicate([&](const FBuildingHit& Hit) { return Hit.Vehicle == VehicleKey && Hit.Building == BuildingKey; }))
    {
        return;
    }
    Hits.Add(FBuildingHit{ VehicleKey, BuildingKey, Now });

    const float Alpha = MaxSpeed > MinSpeed ? FMath::Clamp((IncomingSpeedKmh - MinSpeed) / (MaxSpeed - MinSpeed), 0.0f, 1.0f) : 1.0f;
    const float Damage = FMath::Lerp(MinDamage, MaxDamage, Alpha);
    // The game data's own effect for a vehicle's impact. Null means its environment damage.
    UFortGameData* const GameData = UFortGameData::HasVehicleImpactDamageTemplateGE() ? UFortAssetManager::Get().GetGameData() : nullptr;
    const FString BuildingName = reinterpret_cast<const UObject*>(Building)->GetName();
    const bool bApplied = UFortKismetLibrary::ApplyGlobalEnvironmentDamageToActor(Building, Damage, GameData ? GameData->VehicleImpactDamageTemplateGE.LoadSynchronous() : nullptr);
    static int32_t Logged = 0;
    if (Logged < 40)
    {
        ++Logged;
        UE_LOG(LogFortVehicle, Log, TEXT("%s hit %s at %.0f km/h%s: %.0f damage%s"), *GetName(), *BuildingName, IncomingSpeedKmh, bBoosting ? TEXT(", boosting") : TEXT(""), Damage, bApplied ? TEXT("") : TEXT(", not applied"));
    }
#endif
}

// The cut step has no call left that knows the vehicle and the speed. The Blueprint event's, a few instructions before it, has both.
void AFortOctopusVehicle::OnHitCall(AFortOctopusVehicle* This, const FVector& Location, const FVector& Normal, float SpeedKmh, AActor* OtherActor)
{
    const FWeakObjectPtr Other(reinterpret_cast<const UObject*>(OtherActor));
    using FOnHit = void (*)(AFortOctopusVehicle*, const FVector&, const FVector&, float, AActor*);
    reinterpret_cast<FOnHit>(CollisionCalls.OnHitFunction)(This, Location, Normal, SpeedKmh, OtherActor);
    // Not a building the event destroyed.
    if (Other.IsValid() && reinterpret_cast<const UObject*>(OtherActor)->IsA(ABuildingActor::StaticClass()))
    {
        This->DamageBuilding(OtherActor, SpeedKmh);
    }
}

void AFortOctopusVehicle::HookDispatchPhysicsCollisionHit()
{
#if WITH_SERVER_CODE
    // 8.10+: 7.20 to 7.40's AFortOctopusVehicle has no such configs.
    if (!StaticClass() || !HasConfigsClass() || !UFortOctopusVehicleConfigs::HasBuildingDamage())
    {
        return;
    }
    if (Finder::ResolveOctopusCollisionLive(CollisionCalls))
    {
        Hooks::RedirectCall(L"AFortOctopusVehicle::DispatchPhysicsCollisionHit -> AFortOctopusVehicle::DamageBuilding", CollisionCalls.OnHit, reinterpret_cast<void*>(&OnHitCall));
    }
#endif
}

void AFortOctopusVehicle::HookCallSites()
{
    // 8.00+: the Baller's classes and its RPC (7.20 to 7.40 have an AFortOctopusVehicle, the finder logs what they lack).
    if (!StaticClass() || !FindStaticFunction_ServerSetTowhookAttachState() || !FNetTowhookAttachState::StaticStruct())
    {
        return;
    }
    if (FNetTowhookAttachState::StaticStruct()->GetPropertiesSize() != sizeof(FNetTowhookAttachState))
    {
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: FNetTowhookAttachState is 0x%X bytes, not 0x%llX; the Baller's grapple attach is not restored"),
            FNetTowhookAttachState::StaticStruct()->GetPropertiesSize(), sizeof(FNetTowhookAttachState));
        return;
    }
    if (Finder::ResolveOctopusTowhookLive())
    {
        if (Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_CanAttachCall || Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_SuperCall)
        {
            HookTowhookCheck();
            return;
        }
        Hooks::RedirectCall(L"AFortOctopusTowhookAttachableProjectile::OnRep_ReplicatedAttachedInfo -> AFortOctopusVehicle::SetTowhookAttachState",
            Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_SetTowhookAttachStateCall,
            Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_bComponentByValue
                ? reinterpret_cast<void*>(&SetTowhookAttachStateCallByValue) : reinterpret_cast<void*>(&SetTowhookAttachStateCall));
    }
}

// Where the projectile keeps the hit (AttachedInfo.Hit) and its vehicle, from the build's reflection.
static struct FTowhookProjectileOffsets
{
    ptrdiff_t OwningVehicle = -1;
    ptrdiff_t Component = -1;
    ptrdiff_t Location = -1;
    ptrdiff_t Normal = -1;
} TowhookProjectileOffsets;
static bool (*CanAttachTowhookOG)(AFortOctopusVehicle* This, UPrimitiveComponent* Component) = nullptr;

bool AFortOctopusVehicle::CanAttachTowhookCall(AFortOctopusVehicle* This, UPrimitiveComponent* Component)
{
    const bool bCanAttach = CanAttachTowhookOG(This, Component);
    CONTEXT Registers;
    // The projectile is the caller's rbx (16.00 0x4BF6FAF).
    if (bCanAttach && Hooks::CallerRegisters(_ReturnAddress(), Registers))
    {
        const uint8_t* const Projectile = reinterpret_cast<const uint8_t*>(Registers.Rbx);
        if (Finder::IsReadable(Projectile + TowhookProjectileOffsets.OwningVehicle, sizeof(void*))
            && *reinterpret_cast<AFortOctopusVehicle* const*>(Projectile + TowhookProjectileOffsets.OwningVehicle) == This)
        {
            This->SetTowhookAttachState(TWeakObjectPtr<UPrimitiveComponent>(Component), *reinterpret_cast<const FVector*>(Projectile + TowhookProjectileOffsets.Location),
                *reinterpret_cast<const FVector*>(Projectile + TowhookProjectileOffsets.Normal));
        }
    }
    return bCanAttach;
}

// 16.30's projectile after its Super, where the build keeps only the check of the vehicle and the hit component.
static void (*TowhookOnRepSuperOG)(void* Projectile) = nullptr;

void AFortOctopusVehicle::TowhookOnRepSuperCall(void* Projectile)
{
    TowhookOnRepSuperOG(Projectile);
    const uint8_t* const Data = static_cast<const uint8_t*>(Projectile);
    AFortOctopusVehicle* const Vehicle = *reinterpret_cast<AFortOctopusVehicle* const*>(Data + TowhookProjectileOffsets.OwningVehicle);
    const TWeakObjectPtr<UPrimitiveComponent>& Component = *reinterpret_cast<const TWeakObjectPtr<UPrimitiveComponent>*>(Data + TowhookProjectileOffsets.Component);
    if (Vehicle && Component.Get())
    {
        Vehicle->SetTowhookAttachState(Component, *reinterpret_cast<const FVector*>(Data + TowhookProjectileOffsets.Location), *reinterpret_cast<const FVector*>(Data + TowhookProjectileOffsets.Normal));
    }
}

void AFortOctopusVehicle::HookTowhookCheck()
{
    UClass* const ProjectileClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortOctopusTowhookAttachableProjectile");
    const auto StructMember = [](const UStruct* Struct, const wchar_t* Name) -> const UStructProperty*
    {
        const UProperty* const Property = Struct ? Struct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
        return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty) ? static_cast<const UStructProperty*>(Property) : nullptr;
    };
    const UProperty* const OwningVehicle = ProjectileClass ? ProjectileClass->FindPropertyByName(FName(L"OwningVehicle", FNAME_Find)) : nullptr;
    const UStructProperty* const AttachedInfo = StructMember(ProjectileClass, L"AttachedInfo");
    const UStructProperty* const Hit = AttachedInfo ? StructMember(AttachedInfo->Struct, L"Hit") : nullptr;
    const UStructProperty* const Location = Hit ? StructMember(Hit->Struct, L"Location") : nullptr;
    const UStructProperty* const Normal = Hit ? StructMember(Hit->Struct, L"Normal") : nullptr;
    const UProperty* const Component = Hit ? Hit->Struct->FindPropertyByName(FName(L"Component", FNAME_Find)) : nullptr;
    if (!OwningVehicle || !Component || !Location || !Normal)
    {
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: AFortOctopusTowhookAttachableProjectile's AttachedInfo or OwningVehicle not found, the Baller's grapple attach is not restored"));
        return;
    }
    const ptrdiff_t HitOffset = AttachedInfo->GetOffset_ForInternal() + Hit->GetOffset_ForInternal();
    TowhookProjectileOffsets = { OwningVehicle->GetOffset_ForInternal(), HitOffset + Component->GetOffset_ForInternal(), HitOffset + Location->GetOffset_ForInternal(), HitOffset + Normal->GetOffset_ForInternal() };
    if (uint8_t* const SuperCall = Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_SuperCall)
    {
        TowhookOnRepSuperOG = reinterpret_cast<decltype(TowhookOnRepSuperOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(SuperCall), 1, 5));
        Hooks::RedirectCall(L"AFortOctopusTowhookAttachableProjectile::OnRep_ReplicatedAttachedInfo -> AFortOctopusVehicle::SetTowhookAttachState (behind its Super)", SuperCall,
            reinterpret_cast<void*>(&TowhookOnRepSuperCall));
        return;
    }
    uint8_t* const Site = Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_CanAttachCall;
    CanAttachTowhookOG = reinterpret_cast<decltype(CanAttachTowhookOG)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Site), 1, 5));
    Hooks::RedirectCall(L"AFortOctopusTowhookAttachableProjectile::OnRep_ReplicatedAttachedInfo -> AFortOctopusVehicle::SetTowhookAttachState (behind its check)", Site,
        reinterpret_cast<void*>(&CanAttachTowhookCall));
}

void AFortOctopusVehicle::SetTowhookAttachStateCall(AFortOctopusVehicle* This, const TWeakObjectPtr<UPrimitiveComponent>& Component, const FVector& WorldLocation, const FVector& WorldNormal)
{
    This->SetTowhookAttachState(Component, WorldLocation, WorldNormal);
}

// Passed in a register like Epic's by-value TWeakObjectPtr only while it stays an 8-byte trivially copyable struct (#1032).
static_assert(sizeof(TWeakObjectPtr<UPrimitiveComponent>) == 8 && std::is_trivially_copyable_v<TWeakObjectPtr<UPrimitiveComponent>>);

void AFortOctopusVehicle::SetTowhookAttachStateCallByValue(AFortOctopusVehicle* This, TWeakObjectPtr<UPrimitiveComponent> Component, const FVector& WorldLocation, const FVector& WorldNormal)
{
    This->SetTowhookAttachState(Component, WorldLocation, WorldNormal);
}
