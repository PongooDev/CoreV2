#include "pch.h"
#include "Building/BuildingItemWeaponUpgradeActor.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortBuilding)

void ABuildingItemWeaponUpgradeActor::GrantOutput(AFortPlayerController* PlayerController, UFortWorldItemDefinition* UpgradedItem)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !PlayerController || !UpgradedItem)
    {
        return;
    }
    // ConsumeItems took the weapon before this; the upgrade goes into the inventory loaded, as the containers' weapons do (#85).
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, UpgradedItem, 1, true, 1, true);
    UE_LOG(LogFortBuilding, Log, TEXT("Weapon upgrade bench: %s gives %s %s"), *GetName(), *PlayerController->GetName(), *UpgradedItem->GetName());
#endif
}

void ABuildingItemWeaponUpgradeActor::HookVTables()
{
#if WITH_SERVER_CODE
    UClass* Class = StaticClass();
    UObject* UpgradeDefault = Class ? Class->GetDefaultObject(false) : nullptr;
    const int32_t GrantOutputIndex = Natives::ABuildingItemCollectorActor_GrantOutputIndex;
    if (!UpgradeDefault || GrantOutputIndex < 0 || Natives::ABuildingItemCollectorActor_ConsumeItemsIndex < 0)
    {
        return;
    }
    void** VTable = *reinterpret_cast<void***>(UpgradeDefault);
    for (uint8_t* RemoveCall : Finder::WeaponUpgradeConsumeItemsRemoveCalls(VTable))
    {
        Hooks::RedirectCall(L"ABuildingItemWeaponUpgradeActor::ConsumeItems -> UFortKismetLibrary::K2_RemoveItemFromPlayer", RemoveCall, reinterpret_cast<void*>(&UFortKismetLibrary::K2_RemoveItemFromPlayer));
    }
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[GrantOutputIndex])))
    {
        UE_LOG(LogFortBuilding, Log, TEXT("ABuildingItemWeaponUpgradeActor::GrantOutput (slot 0x%X) is the build's own"), GrantOutputIndex);
        return;
    }
    Hooks::SwapVTable(L"ABuildingItemWeaponUpgradeActor::GrantOutput", VTable, GrantOutputIndex, reinterpret_cast<void*>(&GrantOutputHK));
#endif
}

// The build's FinishItemSelectionSetup in the bench's vtable.
static void (*BenchFinishItemSelectionSetup)(ABuildingItemWeaponUpgradeActor* This) = nullptr;

void ABuildingItemWeaponUpgradeActor::HookSelectionSetup(int32_t SetupIndex)
{
#if WITH_SERVER_CODE
    UClass* Class = AFortAthenaMapInfo::StaticClass() && AFortAthenaMapInfo::HasWeaponUpgradeMachines() ? StaticClass() : nullptr;
    UObject* UpgradeDefault = Class ? Class->GetDefaultObject(false) : nullptr;
    if (!UpgradeDefault || SetupIndex < 0 || BenchFinishItemSelectionSetup)
    {
        return;
    }
    void** VTable = *reinterpret_cast<void***>(UpgradeDefault);
    BenchFinishItemSelectionSetup = reinterpret_cast<void (*)(ABuildingItemWeaponUpgradeActor*)>(VTable[SetupIndex]);
    Hooks::SwapVTable(L"ABuildingItemWeaponUpgradeActor::FinishItemSelectionSetup", VTable, SetupIndex, reinterpret_cast<void*>(&FinishItemSelectionSetupHK));
#endif
}

void ABuildingItemWeaponUpgradeActor::FinishItemSelectionSetupHK(ABuildingItemWeaponUpgradeActor* This)
{
    BenchFinishItemSelectionSetup(This);
#if WITH_SERVER_CODE
    AFortAthenaMapInfo::RollLateWeaponUpgradeMachine(This);
#endif
}

void ABuildingItemWeaponUpgradeActor::GrantOutputHK(ABuildingItemWeaponUpgradeActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* UpgradedItem)
{
    This->GrantOutput(PlayerController, UpgradedItem);
}
