#include "pch.h"
#include "FortDagwoodVehicle.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogDagwoodVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogDagwoodVehicle)

float AFortDagwoodVehicle::GetFuel() const
{
    Reflection::FParams Params(FindStaticFunction_GetFuel(), true);
    return Params.Call(const_cast<AFortDagwoodVehicle*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float AFortDagwoodVehicle::GetFuelCapacity() const
{
    Reflection::FParams Params(FindStaticFunction_GetFuelCapacity(), true);
    return Params.Call(const_cast<AFortDagwoodVehicle*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

// The definition whose VehicleActorClass is the car's class. Its spawner loaded it (GetVehicleClass) before it spawned the car, so
// a class that isn't here yet is looked for again.
static const UFortVehicleItemDefinition* FindVehicleItemDefinition(UClass* VehicleClass)
{
    static TMap<UClass*, TWeakObjectPtr<UFortVehicleItemDefinition>> Definitions;
    if (const TWeakObjectPtr<UFortVehicleItemDefinition>* const Known = Definitions.Find(VehicleClass); Known && Known->IsValid())
    {
        return Known->Get();
    }
    for (TObjectIterator<UFortVehicleItemDefinition> It; It; ++It)
    {
        if (It->VehicleActorClass.Get() == VehicleClass)
        {
            Definitions.Add(VehicleClass, TWeakObjectPtr<UFortVehicleItemDefinition>(*It));
            return *It;
        }
    }
    return nullptr;
}

// Rolls the car's fuel between its VehicleFuelSet's MinFuelAtSpawn and MaxFuelAtSpawn (AthenaHeroAttributeData's
// AthenaValet*.Defaults.FortAttributeSet_VehicleFuel rows: 25 to 80). 13.40's body (0x124EFE0) only uses the vehicle.
void UFortDagwoodVehicleManager::OnVehicleSpawned(AFortAthenaVehicle* Vehicle)
{
    Reflection::FParams Params(FindStaticFunction_OnVehicleSpawned(), true);
    Params.Set(L"Vehicle", Vehicle);
    Params.Call(this);
}

// 13.40 (CL-14113327 0x1247C30) starts the car with an empty tank. The manager's OnVehicleSpawned fills it, but nothing in the build
// broadcasts the delegate it is bound to (0x8C37100); Epic likely did where the vehicle spawned. The same for a whole batch
// (OnVehicleSpawnsUpdated) went with the vehicle manager's call in UpdatePlaylistDependentData (0x1F1C4FA, stripped).
void AFortDagwoodVehicle::BeginPlay()
{
    BeginPlayOG(this);
#if WITH_SERVER_CODE
    // Fuel it already has is somebody else's.
    if (Role != ROLE_Authority || GetFuel() > 0.0f)
    {
        return;
    }
    // The definition's Min/MaxPercentWithGas (Default.Valet.*PercentWithGas.*, 100 for every car of 13.40): the share of the spawned
    // cars OnVehicleSpawnsUpdated (0x124F020) gives fuel, here each car's chance.
    if (const UFortVehicleItemDefinition* const Definition = UFortVehicleItemDefinition::HasPercentWithGas() ? FindVehicleItemDefinition(GetClass()) : nullptr)
    {
        const float MinPercent = Definition->MinPercentWithGas.GetValueAtLevel(0.0f) * 0.01f;
        const float MaxPercent = Definition->MaxPercentWithGas.GetValueAtLevel(0.0f) * 0.01f;
        if (FMath::FRand() * (MaxPercent - MinPercent) + MinPercent < FMath::FRand())
        {
            return;
        }
    }
    reinterpret_cast<UFortDagwoodVehicleManager*>(UFortDagwoodVehicleManager::StaticClass()->GetDefaultObject())->OnVehicleSpawned(this);
    UE_LOG(LogDagwoodVehicle, Verbose, TEXT("%s starts with %.1f of %.1f fuel"), *GetName(), GetFuel(), GetFuelCapacity());
#endif
}

void AFortDagwoodVehicle::BeginPlayHK(AFortDagwoodVehicle* This)
{
    This->BeginPlay();
}

// UpdatePassengersLeaning (13.40 0x12530C0; 21.40 0x1446158D0) still finds, on the authority, the riders who lean out to aim, shoot or
// throw, and calls BreakDamageablePart with their seat's SeatToWindowShapeNames (0x1253256): stripped to the shared empty function.
void AFortDagwoodVehicle::BreakDamageablePartCall(AFortDagwoodVehicle* This, const FName& ShapeName)
{
    This->BreakDamageablePart(ShapeName);
}

void AFortDagwoodVehicle::HookCallSites()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    uint8_t* Call = nullptr;
    for (const uintptr_t Ref : Finder::StringRefs(L"STAT_FortDagwoodVehicle_UpdatePassengersLeaning"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        uint8_t* const Site = Function ? Finder::StrippedCallIn(Function, &Finder::IsStubFunction) : nullptr;
        Call = Call ? Call : Site;
    }
    if (!Call)
    {
        UE_LOG(LogDagwoodVehicle, Error, TEXT("Finder: AFortDagwoodVehicle::UpdatePassengersLeaning's stripped BreakDamageablePart not found, a rider who leans out leaves the window whole"));
        return;
    }
    Hooks::RedirectCall(L"AFortDagwoodVehicle::UpdatePassengersLeaning -> BreakDamageablePart", Call, reinterpret_cast<void*>(&BreakDamageablePartCall));
#endif
}

void AFortDagwoodVehicle::HookVTables()
{
#if WITH_SERVER_CODE
    // Each world's UWorld::OnBeforeBeginPlay runs it, after AFortAthenaVehicleSpawner's, which finds the actors' BeginPlay slot.
    UObject* const Default = !BeginPlayOG && StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!Default)
    {
        return;
    }
    if (Natives::AActor_BeginPlayIndex < 0 || !FindStaticFunction_GetFuel() || !FindStaticFunction_GetFuelCapacity() || !UFortDagwoodVehicleManager::HasOnVehicleSpawned())
    {
        UE_LOG(LogDagwoodVehicle, Log, TEXT("Finder: the actors' BeginPlay slot (%d) or the cars' fuel isn't in this build, their tanks stay as they are"), Natives::AActor_BeginPlayIndex);
        return;
    }
    Hooks::SwapVTable(L"AFortDagwoodVehicle::BeginPlay", *reinterpret_cast<void***>(Default), Natives::AActor_BeginPlayIndex, reinterpret_cast<void*>(&BeginPlayHK), reinterpret_cast<void**>(&BeginPlayOG));
#endif
}
