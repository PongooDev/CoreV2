#include "pch.h"
#include "Athena/FortOctopusVehicle.h"
#include "Components/PrimitiveComponent.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/UObjectIterator.h"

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
        Hooks::RedirectCall(L"AFortOctopusTowhookAttachableProjectile::OnRep_ReplicatedAttachedInfo -> AFortOctopusVehicle::SetTowhookAttachState",
            Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_SetTowhookAttachStateCall,
            Natives::AFortOctopusTowhookAttachableProjectile_OnRep_ReplicatedAttachedInfo_bComponentByValue
                ? reinterpret_cast<void*>(&SetTowhookAttachStateCallByValue) : reinterpret_cast<void*>(&SetTowhookAttachStateCall));
    }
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
