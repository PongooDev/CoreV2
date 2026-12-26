#include "pch.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Engine/CurveTable.h"
#include "FortKismetLibrary.h"
#include "Items/FortInventory.h"
#include "Items/FortItemDefinition.h"
#include "Math/UnrealMathUtility.h"
#include "Player/FortPlayerController.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"

UFortControllerComponent_InventoryService* UFortControllerComponent_InventoryService::GetInventoryServiceComponent(const AFortPlayerController* FortPC)
{
    if (!FortPC || !StaticClass())
    {
        return nullptr;
    }
    const TArray<UActorComponent*> Components = FortPC->GetComponentsByClass(StaticClass());
    return Components.Num() > 0 ? static_cast<UFortControllerComponent_InventoryService*>(Components[0]) : nullptr;
}

UFortResourceItemDefinition* UFortControllerComponent_InventoryService::GetDefaultGlobalCurrencyItemDefinition()
{
    UFunction* const Function = StaticClass() ? FindStaticFunction_GetDefaultGlobalCurrencyItemDefinition() : nullptr;
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UFortResourceItemDefinition*>(L"ReturnValue") : nullptr;
}

UCurveTable* UFortControllerComponent_InventoryService::GetDefaultCurrencyPayoutTable()
{
    UFunction* const Function = StaticClass() ? FindStaticFunction_GetDefaultCurrencyPayoutTable() : nullptr;
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<UCurveTable*>(L"ReturnValue") : nullptr;
}

int32_t UFortControllerComponent_InventoryService::GetGlobalCurrencyBalance() const
{
    const AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
    const UFortResourceItemDefinition* const Currency = GetDefaultGlobalCurrencyItemDefinition();
    return Inventory && Currency ? Inventory->GetItemQuantity(Currency) : 0;
}

bool UFortControllerComponent_InventoryService::ModifyGlobalCurrency(int32_t Delta)
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Controller = Cast<AFortPlayerController>(GetOwner());
    UFortResourceItemDefinition* const Currency = GetDefaultGlobalCurrencyItemDefinition();
    if (!Controller || !static_cast<AFortInventory*>(Controller->WorldInventory) || !Currency || Controller->Role != ROLE_Authority)
    {
        return false;
    }
    const int32_t Balance = GetGlobalCurrencyBalance();
    if (Delta < 0)
    {
        // Forced: the definition's bCanBeDropped is false.
        return Balance >= -Delta && UFortKismetLibrary::K2_RemoveItemFromPlayer(Controller, Currency, -Delta, true) == -Delta;
    }
    // Default.ResourceWadCap: what is above it isn't given, or it would lie on the ground as a second stack.
    const int32_t Given = FMath::Min(Delta, Currency->GetMaxStackSize() - Balance);
    if (Given <= 0)
    {
        return Delta == 0;
    }
    UFortKismetLibrary::K2_GiveItemToPlayer(Controller, Currency, Given, true);
    return GetGlobalCurrencyBalance() > Balance;
#else
    return false;
#endif
}

int32_t UFortControllerComponent_InventoryService::GetCurrencyPayoutsValueForRow(FName RowName, float EvalInput) const
{
    UCurveTable* const Table = GetDefaultCurrencyPayoutTable();
    if (!Table || !FCurveTableRowHandle::StaticStruct())
    {
        return 0;
    }
    // The C++ handle is a reflection shell, so its memory is the build's struct's.
    FStructOnScope RowOnScope(FCurveTableRowHandle::StaticStruct());
    FCurveTableRowHandle& Row = *reinterpret_cast<FCurveTableRowHandle*>(RowOnScope.GetStructMemory());
    Row.CurveTable = Table;
    Row.RowName = RowName;
    float Value = 0.0f;
    return Row.Eval(EvalInput, &Value, L"GetCurrencyPayoutsValueForRow") ? FMath::TruncToInt(Value) : 0;
}
