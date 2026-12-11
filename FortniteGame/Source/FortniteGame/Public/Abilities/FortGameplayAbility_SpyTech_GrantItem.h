#pragma once

#include "Abilities/FortGameplayAbility.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "UObject/AssetPtr.h"

class AFortPlayerControllerAthena;
class AFortPlayerPawnAthena;
class UFortItemDefinition;

// A SpyTechWeaponsUpgradeTable row, keyed by the base weapon's name: what Gunsmith (STID_WeaponUpgrade) turns it into.
struct FSpyTechWeaponUpgradeRow
{
    DefineUnrealStruct(FSpyTechWeaponUpgradeRow, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, UpgradedItemToGrant)
};

// 12.00+'s Spy Games tech that gives a weapon or gadget (GA_SpyTech_GrantItem_*, from a tech's FAS_* ability set): a
// passive, server-only ability, activated when the set is equipped (UFortGameplayAbility::OnGiveAbility).
class UFortGameplayAbility_SpyTech_GrantItem : public UFortGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility_SpyTech_GrantItem, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ItemToGrant)
    DefineUStructProperty(FScalableFloat, NumberOfItemToGrant)
    DefineUProperty(UDataTable*, UpgradeTable)
    DefineUProperty(bool, bSkipUpgradeCheck)
    DefineUProperty(AFortPlayerControllerAthena*, FortPlayerController)

    // 21.40's name. 12.21's ActivateAbility sets a timer on it whose body is stripped: it gives the owner ItemToGrant (or
    // its Gunsmith upgrade) unless the owner already holds it.
    void OnItemsLoaded();

    static void HookCallSites();

private:
    static void OnItemsLoadedThunk(UFortGameplayAbility_SpyTech_GrantItem* This);
};
