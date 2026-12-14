#include "pch.h"
#include "Abilities/FortGameplayAbility_SpyTech_GrantItem.h"
#include "AbilitySystemComponent.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerState.h"
#include "Templates/Casts.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortSpyTech, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortSpyTech)

// What Gunsmith's effect (STID_WeaponUpgrade's GE_SpyTech_UpgradedWeapons) grants; OnGiveAbility binds UpgradeTagApplied
// to its count. Read by name: the build keeps it in a native static FGameplayTag Core can't reach.
static const wchar_t* const UpgradeWeaponTagName = L"Granted.Spy.Tech.Passive.UpgradeWeapon";

// 12.40 names the items by primary asset id; its ActivateAbility streams them in through the asset manager. The path the
// asset manager has for the id, loaded.
static UFortItemDefinition* LoadItemDefinition(const FPrimaryAssetId& AssetId)
{
    const FString Path = AssetId.IsValid() ? UKismetSystemLibrary::GetSoftObjectReferenceFromPrimaryAssetId(AssetId) : FString();
    return Path.Len() > 0 ? Cast<UFortItemDefinition>(LoadObject<UObject>(nullptr, *Path)) : nullptr;
}

static int32_t CountHeld(AFortPlayerController* Controller, const UFortItemDefinition* Item)
{
    AFortInventory* const Inventory = Controller ? static_cast<AFortInventory*>(Controller->WorldInventory) : nullptr;
    if (!Inventory || !Item)
    {
        return 0;
    }
    int32_t Held = 0;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry& Entry = Instances[Index]->ItemEntry;
        Held += static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == Item ? static_cast<int32_t>(Entry.Count) : 0;
    }
    return Held;
}

void UFortGameplayAbility_SpyTech_GrantItem::OnItemsLoaded()
{
#if WITH_SERVER_CODE
    AFortPlayerController* Controller = static_cast<AFortPlayerControllerAthena*>(FortPlayerController);
    if (!Controller)
    {
        AFortPawn* const Pawn = GetActivatingPawn();
        Controller = Pawn ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))) : nullptr;
    }
    UFortItemDefinition* Base = ItemDefToGrant;
    if (!Base && Member_ItemToGrant.IsAvailable())
    {
        // Read in place: the optional getter's copy drops 4.19+'s soft path (see UFortSpyTechItemDefinition::LoadAbilitySet).
        Base = Reflection::AccessMember<TAssetPtr<UFortItemDefinition>>(this, Member_ItemToGrant).LoadSynchronous();
    }
    if (!Base && Member_ItemToGrantAssetID.IsAvailable())
    {
        Base = LoadItemDefinition(ItemToGrantAssetID);
    }
    if (!Controller || !Base)
    {
        return;
    }

    // Gunsmith: the base weapon's row in UpgradeTable names its upgrade (12.20-12.21); 12.30 lists it in UpgradeData.
    UFortItemDefinition* Item = Base;
    UDataTable* const Upgrades = UpgradeTable;
    AFortPlayerState* const PlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
    UAbilitySystemComponent* const AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
    if (!bSkipUpgradeCheck && AbilitySystem && Member_UpgradeData.IsAvailable() && FSpyTechUpgradeData::StaticStruct())
    {
        // As 12.30's OnGiveAbility (0x1599020) reads it: only entries whose IsUpgradeEnabled is on count.
        FGameplayTagContainer Owned;
        AbilitySystem->GetOwnedGameplayTags(Owned);
        TStructArray<FSpyTechUpgradeData>& Entries = UpgradeData;
        for (int32_t Index = 0; Index < Entries.Num(); ++Index)
        {
            const FSpyTechUpgradeData& Entry = Entries[Index];
            const FScalableFloat& Enabled = Entry.IsUpgradeEnabled;
            const FGameplayTagContainer& UpgradeTags = Entry.UpgradeTags;
            if (Enabled.GetValueAtLevel(0.0f) <= 0.0f || !Owned.HasAny(UpgradeTags))
            {
                continue;
            }
            UFortItemDefinition* UpgradedItem = Entry.UpgradedItem;
            if (!UpgradedItem)
            {
                UpgradedItem = LoadItemDefinition(Entry.UpgradedItemAssetID);
            }
            if (UpgradedItem)
            {
                Item = UpgradedItem;
                break;
            }
        }
    }
    else if (!bSkipUpgradeCheck && Upgrades && AbilitySystem)
    {
        FGameplayTagContainer Owned;
        AbilitySystem->GetOwnedGameplayTags(Owned);
        FGameplayTag UpgradeTag;
        UpgradeTag.TagName = FName(UpgradeWeaponTagName, FNAME_Find);
        const FSpyTechWeaponUpgradeRow* const Row = UpgradeTag.IsValid() && Owned.HasTag(UpgradeTag)
            ? reinterpret_cast<const FSpyTechWeaponUpgradeRow*>(Upgrades->FindRowUnchecked(Base->GetFName())) : nullptr;
        UFortItemDefinition* const UpgradedItem = Row ? static_cast<const TAssetPtr<UFortItemDefinition>&>(Row->UpgradedItemToGrant).LoadSynchronous() : nullptr;
        Item = UpgradedItem ? UpgradedItem : Base;
    }

    // Respawns equip the tech again (GrantAbilitiesFromSpyTech): a player who still holds the item isn't given another.
    const FScalableFloat& Number = NumberOfItemToGrant;
    const int32_t Wanted = FMath::Max(static_cast<int32_t>(Number.GetValueAtLevel(0.0f)), 1);
    const int32_t Missing = Wanted - CountHeld(Controller, Item);
    if (Item != Base && CountHeld(Controller, Base) > 0)
    {
        UFortKismetLibrary::K2_RemoveItemFromPlayer(Controller, static_cast<UFortWorldItemDefinition*>(Base), -1, true);
    }
    if (Missing > 0)
    {
        UFortKismetLibrary::K2_GiveItemToPlayer(Controller, static_cast<UFortWorldItemDefinition*>(Item), Missing, true, 1, true);
    }
    UE_LOG(LogFortSpyTech, Log, TEXT("OnItemsLoaded: %s gives %s %d %s"), *GetName(), *Controller->GetName(), FMath::Max(Missing, 0), *Item->GetName());
#endif
}

void UFortGameplayAbility_SpyTech_GrantItem::OnItemsLoadedThunk(UFortGameplayAbility_SpyTech_GrantItem* This)
{
    if (This)
    {
        This->OnItemsLoaded();
    }
}

static void (*ActivateAbilityNative)(UFortGameplayAbility_SpyTech_GrantItem* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, const void* TriggerEventData) = nullptr;

void UFortGameplayAbility_SpyTech_GrantItem::ActivateAbilityHK(UFortGameplayAbility_SpyTech_GrantItem* This, uint32_t Handle, const void* ActorInfo, const void* ActivationInfo, const void* TriggerEventData)
{
    ActivateAbilityNative(This, Handle, ActorInfo, ActivationInfo, TriggerEventData);
    // The build's body ends the ability when ItemDefToGrant is null; otherwise Epic's grant followed (compiled out with
    // the stripped function it called). 12.40 (slot 0x7C, 0x15B1060) instead streams ItemToGrantAssetID and the upgrades
    // in and ends the ability without them ("No primary item"); its load callback (0x15C5150, "OnItemsLoaded() Items
    // Loaded") lost the grant the same way.
    if (This && (This->ItemDefToGrant || (Member_ItemToGrantAssetID.IsAvailable() && This->GetMember_ItemToGrantAssetID().IsValid())))
    {
        This->OnItemsLoaded();
    }
}

void UFortGameplayAbility_SpyTech_GrantItem::HookCallSites()
{
#if WITH_SERVER_CODE
    UClass* const Class = StaticClass();
    UClass* const Parent = Class ? Class->GetSuperClass() : nullptr;
    const UObject* const Default = Class ? Class->GetDefaultObject() : nullptr;
    const UObject* const ParentDefault = Parent ? Parent->GetDefaultObject() : nullptr;
    if (!Default || !ParentDefault)
    {
        return;
    }
    if (!Finder::ResolveSpyTechGrantItemLive(*reinterpret_cast<void** const*>(Default), *reinterpret_cast<void** const*>(ParentDefault)))
    {
        UE_LOG(LogFortSpyTech, Warning, TEXT("Finder: UFortGameplayAbility_SpyTech_GrantItem::ActivateAbility's timer callback isn't found, not restored"));
        return;
    }
    Hooks::RedirectAddress(L"UFortGameplayAbility_SpyTech_GrantItem::OnItemsLoaded", Natives::UFortGameplayAbility_SpyTech_GrantItem_ItemsLoadedLea,
        reinterpret_cast<void*>(&OnItemsLoadedThunk));
    if (Natives::UFortGameplayAbility_SpyTech_GrantItem_ActivateAbilityIndex >= 0 && (Member_ItemDefToGrant.IsAvailable() || Member_ItemToGrantAssetID.IsAvailable()))
    {
        Hooks::SwapVTable(L"UFortGameplayAbility_SpyTech_GrantItem::ActivateAbility", *reinterpret_cast<void** const*>(Default),
            Natives::UFortGameplayAbility_SpyTech_GrantItem_ActivateAbilityIndex, reinterpret_cast<void*>(&ActivateAbilityHK), reinterpret_cast<void**>(&ActivateAbilityNative));
    }
#endif
}
