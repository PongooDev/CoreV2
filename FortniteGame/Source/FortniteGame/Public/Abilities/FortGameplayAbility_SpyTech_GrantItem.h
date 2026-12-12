#pragma once

#include "Abilities/FortGameplayAbility.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "StructArray.h"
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

// 12.30's replacement for UpgradeTable, one entry of the ability's UpgradeData: while the owner has any of UpgradeTags
// (Granted.Spy.Tech.Passive.UpgradeWeapon) and IsUpgradeEnabled is on, UpgradedItem is given instead.
struct FSpyTechUpgradeData
{
    DefineUnrealStruct(FSpyTechUpgradeData, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, UpgradeTags)
    DefineUProperty(UFortItemDefinition*, UpgradedItem)
    DefineUStructProperty(FScalableFloat, IsUpgradeEnabled)
};

// 12.00+'s Spy Games tech that gives a weapon or gadget (GA_SpyTech_GrantItem_*, from a tech's FAS_* ability set): a
// passive, server-only ability, activated when the set is equipped (UFortGameplayAbility::OnGiveAbility).
class UFortGameplayAbility_SpyTech_GrantItem : public UFortGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility_SpyTech_GrantItem, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ItemToGrant)
    DefineUStructProperty(FScalableFloat, NumberOfItemToGrant)
    // 12.20-12.21.
    DefineOptionalUProperty(UDataTable*, UpgradeTable)
    // 12.30+: the item as a hard reference (ItemToGrant stays its soft path).
    DefineOptionalUProperty(UFortItemDefinition*, ItemDefToGrant)
    DefineUStructArrayProperty(FSpyTechUpgradeData, UpgradeData)
    DefineUProperty(bool, bSkipUpgradeCheck)
    DefineUProperty(AFortPlayerControllerAthena*, FortPlayerController)

    // 21.40's name. 12.21's ActivateAbility sets a timer on it whose body is stripped: it gives the owner ItemToGrant (or
    // its Gunsmith upgrade) unless the owner already holds it.
    // 12.30's UpgradeTagApplied sets it for the next tick when the upgrade tag's count goes up.
    void OnItemsLoaded();

    static void HookCallSites();

private:
    static void OnItemsLoadedThunk(UFortGameplayAbility_SpyTech_GrantItem* This);
    // 12.30's ActivateAbility (slot Natives::UFortGameplayAbility_SpyTech_GrantItem_ActivateAbilityIndex): the build's
    // body, then the grant it lost. ActivationInfo is passed by address, as MSVC passes the 0x20-byte struct.
    static void ActivateAbilityHK(UFortGameplayAbility_SpyTech_GrantItem* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, const void* TriggerEventData);
};
