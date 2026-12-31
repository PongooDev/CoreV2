#include "pch.h"
#include "Building/BuildingItemWeaponUpgradeActor.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortItemDefinition.h"
#include "Log.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerController.h"
#include "UObject/Class.h"
#include "Logging/LogMacros.h"
#include "Weapons/FortWeapon.h"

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

// 16.00: what ConsumeItems asked for the upgrade it is about to give, in its order: wood, metal, brick.
static TArray<int32_t> UpgradeCosts;
static int32_t (*GetUpgradeCost)(ABuildingItemWeaponUpgradeActor* This, const uint8_t* CostTier) = nullptr;

static int32_t GetUpgradeCostCall(ABuildingItemWeaponUpgradeActor* This, const uint8_t* CostTier)
{
    const int32_t Cost = GetUpgradeCost(This, CostTier);
    if (UpgradeCosts.Num() >= 3)
    {
        UpgradeCosts.Empty();
    }
    UpgradeCosts.Add(Cost);
    return Cost;
}

// The four removals ConsumeItems makes before it calls GrantOutput; false when the weapon can't be taken.
static bool TakeUpgradeCosts(ABuildingItemWeaponUpgradeActor* Bench, AFortPlayerController* PlayerController)
{
    const AFortPawn* const Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    const AFortWeapon* const Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    UFortWorldItemDefinition* const WeaponDefinition = Weapon ? reinterpret_cast<UFortWorldItemDefinition*>(static_cast<UFortWeaponItemDefinition*>(Weapon->WeaponData)) : nullptr;
    const TArray<int32_t> Costs = UpgradeCosts;
    UpgradeCosts.Empty();
    if (Costs.Num() != 3 || !WeaponDefinition)
    {
        return false;
    }
    UFortWorldItemDefinition* const Resources[] = { Bench->WoodItem, Bench->MetalItem, Bench->BrickItem };
    for (int32_t Index = 0; Index < Costs.Num(); ++Index)
    {
        if (Resources[Index] && Costs[Index] > 0)
        {
            UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, Resources[Index], Costs[Index], false);
        }
    }
    return UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, WeaponDefinition, 1, false) > 0;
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
    const std::vector<uint8_t*> RemoveCalls = Finder::WeaponUpgradeConsumeItemsRemoveCalls(VTable);
    for (uint8_t* RemoveCall : RemoveCalls)
    {
        Hooks::RedirectCall(L"ABuildingItemWeaponUpgradeActor::ConsumeItems -> UFortKismetLibrary::K2_RemoveItemFromPlayer", RemoveCall, reinterpret_cast<void*>(&UFortKismetLibrary::K2_RemoveItemFromPlayer));
    }
    if (RemoveCalls.empty() && Finder::HasColdPieces())
    {
        const std::vector<uint8_t*> CostCalls = Finder::WeaponUpgradeConsumeItemsCostCalls(VTable);
        // Without what it costs, the upgraded weapon would come on top of the old one.
        if (CostCalls.empty() || !Member_WoodItem.IsAvailable() || !Member_MetalItem.IsAvailable() || !Member_BrickItem.IsAvailable())
        {
            return;
        }
        GetUpgradeCost = reinterpret_cast<decltype(GetUpgradeCost)>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(CostCalls[0]), 1, 5));
        for (uint8_t* const CostCall : CostCalls)
        {
            Hooks::RedirectCall(L"ABuildingItemWeaponUpgradeActor::ConsumeItems' cost", CostCall, reinterpret_cast<void*>(&GetUpgradeCostCall));
        }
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
    if (GetUpgradeCost && !TakeUpgradeCosts(This, PlayerController))
    {
        UE_LOG(LogFortBuilding, Warning, TEXT("Weapon upgrade bench: %s's weapon couldn't be taken, so no upgrade is given"), *GetNameSafe(PlayerController));
        return;
    }
    This->GrantOutput(PlayerController, UpgradedItem);
}
