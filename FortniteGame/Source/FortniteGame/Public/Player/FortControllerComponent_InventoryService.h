#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"

class AFortPlayerController;
class UCurveTable;
class UFortResourceItemDefinition;

// The player's bars (from 15.00): the item in the inventory, and the account's balance the backend keeps between matches.
class UFortControllerComponent_InventoryService : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_InventoryService, FortniteGame)
    DefineUFunction(GetDefaultCurrencyPayoutTable)
    DefineUFunction(GetDefaultGlobalCurrencyItemDefinition)

public:
    // Null where the build has no bars, and for the AI's controllers.
    static UFortControllerComponent_InventoryService* GetInventoryServiceComponent(const AFortPlayerController* FortPC);
    static UFortResourceItemDefinition* GetDefaultGlobalCurrencyItemDefinition();
    static UCurveTable* GetDefaultCurrencyPayoutTable();

    // What the player can spend now.
    int32_t GetGlobalCurrencyBalance() const;
    // Core's name: gives (Delta above 0, up to what a player can hold) or takes bars. False, with nothing taken, when the player
    // has fewer than asked for; false as well where none could be given.
    bool ModifyGlobalCurrency(int32_t Delta);
    // A payout of the build's own table (CashPayouts), such as PlayerKill; 0 for a row it doesn't have.
    int32_t GetCurrencyPayoutsValueForRow(FName RowName, float EvalInput = 0.0f) const;
};
