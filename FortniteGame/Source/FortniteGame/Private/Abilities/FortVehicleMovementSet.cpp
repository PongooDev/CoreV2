#include "pch.h"
#include "Abilities/FortVehicleMovementSet.h"
#include "Athena/FortAthenaVehicle.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicleMovementSet, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicleMovementSet)

// All the build keeps is the jump to UFortAttributeSet's body (14.10 slot 0x50 0x2220120 -> 0x21DAB60; 14.20 0x227E520; 21.40's
// is the same 5 bytes). The vehicle's VehicleAttributes then has no writer but the constructor, which makes every scale 1, and it
// is what the server's physics read (14.10 0x1F45E63, 0x1F58871) and what the clients copy into their own set
// (OnRep_VehicleAttributes 0x1F65B60). So an effect on a vehicle, as GE_SurfaceChange_Ice_Vehicles, changed nothing.
// Every effect that changes the set reaches the physics now. Known on 14.10, all of them ice: GE_SurfaceChange_Ice_Vehicles,
// GE_SurfaceChange_Ice_OctopusVehicle and the chiller's GE_IceGrenade_LowFriction_Vehicle_Athena (ControlResistance too).
void UFortVehicleMovementSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
    PreAttributeChangeOG(this, Attribute, NewValue);
#if WITH_SERVER_CODE
    // The set is the vehicle's own subobject.
    AFortAthenaVehicle* const Vehicle = Cast<AFortAthenaVehicle>(GetOuter());
    const UProperty* const Property = Attribute.GetUProperty();
    if (Vehicle && Property && Vehicle->Role == ROLE_Authority)
    {
        Vehicle->SetVehicleAttribute(Property->GetFName(), NewValue);
    }
#endif
}

void UFortVehicleMovementSet::PreAttributeChangeHK(UFortVehicleMovementSet* This, const FGameplayAttribute& Attribute, float& NewValue)
{
    This->PreAttributeChange(Attribute, NewValue);
}

bool UFortVehicleMovementSet::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* const ParentClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortAttributeSet");
    UObject* const Default = StaticClass() && AFortAthenaVehicle::HasVehicleAttributes() ? StaticClass()->GetDefaultObject(false) : nullptr;
    UObject* const ParentDefault = ParentClass ? ParentClass->GetDefaultObject(false) : nullptr;
    if (!Default || !ParentDefault)
    {
        return false;
    }
    void** const VTable = *reinterpret_cast<void***>(Default);
    const int32_t Index = Finder::VehicleMovementSetPreAttributeChangeSlot(VTable, *reinterpret_cast<void***>(ParentDefault));
    if (Index < 0)
    {
        UE_LOG(LogFortVehicleMovementSet, Log, TEXT("Finder: UFortVehicleMovementSet::PreAttributeChange is not stripped, or was not found"));
        return false;
    }
    PreAttributeChangeOG = reinterpret_cast<decltype(PreAttributeChangeOG)>(VTable[Index]);
    Hooks::SwapVTable(L"UFortVehicleMovementSet::PreAttributeChange", VTable, Index, reinterpret_cast<void*>(&PreAttributeChangeHK));
    UE_LOG(LogFortVehicleMovementSet, Log, TEXT("Finder: UFortVehicleMovementSet::PreAttributeChange slot 0x%X is stripped, restored"), Index);
    return true;
#else
    return false;
#endif
}
