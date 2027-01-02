#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "Math/Vector.h"
#include "Templates/SubclassOf.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UPrimitiveComponent;

// Where the Baller's towhook is attached, as it replicates: the component and the point and normal in its body's space
// (FVector_NetQuantize100s; 8.00 and 8.20: 0x20 bytes).
struct FNetTowhookAttachState
{
    DefineUnrealStruct(FNetTowhookAttachState, FortniteGame)

public:
    UPrimitiveComponent* Component = nullptr;
    FVector LocalLocation;
    FVector LocalNormal;
};
static_assert(sizeof(FNetTowhookAttachState) == 0x20);

// The Baller's numbers (VehicleConfigsOctopus_C, whose class default object the vehicle reads).
class UFortOctopusVehicleConfigs : public UFortPhysicsVehicleConfigs
{
    DefineUnrealClass(UFortOctopusVehicleConfigs, FortniteGame)

public:
    DefineUProperty(float, MinBuildingDamage)
    DefineUProperty(float, MaxBuildingDamage)
    DefineUProperty(float, MinBuildingDamageSpeedKmh)
    DefineUProperty(float, MaxBuildingDamageSpeedKmh)
    DefineUProperty(float, MinBuildingDamageWhileBoosting)
    DefineUProperty(float, MaxBuildingDamageWhileBoosting)
    DefineUProperty(float, MinBuildingDamageSpeedWhileBoostingKmh)
    DefineUProperty(float, MaxBuildingDamageSpeedWhileBoostingKmh)
    static bool HasBuildingDamage()
    {
        return StaticClass() && Member_MinBuildingDamage.IsAvailable() && Member_MaxBuildingDamage.IsAvailable() && Member_MinBuildingDamageSpeedKmh.IsAvailable()
            && Member_MaxBuildingDamageSpeedKmh.IsAvailable() && Member_MinBuildingDamageWhileBoosting.IsAvailable() && Member_MaxBuildingDamageWhileBoosting.IsAvailable()
            && Member_MinBuildingDamageSpeedWhileBoostingKmh.IsAvailable() && Member_MaxBuildingDamageSpeedWhileBoostingKmh.IsAvailable();
    }
};

// Battle Royale's Baller (8.10; OctopusVehicle_C). Its towhook is an AFortOctopusTowhookAttachableProjectile the
// vehicle's weapon fires; the vehicle's towhook model pulls it towards ReplicatedAttachState once that is set.
class AFortOctopusVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortOctopusVehicle, FortniteGame)
    DefineUFunction(ServerSetTowhookAttachState)
    DefineUFunction(ServerUpdateTowhook)
    DefineUFunction(OnRep_NetTowhookAimDir)
    // FVector_NetQuantizeNormal (an FVector).
    DefineUProperty(FVector, NetTowhookAimDir)
    DefineUProperty(TSubclassOf<UFortOctopusVehicleConfigs>, FortOctopusVehicleConfigsClass)
    static bool HasConfigsClass() { return Member_FortOctopusVehicleConfigsClass.IsAvailable(); }

public:
    // The towhook has hit Component at WorldLocation (WorldNormal): attach the vehicle there.
    void SetTowhookAttachState(const TWeakObjectPtr<UPrimitiveComponent>& Component, const FVector& WorldLocation, const FVector& WorldNormal);
    void ServerSetTowhookAttachState(const FNetTowhookAttachState& InTowhookAttachState);

    // Restored (stripped from 8.10 on, see the .cpp): the driver's towhook aim, for the other players' Ballers.
    void ServerUpdateTowhook_Implementation(const FVector& InNetTowhookAimDir);
    void OnRep_NetTowhookAimDir();

    // Restored (cut from the end of DispatchPhysicsCollisionHit, see the .cpp): what the vehicle does to a building it hits.
    void DamageBuilding(AActor* Building, float IncomingSpeedKmh);

    static void HookCallSites();
    static void HookDispatchPhysicsCollisionHit();
    static void HookVTables();

private:
    static void OnHitCall(AFortOctopusVehicle* This, const FVector& Location, const FVector& Normal, float SpeedKmh, AActor* OtherActor);
    static void ServerUpdateTowhook_ImplementationHK(AFortOctopusVehicle* This, const FVector& InNetTowhookAimDir);
    static void SetTowhookAttachStateCall(AFortOctopusVehicle* This, const TWeakObjectPtr<UPrimitiveComponent>& Component, const FVector& WorldLocation, const FVector& WorldNormal);
    // 12.00 on: the projectile passes the TWeakObjectPtr by value (in rdx), not by reference.
    static void SetTowhookAttachStateCallByValue(AFortOctopusVehicle* This, TWeakObjectPtr<UPrimitiveComponent> Component, const FVector& WorldLocation, const FVector& WorldNormal);
    // 16.00: the check before the attach, which is gone.
    static void HookTowhookCheck();
    static bool CanAttachTowhookCall(AFortOctopusVehicle* This, UPrimitiveComponent* Component);
    static void TowhookOnRepSuperCall(void* Projectile);
};
