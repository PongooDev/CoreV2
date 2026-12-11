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
    const TAssetPtr<UFortItemDefinition>& BaseItem = ItemToGrant;
    UFortItemDefinition* const Base = BaseItem.LoadSynchronous();
    if (!Controller || !Base)
    {
        return;
    }

    // Gunsmith: the base weapon's row in UpgradeTable names its upgrade.
    UFortItemDefinition* Item = Base;
    UDataTable* const Upgrades = UpgradeTable;
    AFortPlayerState* const PlayerState = Cast<AFortPlayerState>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Controller->PlayerState)));
    UAbilitySystemComponent* const AbilitySystem = PlayerState ? static_cast<UAbilitySystemComponent*>(PlayerState->AbilitySystemComponent) : nullptr;
    if (!bSkipUpgradeCheck && Upgrades && AbilitySystem)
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
#endif
}
