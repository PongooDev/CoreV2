#pragma once

#include "Vehicles/FortCharacterVehicle.h"

class AActor;
class ABuildingSMActor;
class AFortPickup;
class UFortResourceItemDefinition;
class UPrimitiveComponent;
struct FFortItemEntry;

// The B.R.U.T.E. (TestMechVehicle_C), from 9.20.
class AFortCharacterVehicle_Ostrich : public AFortCharacterVehicle
{
    DefineUnrealClass(AFortCharacterVehicle_Ostrich, FortniteGame)
    DefineUFunction(OnPickupCapsuleBeginOverlap)

public:
    // From 10.00, stripped: what the mech walks over goes to its driver, who shares it with the gunner.
    void OnPickupCapsuleBeginOverlap(UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult);

    // IFortVehicleInterface's (21.40's names), the mech's own and intact from 10.00: the item is split evenly between the
    // riders of the driver's team, what doesn't divide is lost. False, and nothing given, with a single rider.
    bool AttemptSharePickupWithAllSeats(AFortPickup* Pickup);
    bool AttemptShareInventoryWithAllSeats(ABuildingSMActor* BuildingActor, FFortItemEntry* ItemEntry, bool bDestroyed, bool bJustHitWeakspot, UFortResourceItemDefinition* ResourceItemDefinition, uint8_t ResourceType);

    // Redirects OnPickupCapsuleBeginOverlap's exec's call of it, and restores what the two shares call.
    static void HookNatives();

private:
    static void HookVehicleShare();
    static void OnPickupCapsuleBeginOverlapHK(AFortCharacterVehicle_Ostrich* This, UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult);
};
