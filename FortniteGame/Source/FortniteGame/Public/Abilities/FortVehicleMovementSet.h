#pragma once

#include "AttributeSet.h"

// A vehicle's traction, speed and gravity scales (AFortAthenaVehicle::VehicleMovementSet, on its ability system). The physics
// don't read the set but AFortAthenaVehicle::VehicleAttributes, the replicated copy of its values.
class UFortVehicleMovementSet : public UAttributeSet
{
    DefineUnrealClass(UFortVehicleMovementSet, FortniteGame)

public:
    // UAttributeSet's virtual: Attribute's current value is about to become NewValue.
    void PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue);

    // Whether the server's part of PreAttributeChange was found stripped, and is restored.
    static bool HookVTables();

private:
    static inline void (*PreAttributeChangeOG)(UFortVehicleMovementSet* This, const FGameplayAttribute& Attribute, float& NewValue) = nullptr;
    static void PreAttributeChangeHK(UFortVehicleMovementSet* This, const FGameplayAttribute& Attribute, float& NewValue);
};
