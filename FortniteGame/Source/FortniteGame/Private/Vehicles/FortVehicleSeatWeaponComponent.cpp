#include "pch.h"
#include "Vehicles/FortVehicleSeatWeaponComponent.h"
#include "Athena/FortAthenaVehicle.h"
#include "Finder.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

#include <format>
#include <string>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortVehicle, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortVehicle)

// IFortVehicleInterface::GetPawnAtSeat's slot in the interface vtable (10.10 CL-7955722: 170, the +0x550 that
// IFortVehicleInterface::execGetPawnAtSeat 0x1FCE2A0 and AFortAthenaVehicle::execGetPawnAtSeat 0x1D8BB70 call).
// The seat weapon component also sits on vehicles that aren't AFortAthenaVehicles: the B.R.U.T.E. (TestMechVehicle_C,
// an AFortCharacterVehicle_Ostrich) has the interface at another offset, and AFortAthenaVehicle's UFunction called on
// it read its +0x3C8 as the interface's vtable (#776).
static int32_t GetPawnAtSeatIndex = -1;
// AFortAthenaVehicle::GetPawnAtSeat, an intact native: the fallback where the interface's isn't reflected (before 9.30).
static UFunction* GetPawnAtSeatFunction = nullptr;

static AFortPawn* GetPawnAtSeat(const IFortVehicleInterface* Vehicle, AActor* VehicleActor, int32_t SeatIdx)
{
    if (GetPawnAtSeatIndex >= 0)
    {
        return Vehicle ? Cast<AFortPawn>(reinterpret_cast<UObject*>(CallVirtual<AFortPlayerPawn*>(Vehicle, GetPawnAtSeatIndex, SeatIdx))) : nullptr;
    }
    if (!VehicleActor || !GetPawnAtSeatFunction || !VehicleActor->IsA(AFortAthenaVehicle::StaticClass()))
    {
        return nullptr;
    }
    Reflection::FParams Params(GetPawnAtSeatFunction, true);
    if (!Params.Set<int32_t>(L"SeatIdx", SeatIdx))
    {
        return nullptr;
    }
    Params.Call(VehicleActor);
    UObject** Result = Params.Get<UObject*>(L"ReturnValue");
    return Result ? Cast<AFortPawn>(*Result) : nullptr;
}

// The one virtual call of IFortVehicleInterface::execGetPawnAtSeat, else -1.
static int32_t GetPawnAtSeatSlot(UFunction* Function)
{
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    const std::vector<int32_t> Displacements = Exec ? Finder::DecodedVirtualCallDisplacements(Exec) : std::vector<int32_t>{};
    return Displacements.size() == 1 && Displacements[0] > 0 && Displacements[0] % 8 == 0 ? Displacements[0] / 8 : -1;
}

TWeakObjectPtr<UFortWorldItem>& FWeaponSeatDefinition::GetVehicleGrantedWeaponItem()
{
    uint8_t* const LastEquipped = reinterpret_cast<uint8_t*>(&GetMember_LastEquippedVehicleWeapon());
    return *reinterpret_cast<TWeakObjectPtr<UFortWorldItem>*>(LastEquipped + sizeof(UFortWeaponItemDefinition*));
}

TWeakObjectPtr<AFortWeapon>& FWeaponSeatDefinition::GetVehicleGrantedWeapon()
{
    uint8_t* const LastEquipped = reinterpret_cast<uint8_t*>(&GetMember_LastEquippedVehicleWeapon());
    return *reinterpret_cast<TWeakObjectPtr<AFortWeapon>*>(LastEquipped + sizeof(UFortWeaponItemDefinition*) + sizeof(FWeakObjectPtr));
}

bool FWeaponSeatDefinition::HasGrantedWeapon()
{
    UScriptStruct* const Struct = StaticStruct();
    return Struct && Member_LastEquippedVehicleWeapon.IsAvailable()
        && Struct->GetStructureSize() == Member_LastEquippedVehicleWeapon.GetOffsetChecked() + static_cast<int32_t>(sizeof(UFortWeaponItemDefinition*) + 2 * sizeof(FWeakObjectPtr));
}

// 9.10's body (CL-6573057 0x1155000) sets ActiveSeatIdx for the seat's definitions and tells the vehicle; the server part
// that equipped the seat's weapon is compiled out: EquipVehicleWeapon's exec (0x1CFBD00) calls the shared empty
// function and nothing else in the image calls it. 9.10 moved the Pirate Cannon's weapons here (FortVehicleAimingWeaponComp
// names ShipCannon_Weapon for seat 0 and ShipCannon_Weapon_InCannon for seat 1), and GA_ShipCannon_Enter no longer
// calls EquipAbilityWeapon, so a player in the cannon kept their pickaxe (#693). OnPawnExitSeat (0x1155090) is intact
// and calls UnEquipVehicleWeapon (0x1160F80), which takes the granted item and weapon back, but AFortAthenaVehicle's
// OnExitVehicle no longer calls it (see AFortAthenaVehicle::OnExitVehicle). UFortVehicleAimingWeaponComp's override
// (0x1154ED0) inlines this body and has no equip either; each class runs its own first.
void UFortVehicleSeatWeaponComponent::OnPawnEnterSeat(const IFortVehicleInterface* Vehicle, int32_t SeatIdx, bool bFlag)
{
    if (const FOnPawnEnterSeatFunction* Original = OnPawnEnterSeatOGs.Find(*reinterpret_cast<void***>(this)))
    {
        (*Original)(this, Vehicle, SeatIdx, bFlag);
    }
#if WITH_SERVER_CODE
    AActor* const VehicleActor = GetOwner();
    if (!VehicleActor || VehicleActor->Role != ROLE_Authority)
    {
        return;
    }
    AFortPawn* const Pawn = GetPawnAtSeat(Vehicle, VehicleActor, SeatIdx);
    TStructArray<FWeaponSeatDefinition>& Definitions = GetMember_WeaponSeatDefinitions();
    // A seat change (AFortPlayerControllerZone::ServerRequestSeatChange_Implementation, 9.10 0x1879780 -> 0x12F6A30; 9.20
    // 0x18F6570 -> 0x1355F70 and the interface's slot 103) empties the old seat and seats the pawn in the new one without
    // OnExitVehicle, so nothing takes the old seat's weapon back. Core's: an empty seat whose weapon is still in this
    // pawn's inventory gets the pawn's OnPawnExitSeat first.
    AFortPlayerController* const PlayerController = Pawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    for (int32_t Index = 0; Inventory && Index < Definitions.Num(); ++Index)
    {
        FWeaponSeatDefinition& Definition = Definitions[Index];
        UFortWorldItem* const Granted = Definition.SeatIndex != SeatIdx ? Definition.GetVehicleGrantedWeaponItem().Get() : nullptr;
        if (Granted && !GetPawnAtSeat(Vehicle, VehicleActor, Definition.SeatIndex) && Inventory->FindWorldItem(Granted->ItemEntry.ItemGuid) == Granted)
        {
            UE_LOG(LogFortVehicle, Log, TEXT("Vehicle weapon: %s moves from seat %d to seat %d; %s takes back what seat %d gave"), *Pawn->GetName(), Definition.SeatIndex, SeatIdx,
                *GetName(), Definition.SeatIndex);
            OnPawnExitSeat(Vehicle, Pawn, Definition.SeatIndex);
        }
    }
    for (int32_t Index = 0; Pawn && Index < Definitions.Num(); ++Index)
    {
        FWeaponSeatDefinition& Definition = Definitions[Index];
        if (Definition.SeatIndex == SeatIdx && Definition.VehicleWeapon)
        {
            // Core's: level 0, the definitions name none.
            EquipVehicleWeapon(Pawn, Definition, 0);
        }
    }
#endif
}

void UFortVehicleSeatWeaponComponent::EquipVehicleWeapon(AFortPawn* FortPawn, FWeaponSeatDefinition& WeaponSeatDefinition, int32_t ItemLevel)
{
#if WITH_SERVER_CODE
    UFortWeaponItemDefinition* const WeaponDefinition = WeaponSeatDefinition.VehicleWeaponOverride ? WeaponSeatDefinition.VehicleWeaponOverride : WeaponSeatDefinition.VehicleWeapon;
    if (!FortPawn || FortPawn->Role != ROLE_Authority || !WeaponDefinition)
    {
        return;
    }
    if (UFortWorldItem* const Granted = WeaponSeatDefinition.GetVehicleGrantedWeaponItem().Get())
    {
        UE_LOG(LogFortVehicle, Warning, TEXT("Vehicle weapon: %s gives %s no %s for seat %d: the seat's last one (%s) was never taken back"), *GetName(),
            *FortPawn->GetName(), *WeaponDefinition->GetName(), WeaponSeatDefinition.SeatIndex, *Granted->GetName());
        return;
    }
    AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(FortPawn->Controller)));
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    UFortWorldItem* const WorldItem = Inventory ? Cast<UFortWorldItem>(WeaponDefinition->CreateTemporaryItemInstanceBP(1, ItemLevel)) : nullptr;
    if (!WorldItem)
    {
        return;
    }

    // As UFortGameplayAbility::EquipAbilityWeapon: the cannon's weapons have no reload and AmmoInfinite, so the item is
    // loaded before it goes into the inventory.
    WorldItem->SetOwningControllerForTemporaryItem(PlayerController);
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    ItemEntry.LoadFullClip();
    Inventory->AddWorldItem(WorldItem);
    WeaponSeatDefinition.GetVehicleGrantedWeaponItem() = TWeakObjectPtr<UFortWorldItem>(WorldItem);

    const FGuid ItemGuid = ItemEntry.ItemGuid;
    AFortWeapon* const Weapon = FortPawn->EquipWeaponDefinition(WeaponDefinition, ItemGuid);
    WeaponSeatDefinition.GetVehicleGrantedWeapon() = TWeakObjectPtr<AFortWeapon>(Weapon);

    // Core's: the weapon's IFortMountedWeaponInterface::SetupCachedHostVehicleRepped, which its AttachWeaponTo (0x1A12A20)
    // calls while it is equipped, is stripped too (the interface's slot 8 is the shared empty function). It would have
    // set the host vehicle and seat the clients read in OnRep_MountedWeaponInfoRepped. They are set here, and the
    // OnRep's own code is run on the server: it hands the weapon to the vehicle (the seat component's CachedWeapon and
    // bWeaponEquipped) and attaches it to the vehicle.
    AFortWeaponRangedForVehicle* const VehicleWeapon = Cast<AFortWeaponRangedForVehicle>(Weapon);
    UFunction* const OnRep = VehicleWeapon ? AFortWeaponRangedForVehicle::FindStaticFunction_OnRep_MountedWeaponInfoRepped() : nullptr;
    if (OnRep)
    {
        FMountedWeaponInfoRepped& Repped = VehicleWeapon->MountedWeaponInfoRepped;
        Repped.HostVehicleCachedActor = GetOwner();
        Repped.HostVehicleSeatIndexCached = WeaponSeatDefinition.SeatIndex;
        Reflection::FParams Params(OnRep, true);
        Params.Call(VehicleWeapon);
    }
    else if (AFortWeaponRangedDualForVehicle* const DualWeapon = Cast<AFortWeaponRangedDualForVehicle>(Weapon))
    {
        // Mounted turrets use the dual class. CL-6922310's interface slot 8 is a stub (0x3528D0), and the dual
        // muzzle routine (0x1A9BC40) uses the cached vehicle and seat to resolve the vehicle's firing socket.
        UFunction* const DualOnRep = AFortWeaponRangedDualForVehicle::FindStaticFunction_OnRep_MountedWeaponInfoRepped();
        if (DualOnRep && FMountedWeaponInfoRepped::HasHostVehicle() && AFortWeaponRangedDualForVehicle::HasMountedWeaponInfoRepped())
        {
            FMountedWeaponInfoRepped& Repped = DualWeapon->MountedWeaponInfoRepped;
            if (!Repped.HostVehicleCachedActor)
            {
                Repped.HostVehicleCachedActor = GetOwner();
                Repped.HostVehicleSeatIndexCached = WeaponSeatDefinition.SeatIndex;
                Reflection::FParams Params(DualOnRep, true);
                Params.Call(DualWeapon);
            }
        }
    }

    UE_LOG(LogFortVehicle, Log, TEXT("Vehicle weapon: %s gives %s %s for seat %d%s"), *GetName(), *FortPawn->GetName(), *WeaponDefinition->GetName(),
        WeaponSeatDefinition.SeatIndex, Weapon ? L"" : L", but the pawn equipped nothing");
#endif
}

// 11.01 (CL-9728272) 0x1401D50: for each of the seat's definitions it stores VehicleWeaponOverride and, with a pawn in the
// seat, logs "Calling UnEquipVehicleWeapon and EquipVehicleWeapon." (DebugVehicleWeaponAttachment), but only
// UnEquipVehicleWeapon (0x1405050, without its ForceEquipValidWeapon) is left. Nothing reads ItemLevel any more.
void UFortVehicleSeatWeaponComponent::SetVehicleSeatWeaponOverride(const IFortVehicleInterface* Vehicle, AFortPawn* Pawn, UFortWeaponItemDefinition* WeaponOverride,
    int32_t SeatIdx, int32_t ItemLevel)
{
#if WITH_SERVER_CODE
    if (!Vehicle || !SetVehicleSeatWeaponOverrideOG)
    {
        return;
    }
    SetVehicleSeatWeaponOverrideOG(this, Vehicle, Pawn, WeaponOverride, SeatIdx, ItemLevel);
    TStructArray<FWeaponSeatDefinition>& Definitions = GetMember_WeaponSeatDefinitions();
    for (int32_t Index = 0; Pawn && Index < Definitions.Num(); ++Index)
    {
        FWeaponSeatDefinition& Definition = Definitions[Index];
        if (Definition.SeatIndex == SeatIdx)
        {
            EquipVehicleWeapon(Pawn, Definition, ItemLevel);
        }
    }
#endif
}

void UFortVehicleSeatWeaponComponent::OnPawnExitSeat(const IFortVehicleInterface* Vehicle, AFortPawn* Pawn, int32_t SeatIdx)
{
    if (OnPawnExitSeatSlot() >= 0)
    {
        CallVirtual<void>(this, OnPawnExitSeatSlot(), Vehicle, Pawn, SeatIdx);
    }
}

bool UFortVehicleSeatWeaponComponent::HasGrantedWeapon(int32_t SeatIdx)
{
    if (!FWeaponSeatDefinition::HasGrantedWeapon())
    {
        return false;
    }
    TStructArray<FWeaponSeatDefinition>& Definitions = GetMember_WeaponSeatDefinitions();
    for (int32_t Index = 0; Index < Definitions.Num(); ++Index)
    {
        if (Definitions[Index].SeatIndex == SeatIdx && Definitions[Index].GetVehicleGrantedWeaponItem().Get())
        {
            return true;
        }
    }
    return false;
}

void UFortVehicleSeatWeaponComponent::OnPawnEnterSeatHK(UFortVehicleSeatWeaponComponent* This, const IFortVehicleInterface* Vehicle, int32_t SeatIdx, bool bFlag)
{
    This->OnPawnEnterSeat(Vehicle, SeatIdx, bFlag);
}

void UFortVehicleSeatWeaponComponent::HookVTables()
{
#if WITH_SERVER_CODE
    // Only where EquipVehicleWeapon is reflected (9.10+) and its exec ends in a stub: 9.00 and 9.01 have the component
    // without it, and their cannon gives its weapons from GA_ShipCannon_Enter (EquipAbilityWeapon).
    UFunction* const Equip = StaticClass() ? FindStaticFunction_EquipVehicleWeapon() : nullptr;
    const uintptr_t Exec = Equip ? reinterpret_cast<uintptr_t>(Equip->GetNativeFunc()) : 0;
    bool bExecCallsStub = Finder::ExecHasNoBody(Equip);
    for (const auto& [Site, Target] : Exec ? Finder::DecodedDirectCalls(Exec) : std::vector<std::pair<uintptr_t, uintptr_t>>{})
    {
        bExecCallsStub = bExecCallsStub || Finder::IsStubFunction(Target);
    }
    if (!bExecCallsStub)
    {
        if (Equip)
        {
            UE_LOG(LogFortVehicle, Log, TEXT("Finder: UFortVehicleSeatWeaponComponent::EquipVehicleWeapon is native in this build"));
        }
        return;
    }
    UClass* const VehicleClass = AFortAthenaVehicle::StaticClass();
    GetPawnAtSeatFunction = VehicleClass ? VehicleClass->FindFunctionByName(FName(L"GetPawnAtSeat", FNAME_Find)) : nullptr;
    // The interface's UFunction is reflected from 9.30; 9.10-9.21 keep AFortAthenaVehicle's UFunction.
    UClass* const VehicleInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortVehicleInterface");
    GetPawnAtSeatIndex = GetPawnAtSeatSlot(VehicleInterface ? VehicleInterface->FindFunctionByName(FName(L"GetPawnAtSeat", FNAME_Find)) : nullptr);
    const int32_t Index = FWeaponSeatDefinition::HasGrantedWeapon() && Member_ActiveSeatIdx.IsAvailable()
        ? Finder::VehicleSeatWeaponOnPawnEnterSeatSlot(Member_WeaponSeatDefinitions.GetOffsetChecked(), Member_ActiveSeatIdx.GetOffsetChecked())
        : -1;
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    void** const DefaultVTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    if ((!GetPawnAtSeatFunction && GetPawnAtSeatIndex < 0) || Index < 0 || !DefaultVTable)
    {
        UE_LOG(LogFortVehicle, Error, TEXT("Finder: UFortVehicleSeatWeaponComponent::EquipVehicleWeapon is stripped and OnPawnEnterSeat (slot %d) or GetPawnAtSeat (%s) wasn't found, so vehicle seats give no weapon"),
            Index, (GetPawnAtSeatFunction != nullptr) ? TEXT("true") : TEXT("false"));
        return;
    }

    int32_t Swapped = 0;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        void* const ClassEnter = VTable ? VTable[Index] : nullptr;
        if (ClassEnter && ClassEnter != reinterpret_cast<void*>(&OnPawnEnterSeatHK) && !OnPawnEnterSeatOGs.Contains(VTable))
        {
            OnPawnEnterSeatOGs.Add(VTable, reinterpret_cast<FOnPawnEnterSeatFunction>(ClassEnter));
            Hooks::SwapVTable(L"UFortVehicleSeatWeaponComponent::OnPawnEnterSeat", VTable, Index, reinterpret_cast<void*>(&OnPawnEnterSeatHK));
            ++Swapped;
        }
    }
    OnPawnEnterSeatIndex = Index;
    const uintptr_t SetOverride = Finder::VehicleSeatWeaponSetOverride(OnPawnExitSeatSlot(), Member_WeaponSeatDefinitions.GetOffsetChecked());
    SetVehicleSeatWeaponOverrideOG = reinterpret_cast<FSetVehicleSeatWeaponOverrideFunction>(SetOverride);
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: UFortVehicleSeatWeaponComponent::SetVehicleSeatWeaponOverride %s"), SetOverride ? *FString::Printf(TEXT("at 0x%llX"), static_cast<uint64_t>(SetOverride - Finder::ImageBase())) : TEXT("none"));
    UE_LOG(LogFortVehicle, Log, TEXT("Finder: UFortVehicleSeatWeaponComponent::EquipVehicleWeapon is stripped: OnPawnEnterSeat (slot 0x%X) equips the seat's weapon after the build's, in %d vtables; IFortVehicleInterface::GetPawnAtSeat slot %d"),
        Index, Swapped, GetPawnAtSeatIndex);
#endif
}
