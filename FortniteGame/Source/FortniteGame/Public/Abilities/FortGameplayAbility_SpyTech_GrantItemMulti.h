#pragma once

#include "Abilities/FortGameplayAbility_SpyTech_GrantItem.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "UObject/AssetPtr.h"

class UFortItemDefinition;

// A row of the ability's GrantableItemListTable.
struct FGrantItemMultiData
{
    DefineUnrealStruct(FGrantItemMultiData, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortItemDefinition>, ItemToGrant)
    DefineUStructProperty(FScalableFloat, NumberOfItemsToGrant)
    DefineUProperty(bool, bRemoveExistingBeforeGrant)
    // Not on 12.21. No table of 13.40 sets it.
    DefineOptionalUProperty(bool, bRequiresPreviousInstance)

    static bool IsAvailable() { return StaticStruct() && Member_ItemToGrant.IsAvailable() && Member_NumberOfItemsToGrant.IsAvailable(); }
    static ptrdiff_t ItemToGrantOffset() { return Member_ItemToGrant.GetOffsetChecked(); }
    static ptrdiff_t NumberOfItemsToGrantOffset() { return Member_NumberOfItemsToGrant.GetOffsetChecked(); }
};

// The passive that gives every item of a table, at once and then every ActivationUpdateTime seconds: the ammo of the Spy
// Games, Operation: Knockout and Payload (GA_SpyTech_Passive_AmmoRecovery and its children, 12.21+).
class UFortGameplayAbility_SpyTech_GrantItemMulti : public UFortGameplayAbility_SpyTech_GrantItem
{
    DefineUnrealClass(UFortGameplayAbility_SpyTech_GrantItemMulti, FortniteGame)
    DefineUFunction(GrantItems)

public:
    DefineUProperty(TAssetPtr<UDataTable>, GrantableItemListTable)

    void GrantItems();

    static void HookCallSites();

private:
    static void GrantItemsHK(UFortGameplayAbility_SpyTech_GrantItemMulti* This);
};
