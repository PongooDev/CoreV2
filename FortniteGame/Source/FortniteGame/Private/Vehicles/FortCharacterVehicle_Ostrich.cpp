#include "pch.h"
#include "Vehicles/FortCharacterVehicle_Ostrich.h"
#include "Building/BuildingSMActor.h"
#include "Finder.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicle)

// Addresses are 11.01's (CL-9728272). The mech's own capsule is an ECC_Vehicle, which the pickups' collision profile
// (FortPickup) ignores, so AFortPlayerPawn::OnCapsuleBeginOverlap never hears of a pickup. On the server its
// PostInitializeComponents (0x12F18C0) gives it a second capsule of the same size for that, PickupCapsuleComponent: a Pawn
// that only overlaps PhysicsBody, the pickups' channel, and binds this function to it. The pickup's touch capsule only
// overlaps on the server for what AFortPickup::IsAllowedToAutoPickUpItemOnServer allows (0x186F740): ammo, traps, resources
// and consumables, so those are what the mech took. The materials a stomp or dash harvested (until v10.20) don't come this way.
void AFortCharacterVehicle_Ostrich::OnPickupCapsuleBeginOverlap(UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult)
{
#if WITH_SERVER_CODE
    AFortPickup* Pickup = Role == ROLE_Authority ? Cast<AFortPickup>(OtherActor) : nullptr;
    if (!Pickup || Pickup->IsPendingKill() || static_cast<AFortPawn*>(Pickup->PawnWhoDroppedPickup) == this)
    {
        return;
    }
    static IConsoleVariable* AutoResourceGathering = IConsoleManager::Get().FindConsoleVariable(L"Athena.AutoResourceGathering");
    if (AutoResourceGathering && AutoResourceGathering->GetInt() == 0)
    {
        return;
    }
    // Best guess, the body is gone from every build: the driver takes it. They possess the mech, so its inventory owner is
    // theirs, where the arriving pickup goes (0x185B530); their own pawn has no controller meanwhile. With only a gunner in
    // it nobody takes anything. As the pawn's own overlap does for a pawn in a vehicle (0x1AE64F0), it asks neither
    // CanPerformAction(InteractUse) nor whether the mech moves.
    AFortPlayerController* Driver = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Controller)));
    const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    const UFortItemDefinition* ItemDefinition = Entry.ItemDefinition;
    if (!Driver || !ItemDefinition || !Pickup->IsAllowedToAutoPickUpItemOnServer(Driver))
    {
        return;
    }
    if (!Pickup->CanInteractFromVehicle(this, Driver))
    {
        static int32_t Refusals = 0;
        if (Refusals < 20)
        {
            ++Refusals;
            UE_LOG(LogFortVehicle, Log, TEXT("OnPickupCapsuleBeginOverlap: %s leaves %d %s: already taken, not the driver's, or they have no room"), *GetName(), static_cast<int32_t>(Entry.Count),
                *ItemDefinition->GetName());
        }
        return;
    }
    UE_LOG(LogFortVehicle, Log, TEXT("OnPickupCapsuleBeginOverlap: %s picks up %d %s for its driver %s"), *GetName(), static_cast<int32_t>(Entry.Count), *ItemDefinition->GetName(),
        *Driver->GetName());
    Pickup->SetPickupTarget(this, Pickup->GetFlyTime(), FVector(0.0f, 0.0f, 1.0f), true);
#endif
}

void AFortCharacterVehicle_Ostrich::OnPickupCapsuleBeginOverlapHK(AFortCharacterVehicle_Ostrich* This, UPrimitiveComponent* OverlappedComp, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32_t OtherBodyIndex, bool bFromSweep, const void* SweepResult)
{
    // The linker folded its exec with AFortRemoteControlledPawnAthena::BeginCapsuleOverlap's, the Guided Missile's, which is
    // stripped too (11.11 CL-10082788 0x1F62530, 11.20 CL-10297577 0x2048010).
    if (reinterpret_cast<UObject*>(This)->IsA(StaticClass()))
    {
        This->OnPickupCapsuleBeginOverlap(OverlappedComp, OtherActor, OtherComp, OtherBodyIndex, bFromSweep, SweepResult);
    }
}

static void* GetVehicleInterface(UObject* Vehicle)
{
    static UClass* const VehicleInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortVehicleInterface");
    return Vehicle && VehicleInterface && Natives::UObject_GetInterfaceAddress ? Natives::UObject_GetInterfaceAddress(Vehicle, VehicleInterface) : nullptr;
}

// One of an item can't be split: the share would leave none of it (10.40 0x11B5CD0 removes Count - Count / Riders, and a
// pickup left with nothing destroys itself), so Core doesn't ask then and the driver gets it.
bool AFortCharacterVehicle_Ostrich::AttemptSharePickupWithAllSeats(AFortPickup* Pickup)
{
    const int32_t Index = Natives::IFortVehicleInterface_AttemptSharePickupWithAllSeatsIndex;
    const FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    void* const Vehicle = Index >= 0 && Entry.Count > 1 ? GetVehicleInterface(this) : nullptr;
    return Vehicle && CallVirtual<bool>(Vehicle, Index, Pickup);
}

bool AFortCharacterVehicle_Ostrich::AttemptShareInventoryWithAllSeats(ABuildingSMActor* BuildingActor, FFortItemEntry* ItemEntry, bool bDestroyed, bool bJustHitWeakspot, UFortResourceItemDefinition* ResourceItemDefinition, uint8_t ResourceType)
{
    const int32_t Index = Natives::IFortVehicleInterface_AttemptShareInventoryWithAllSeatsIndex;
    void* const Vehicle = Index >= 0 && ItemEntry->Count > 1 ? GetVehicleInterface(this) : nullptr;
    // The build only hands its three flags on to the building's give, which is Core's: what they mean is Core's choice.
    return Vehicle && CallVirtual<bool>(Vehicle, Index, BuildingActor, ItemEntry, bDestroyed, bJustHitWeakspot, false, ResourceItemDefinition, ResourceType);
}

void AFortCharacterVehicle_Ostrich::HookVehicleShare()
{
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void* const Interface = GetVehicleInterface(Default);
    if (!Interface || !Finder::ResolveVehicleShareLive(*static_cast<void***>(Interface)))
    {
        UE_LOG(LogFortVehicle, Log, TEXT("Finder: the B.R.U.T.E.'s AttemptSharePickupWithAllSeats wasn't found, its driver keeps what it picks up"));
        return;
    }
    AFortPickup::HookGivePickupToOwner();
    if (uint8_t* const Call = Natives::AFortCharacterVehicle_Ostrich_GiveResourcesCall)
    {
        Hooks::RedirectCall(L"AFortCharacterVehicle_Ostrich::AttemptShareInventoryWithAllSeats -> the building's give", Call, reinterpret_cast<void*>(&ABuildingSMActor::GiveResourcesToPlayerHK));
    }
}

void AFortCharacterVehicle_Ostrich::HookNatives()
{
#if WITH_SERVER_CODE
    // The exec steps its six parameters and calls the shared empty function: 10.00 CL-7704164 0x1D3AA10, 10.31 0x1DBA010,
    // 10.40 0x1D9ECB0, 11.00 0x1F25BC0, 11.01 0x1F26C10, 11.10 0x1F5E4C0. 9.20 to 9.41's mech has neither it nor the capsule.
    UFunction* Function = StaticClass() ? FindStaticFunction_OnPickupCapsuleBeginOverlap() : nullptr;
    if (!Function)
    {
        return;
    }
    uint8_t* NativeCall = Finder::ImplementationCall(Function);
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    if (!Native || !Finder::IsStubFunction(Native))
    {
        UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortCharacterVehicle_Ostrich::OnPickupCapsuleBeginOverlap isn't the stub Core restores (+0x%llX)"), Native ? Native - Finder::ImageBase() : 0);
        return;
    }
    if ((!Natives::AFortPickup_SetPickupTarget && !Finder::ResolvePickupGiveLive()) || !Finder::ResolvePickupCanInteractLive(AFortPickup::PickedUpOffset()))
    {
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: the B.R.U.T.E. picks nothing up: AFortPickup's SetPickupTarget or CanInteract wasn't found"));
        return;
    }
    Finder::PickupCanInteractAllowsNoPawn();
    HookVehicleShare();
    Hooks::RedirectCall(L"AFortCharacterVehicle_Ostrich::OnPickupCapsuleBeginOverlap", NativeCall, reinterpret_cast<void*>(&OnPickupCapsuleBeginOverlapHK));
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortCharacterVehicle_Ostrich::OnPickupCapsuleBeginOverlap is stripped, restored at its exec's call (+0x%llX)"), reinterpret_cast<uintptr_t>(NativeCall) - Finder::ImageBase());
#endif
}
