#pragma once

#include "Components/ActorComponent.h"
#include "FortGameModeZone.h"
#include "GameplayTagContainer.h"
#include "Items/FortItem.h"
#include "Reflection.h"
#include "StructArray.h"
#include "Templates/SubclassOf.h"

class AFortPickup;
class AFortPlayerController;

struct ECraftingObjectState
{
    DefineUnrealEnum(ECraftingObjectState, CraftingRuntime)
    DefineUEnumValue(Idle)
    DefineUEnumValue(Crafting)
    DefineUEnumValue(Ready)
    DefineUEnumValue(OverCrafting)
    DefineUEnumValue(Resetting)
};

struct FCraftingObjectRepStateData
{
    DefineUnrealStruct(FCraftingObjectRepStateData, CraftingRuntime)
    DefineUProperty(uint8_t, CraftingObjectState)
};

// 16.00: what crafts, on each player controller (the Crafting game feature's PlayerCraftingComponent). Its states, their
// timer, the taking of the ingredients and the owner's ability are whole; what the requests call and the giving are not.
class UCraftingObjectComponent : public UActorComponent
{
    DefineUnrealClass(UCraftingObjectComponent, CraftingRuntime)
    DefineUFunction(OnRep_CraftingObjectRepStateData)
    DefineUFunction(HandlePickupCraftingItemPickedUp)

public:
    DefineUStructProperty(FCraftingObjectRepStateData, CraftingObjectRepStateData)
    DefineUProperty(FName, CraftingFormulaRow)
    DefineUProperty(TWeakObjectPtr<AFortPlayerController>, CraftingInstigator)
    DefineUStructArrayProperty(FFortItemEntry, IngredientItems)
    DefineUStructArrayProperty(FItemAndCount, CraftingResults)
    DefineUProperty(FGameplayTag, CraftingObjectTag)
    DefineBitfieldUProperty(bGiveIngredientsToCraftingObject)
    DefineBitfieldUProperty(bGiveIngredientsToInstigator)
    DefineBitfieldUProperty(bGiveToCraftingObject)
    DefineBitfieldUProperty(bGiveResultToInstigator)
    DefineUProperty(FGameplayTagContainer, CraftingFailedTags)
    // The pickup a craft waits for, and one that is in the craft itself: what the formula leaves of it is given back.
    DefineUProperty(AFortPickup*, PendingPickupCraftingItem)
    DefineUProperty(FName, PendingPickupCraftingFormula)
    DefineUStructProperty(FFortItemEntry, PendingPickupCraftingItemEntry)
    DefineUProperty(int32_t, PendingPickupHeldCount)

    static bool IsAvailable();

    ECraftingObjectState GetCraftingObjectState() const;
    // The build's own: takes the ingredients (or waits with it to the end) and goes to Crafting.
    void StartCrafting(AFortPlayerController* Instigator, const FName& FormulaRow);
    void PickupItemAndStartCrafting(AFortPlayerController* Instigator, AFortPickup* Pickup, const FName& FormulaRow);
    void CancelCrafting();
    void ClaimCraftingResults();

    static void HookCallSites();

private:
    void GiveCraftingResults();
    void GiveCraftingIngredients();
    void UpdateQuestManager(const TWeakObjectPtr<AFortPlayerController>& Instigator, const FGameplayTagContainer& ResultTags) const;

    static void GiveCraftingResultsHK(UCraftingObjectComponent* This);
    static void GiveCraftingIngredientsHK(UCraftingObjectComponent* This);
    static inline void (*GiveCraftingResultsOG)(UCraftingObjectComponent* This) = nullptr;
    static inline void (*GiveCraftingIngredientsOG)(UCraftingObjectComponent* This) = nullptr;
};
