#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "Reflection.h"

class AController;
class AFortPlayerControllerAthena;
class UFortWeaponItemDefinition;
class UFortWorldItem;

// Air Royale from 15.10 on (GooseModifierDefinition's Mutator_ItemPromotion): everyone starts with a Common assault rifle,
// pistol and SMG, keeps them, and comes back from an elimination with a better one. 16.20's Comeback (Playlist_Rebirth_*) has
// it with AFortAthenaMutator_Rebirth.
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
    // own override; from 16.00, which has no Nitrogen, Finder::HandleRespawnPlayerAfterDeathIndex gives it. 15.10's class has
    // the base's (slot 0xFF returns 0), 21.40's an override that is stripped as well.
    static void HookVTables(int32_t HandleRespawnPlayerAfterDeathSlot = -1);
    // That slot, once HookVTables has it from either; -1 before.
    static int32_t GetHandleRespawnPlayerAfterDeathIndex();

    // The one of ItemDefinition's family the upgrade table has at Tier, up or down its vertical rows; null without one. 16.20
    // keeps the same walk in IsItemDefinitionRarityInUpgradeTable (0x464BE9C), which the client shows an item's rarity by.
    UFortWeaponItemDefinition* GetModifiedItemDefinitionFromTable(UFortWeaponItemDefinition* ItemDefinition, uint8_t Tier);
    // Names of 21.40's, whose bodies are stripped. The item becomes its family's one at Tier, with the ammo it had loaded.
    bool SetItemToTier(AFortPlayerControllerAthena* PlayerController, UFortWorldItem* Item, uint8_t Tier);

private:
    // RespawnPlayerAfterDeath (15.10 0x2174390) asks every mutator before it restarts the player, so there is no pawn yet.
    static uint8_t FortGameModeAthena_HandleRespawnPlayerAfterDeathHK(AFortAthenaMutator_ItemPromotion* This, bool* bOutHandled, AController* Controller, bool bEnterSkydiving);

    void PromoteItems(AFortPlayerControllerAthena* PlayerController);
};
