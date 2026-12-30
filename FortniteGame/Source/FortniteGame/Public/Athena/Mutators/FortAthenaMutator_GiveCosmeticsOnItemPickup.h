#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "GameplayEffect.h"
#include "Reflection.h"

class AFortPickup;
class UAthenaGadgetItemDefinition;
class UAthenaPickaxeItemDefinition;

// What picking an item up makes its taker wear. Also has a GameplayCueTag, empty in the one mutator there is.
struct FCosmeticsToApplyOnItemPickupData
{
    DefineUnrealStruct(FCosmeticsToApplyOnItemPickupData, FortniteGame)
    DefineUStructProperty(FScalableFloat, bEnabled)
    DefineUProperty(UAthenaGadgetItemDefinition*, GadgetItemDefinition)
    DefineUProperty(UAthenaPickaxeItemDefinition*, PickaxeItemDefinition)
    static bool IsAvailable() { return Member_bEnabled.IsAvailable() && Member_GadgetItemDefinition.IsAvailable() && Member_PickaxeItemDefinition.IsAvailable(); }
};

// 15.20's The Floor is Lava tournament (Mutator_Melt_Tournament_GiveCosmeticsOnItemPickup_C): who takes the mode's bucket
// (WID_Athena_Bucket_Nice) wears its outfit, a gadget with character parts, and its pickaxe. The build keeps the data alone:
// the class overrides nothing but its destructor.
class AFortAthenaMutator_GiveCosmeticsOnItemPickup : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_GiveCosmeticsOnItemPickup, FortniteGame)

public:
    // TMap<UFortItemDefinition*, FCosmeticsToApplyOnItemPickupData>
    DefineUProperty(FScriptMap, PickupToSkinDataMap)

    // Stripped. Best guess for the slot: the one a mutator hears of an item a player has taken by. Returns EFortMutatorReturnValue.
    uint8_t FortGameStateAthena_OnPickupPostGivenToPlayer(AController* Controller, AFortPickup* Pickup);

    static void HookVTables();

private:
    static uint8_t FortGameStateAthena_OnPickupPostGivenToPlayerHK(AFortAthenaMutator_GiveCosmeticsOnItemPickup* This, AController* Controller, AFortPickup* Pickup);
};
