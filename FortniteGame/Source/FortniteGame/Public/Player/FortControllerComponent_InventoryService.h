#pragma once

#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AController;
class AFortGameStateAthena;
class AFortPlayerController;
class AFortPlayerPawn;
class AFortPlayerStateAthena;
class UCurveTable;
class UFortResourceItemDefinition;

// What an AI's spawner data says of its loot (from 15.00), on its controller's runtime parameters component.
class UFortAthenaAIRuntimeParameters_Inventory : public UObject
{
    DefineUnrealClass(UFortAthenaAIRuntimeParameters_Inventory, FortniteGame)

public:
    DefineUProperty(FName, CurrencyPayoutRowName)
    DefineBitfieldUProperty(bShouldDropCurrencyOnDeath)
    // The row of an FFortAthenaAILootInfoDataTableRow table (AILootOnDeathDataTable).
    DefineUStructProperty(FDataTableRowHandle, LootInfo)
    static bool HasLootInfo() { return StaticClass() && Member_LootInfo.IsAvailable(); }
};

class UFortAthenaAIRuntimeParametersComponent : public UActorComponent
{
    DefineUnrealClass(UFortAthenaAIRuntimeParametersComponent, FortniteGame)

public:
    DefineUProperty(TArray<UObject*>, ExtractedRuntimeParameters)
    static bool HasExtractedRuntimeParameters() { return Member_ExtractedRuntimeParameters.IsAvailable(); }
    // The AI's parameters of a class, taken from its spawner data the first time somebody asks for them. nullptr: it has none.
    UObject* GetOrCreateAIRuntimeParameters(UClass* InParametersClass);
    static void ResolveNatives();
};

// The match's bars. The other members are the server's analytics.
struct FGlobalCurrencyTrackedData
{
    DefineUnrealStruct(FGlobalCurrencyTrackedData, FortniteGame)

    DefineUProperty(int32_t, TotalCurrencyEarnedInMatch)
    static bool HasTotalCurrencyEarnedInMatch() { return Member_TotalCurrencyEarnedInMatch.IsAvailable(); }
};

// The player's bars (from 15.00): the item in the inventory, and the account's balance the backend keeps between matches.
class UFortControllerComponent_InventoryService : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_InventoryService, FortniteGame)
    DefineUFunction(HandlePlacementChanged)
    DefineUFunction(GetDefaultCurrencyPayoutTable)
    DefineUFunction(GetDefaultGlobalCurrencyItemDefinition)

public:
    DefineUStructProperty(FScalableFloat, ShouldDropCurrencyOnDeath)
    // From 15.10.
    DefineUStructProperty(FScalableFloat, NumDeathsThatDropCurrency)
    // Replicated: the match's recap shows the total (15.21 0x2040FC0, read for its MatchCash_TotalEntry). Nothing in the build writes it.
    DefineUStructProperty(FGlobalCurrencyTrackedData, TotalCurrencyEarnedData)

    // Null where the build has no bars, and for the AI's controllers.
    static UFortControllerComponent_InventoryService* GetInventoryServiceComponent(const AFortPlayerController* FortPC);
    static UFortResourceItemDefinition* GetDefaultGlobalCurrencyItemDefinition();
    static UCurveTable* GetDefaultCurrencyPayoutTable();

    // What the player can spend now.
    int32_t GetGlobalCurrencyBalance() const;
    // Core's name: gives (Delta above 0, up to what a player can hold) or takes bars. False, with nothing taken, when the player
    // has fewer than asked for; false as well where none could be given.
    bool ModifyGlobalCurrency(int32_t Delta);
    // Core's name: a payout of the match. A player who is out gets it on their balance only.
    void PayGlobalCurrency(int32_t Payout);
    // A payout of the build's own table (CashPayouts), such as PlayerKill; 0 for a row it doesn't have.
    int32_t GetCurrencyPayoutsValueForRow(FName RowName, float EvalInput = 1.0f) const;

    // The match's place pays bars. Bound by the component's own setup to its player state's PlaceChanged, empty in the build.
    void HandlePlacementChanged(AFortPlayerStateAthena* FortPlayerState, int32_t NewPlacement);
    // The bars an eliminated player or AI leaves where it died, by the row of GetKilledPawnCurrencyPayoutRowName.
    static void GenerateCurrencyOnPawnDeath(AFortPlayerPawn* KilledPawn, const AController* KilledController);

    // The playlist's bars for this match only (from 15.20, competitive modes). Epic's (21.40 0x148D8E5B0) is stripped with its
    // caller, and has a second parameter, a bool of unknown use.
    void GrantTransientMatchStartBonusCurrency(const AFortGameStateAthena& GameState);

    // Core's names from here on. The player's inventory has changed: bars picked up count for the balance the backend keeps.
    void OnInventoryUpdated();
    // The player is leaving: the last balance goes to the backend, then the stash is unlocked.
    void ReleaseGlobalCurrencyStash();

    static void HookNatives();

private:
    // Core's name: whether this death of the component's owner is one that leaves bars. Counts it if so.
    bool TakeDeathThatDropsCurrency() const;
    // Core's name: bars picked up or paid out, not the match start's.
    void OnGlobalCurrencyEarned(int32_t Count);
    static FName GetKilledPawnCurrencyPayoutRowName(const AFortPlayerPawn& KilledPawn);

    DECLARE_FUNCTION(execHandlePlacementChanged);
};
