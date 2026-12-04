#pragma once

#include "Vehicles/FortCharacterVehicle.h"

class AActor;
class UPrimitiveComponent;

// The B.R.U.T.E. (TestMechVehicle_C), from 9.20.
class AFortCharacterVehicle_Ostrich : public AFortCharacterVehicle
{
    DefineUnrealClass(AFortCharacterVehicle_Ostrich, FortniteGame)
    DefineUFunction(OnPickupCapsuleBeginOverlap)

public:
    // From 10.00, stripped: what the mech walks over goes to its driver.
    void OnPickupCapsuleBeginOverlap(UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult);

    // Redirects the exec's call of it.
    static void HookNatives();

private:
    static void OnPickupCapsuleBeginOverlapHK(AFortCharacterVehicle_Ostrich* This, UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult);
};
