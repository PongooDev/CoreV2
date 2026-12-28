#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "Reflection.h"

class AController;
class AFortPlayerControllerAthena;

// Air Royale from 15.10 on (GooseModifierDefinition's Mutator_ItemPromotion): everyone starts with a Common assault rifle,
// pistol and SMG, keeps them, and comes back from an elimination with a better one.
class AFortAthenaMutator_ItemPromotion : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_ItemPromotion, FortniteGame)

public:
    DefineUProperty(UDataTable*, UpgradeTable)
    DefineUProperty(uint8_t, HighestUpgradeTier)
    DefineUProperty(FGameplayTagContainer, ValidWeaponTags)
    DefineUStructProperty(FScalableFloat, bPromoteAllItemsOnRespawn)

    static bool IsAvailable()
    {
        return StaticClass() && Member_UpgradeTable.IsAvailable() && Member_HighestUpgradeTier.IsAvailable() && Member_ValidWeaponTags.IsAvailable() && Member_bPromoteAllItemsOnRespawn.IsAvailable();
    }

    // The slot of FortGameModeAthena_HandleRespawnPlayerAfterDeath, which AFortAthenaMutator_Nitrogen's finder reads from its
    // own override. 15.10's class has the base's (slot 0xFF returns 0), 21.40's an override that is stripped as well.
    static void HookVTables(int32_t HandleRespawnPlayerAfterDeathSlot);

private:
    // RespawnPlayerAfterDeath (15.10 0x2174390) asks every mutator before it restarts the player, so there is no pawn yet.
    static uint8_t FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_ItemPromotion* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving);

    void PromoteItems(AFortPlayerControllerAthena* PlayerController);
};
