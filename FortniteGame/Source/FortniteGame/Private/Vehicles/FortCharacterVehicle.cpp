#include "pch.h"
#include "Vehicles/FortCharacterVehicle.h"
#include "Finder.h"
#include "Containers/Map.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortPawn.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicle)

// IFortVehicleInterface::GetSeatWeaponComponent's slot in the interface vtable, the one virtual call of its exec
// (10.00 CL-7658179: [rax+300h], slot 96, AFortCharacterVehicle's 0x168F7E0; 10.20 CL-8456527: [rax+308h], slot 97).
static int32_t GetSeatWeaponComponentIndex = -1;
namespace
{

    using FSeatLeftFunction = void (*)(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx);
}

// Each class's own, by its interface vtable (the B.R.U.T.E. overrides both).
static TMap<void**, FSeatLeftFunction> OnExitVehicleOGs;
static TMap<void**, FSeatLeftFunction> HandleSeatChangeOGs;

static int32_t InterfaceSlot(UFunction* Function)
{
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    const std::vector<int32_t> Displacements = Exec ? Finder::DecodedVirtualCallDisplacements(Exec) : std::vector<int32_t>{};
    return Displacements.size() == 1 && Displacements[0] > 0 && Displacements[0] % 8 == 0 ? Displacements[0] / 8 : -1;
}

// 10.00 addresses are CL-7658179's (same code as CL-7704164). The B.R.U.T.E.'s gunner seat gives WID_OstrichShotgunTest2
// (TestMechVehicle_C's FortVehicleAimingWeaponComp, seat 1; Core's EquipVehicleWeapon), and nothing gives it back (#787):
// AFortCharacterVehicle's OnExitVehicle (0x11966B0; the Ostrich's 0x11C1340 calls it) and the interface's own
// HandleSeatChange (0x1697C10; the Ostrich's 0x11C5490 calls it) only play the seat's exit sound, and the seat component's
// seat change (0x14A8810) empties the old seat without OnExitVehicle. The shotgun item stayed in the inventory, so every
// later entry into the gunner seat gave nothing ("the seat's last one ... was never taken back") and the gunner kept their
// own weapon or pickaxe. UnEquipVehicleWeapon (0x129CB90, intact) expects the call after a move into the driver seat too:
// when the pawn has no controller it takes the inventory from the character vehicle's (the driver possesses the vehicle).
void AFortCharacterVehicle::OnExitVehicle(AFortPawn* Pawn, int32_t SeatIdx)
{
    TakeBackSeatWeapon(Pawn, SeatIdx, L"leaves");
}

void AFortCharacterVehicle::HandleSeatChange(AFortPawn* Pawn, int32_t OldSeatIdx)
{
    TakeBackSeatWeapon(Pawn, OldSeatIdx, L"moves out of");
}

void AFortCharacterVehicle::TakeBackSeatWeapon(AFortPawn* Pawn, int32_t SeatIdx, const wchar_t* How)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !Pawn || GetSeatWeaponComponentIndex < 0)
    {
        return;
    }
    const IFortVehicleInterface* const Vehicle = reinterpret_cast<const IFortVehicleInterface*>(reinterpret_cast<uint8_t*>(this) + VehicleInterfaceOffset);
    UFortVehicleSeatWeaponComponent* const WeaponComponent =
        Cast<UFortVehicleSeatWeaponComponent>(CallVirtual<UObject*>(Vehicle, GetSeatWeaponComponentIndex, SeatIdx));
    if (!WeaponComponent)
    {
        return;
    }
    WeaponComponent->OnPawnExitSeat(Vehicle, Pawn, SeatIdx);
    UE_LOG(LogFortVehicle, Log, TEXT("Vehicle weapon: %s %s seat %d of %s; its %s takes back what the seat gave"), *Pawn->GetName(), How, SeatIdx,
        *GetName(), *WeaponComponent->GetName());
#endif
}

void AFortCharacterVehicle::OnExitVehicleHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t SeatIdx)
{
    if (const FSeatLeftFunction* Original = OnExitVehicleOGs.Find(*reinterpret_cast<void***>(This)))
    {
        (*Original)(This, Pawn, SeatIdx);
    }
    reinterpret_cast<AFortCharacterVehicle*>(reinterpret_cast<uint8_t*>(This) - VehicleInterfaceOffset)->OnExitVehicle(Pawn, SeatIdx);
}

void AFortCharacterVehicle::HandleSeatChangeHK(IFortVehicleInterface* This, AFortPawn* Pawn, int32_t OldSeatIdx)
{
    if (const FSeatLeftFunction* Original = HandleSeatChangeOGs.Find(*reinterpret_cast<void***>(This)))
    {
        (*Original)(This, Pawn, OldSeatIdx);
    }
    reinterpret_cast<AFortCharacterVehicle*>(reinterpret_cast<uint8_t*>(This) - VehicleInterfaceOffset)->HandleSeatChange(Pawn, OldSeatIdx);
}

void AFortCharacterVehicle::HookVehicleInterfaceVTables(int32_t ExitIndex)
{
#if WITH_SERVER_CODE
    const int32_t SeatExitSlot = UFortVehicleSeatWeaponComponent::OnPawnExitSeatSlot();
    UClass* const VehicleInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortVehicleInterface");
    // The B.R.U.T.E. (10.00+) is the only character vehicle with a seat weapon.
    if (ExitIndex < 0 || SeatExitSlot < 0 || !StaticClass() || !VehicleInterface || !Natives::UObject_GetInterfaceAddress
        || !FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortCharacterVehicle_Ostrich"))
    {
        return;
    }
    GetSeatWeaponComponentIndex = InterfaceSlot(VehicleInterface->FindFunctionByName(FName(L"GetSeatWeaponComponent", FNAME_Find)));
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    uint8_t* const Interface = Default ? static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(Default, VehicleInterface)) : nullptr;
    if (GetSeatWeaponComponentIndex < 0 || !Interface)
    {
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: AFortCharacterVehicle's IFortVehicleInterface (%s) or its GetSeatWeaponComponent (slot %d) wasn't found, so the B.R.U.T.E.'s gunner seat keeps its weapon in the inventory"),
            (Interface != nullptr) ? TEXT("true") : TEXT("false"), GetSeatWeaponComponentIndex);
        return;
    }
    VehicleInterfaceOffset = Interface - reinterpret_cast<uint8_t*>(Default);
    void** const DefaultVTable = *reinterpret_cast<void***>(Interface);
    const int32_t ChangeSeatIndex = Finder::VehicleHandleSeatChangeSlot(DefaultVTable, ExitIndex);

    int32_t Swapped = 0;
    int32_t Intact = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        uint8_t* const ClassInterface = ClassDefault ? static_cast<uint8_t*>(Natives::UObject_GetInterfaceAddress(ClassDefault, VehicleInterface)) : nullptr;
        void** const VTable = ClassInterface && ClassInterface - reinterpret_cast<uint8_t*>(ClassDefault) == VehicleInterfaceOffset ? *reinterpret_cast<void***>(ClassInterface) : nullptr;
        if (!VTable || OnExitVehicleOGs.Contains(VTable))
        {
            continue;
        }
        void* const ClassExit = VTable[ExitIndex];
        // A class whose own OnExitVehicle still tells the weapon component keeps both.
        if (!ClassExit || ClassExit == reinterpret_cast<void*>(&OnExitVehicleHK) || Finder::ReachesVirtualSlot(reinterpret_cast<uintptr_t>(ClassExit), SeatExitSlot))
        {
            ++Intact;
            continue;
        }
        OnExitVehicleOGs.Add(VTable, reinterpret_cast<FSeatLeftFunction>(ClassExit));
        Hooks::SwapVTable(L"AFortCharacterVehicle::OnExitVehicle", VTable, ExitIndex, reinterpret_cast<void*>(&OnExitVehicleHK));
        void* const ClassChangeSeat = ChangeSeatIndex >= 0 ? VTable[ChangeSeatIndex] : nullptr;
        if (ClassChangeSeat && ClassChangeSeat != reinterpret_cast<void*>(&HandleSeatChangeHK))
        {
            HandleSeatChangeOGs.Add(VTable, reinterpret_cast<FSeatLeftFunction>(ClassChangeSeat));
            Hooks::SwapVTable(L"AFortCharacterVehicle::HandleSeatChange", VTable, ChangeSeatIndex, reinterpret_cast<void*>(&HandleSeatChangeHK));
        }
        ++Swapped;
    }
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: AFortCharacterVehicle's OnExitVehicle (interface slot %d) and seat change (slot %d) don't tell the seat's weapon component: restored in %d interface vtables, %d still do; GetSeatWeaponComponent slot %d"),
        ExitIndex, ChangeSeatIndex, Swapped, Intact, GetSeatWeaponComponentIndex);
#endif
}
