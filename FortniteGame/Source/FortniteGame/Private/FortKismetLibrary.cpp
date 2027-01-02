#include "pch.h"
#include "FortKismetLibrary.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/FortSafeZoneIndicatorFuture.h"
#include "AI/FortAIDirector.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/Mutators/FortAthenaMutator.h"
#include "AI/FortAIGoalManager.h"
#include "Abilities/FortAbilitySet.h"
#include "Abilities/FortGameplayAbility.h"
#include "Building/BuildingSMActor.h"
#include "Engine/World.h"
#include "Finder.h"
#include "HAL/IConsoleManager.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortItemVariantData.h"
#include "Items/FortLootPackage.h"
#include "Engine/DataTable.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "Items/FortPickup.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Items/InventoryManagementLibrary.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Missions/FortItemCollectedParams.h"
#include "Items/FortQuickBars.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Player/FortPlayerState.h"
#include "FortGameState.h"
#include "Kismet/KismetMathLibrary.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "Weapons/FortWeapon.h"

#include <cmath>
#include <vector>
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "Templates/Tuple.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortKismetLibrary, Log, All);

void UFortKismetLibrary::EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface> AbilitySystemInterfaceActor, UFortAbilitySet* AbilitySet, UObject* OverrideSourceObject, FFortAbilitySetHandle& OutHandle)
{
    Reflection::FParams Params(StaticFunction_EquipFortAbilitySet());
    Params.Set(L"AbilitySystemInterfaceActor", static_cast<const FScriptInterface&>(AbilitySystemInterfaceActor));
    Params.Set(L"AbilitySet", AbilitySet);
    Params.Set(L"OverrideSourceObject", OverrideSourceObject);
    if (Params.Call(StaticClass()->GetDefaultObject()))
    {
        Params.Relocate(L"ReturnValue", &OutHandle, FFortAbilitySetHandle::StaticStruct()->GetStructureSize());
    }
}

void UFortKismetLibrary::UnequipFortAbilitySet(const FFortAbilitySetHandle& AbilitySetHandle)
{
    Reflection::FParams Params(StaticFunction_UnequipFortAbilitySet(), true);
    if (Params.CopyStruct(L"AbilitySetHandle", &AbilitySetHandle))
    {
        Params.Call(StaticClass()->GetDefaultObject());
    }
}

AFortAIDirector* UFortKismetLibrary::GetAIDirector(UObject* WorldContextObject)
{
    return AFortAIDirector::GetCurrent(WorldContextObject);
}

AFortAIGoalManager* UFortKismetLibrary::GetAIGoalManager(UObject* WorldContextObject)
{
    return AFortAIGoalManager::GetCurrent(WorldContextObject);
}

// 8.50's Chitauri Energy Launcher (WID_AshtonPack_Milo_Launcher, #644) couldn't fire: GA_AshtonPack_EquipWeapon_Milo
// gives it with GiveItemToInventoryOwner, its bPreventDefaultPreload is set, it has no ReloadAbility, and its
// AmmoData AmmoInfiniteEnergy isn't consumed. The weapon takes AmmoCount from the item's LoadedAmmo (0x1891E10) and
// only its reload step (slot 0x101, 0x18A62D0) fills it, which the server never ran for it, so its primary
// ability's CheckCost (0xD3C730, magazine cost) failed on an empty magazine. With unconsumed ammo the reserve is
// infinite (0x188F380), so a reload would load ClipSize; the given item starts loaded, as one reload leaves it.
static bool HasUnconsumedAmmo(UFortWorldItemDefinition* ItemDefinition)
{
    UFortWeaponItemDefinition* WeaponDefinition = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(ItemDefinition));
    UFortAmmoItemDefinition* AmmoDefinition = WeaponDefinition ? Cast<UFortAmmoItemDefinition>(WeaponDefinition->AmmoData.LoadSynchronous()) : nullptr;
    return AmmoDefinition && !AmmoDefinition->IsConsumed();
}

// Best guess, no build has the give's body: in Battle Royale and Creative a weapon a Blueprint gives comes loaded, as loot
// does (#85). A new item's LoadedAmmo is 0 (13.00 0x2493660), and Creative's Item Granter and Class Designer give a gun and
// nothing else unless their own "Give Extra Ammo" option is on (13.00 BP_Creative_ItemGranter, BP_Creative_ClassSettings):
// with it off, a player without that ammo could not fire it. Every row of AthenaRangedWeapons with a magazine starts with one clip.
static bool GivesLoadedWeapons(const UObject* WorldContextObject)
{
    return AFortGameModeAthena::GetCurrent(WorldContextObject) != nullptr;
}

void UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, int32_t Level, bool bLoadFullClip, bool bDropOverflow, int32_t PickupInstigatorHandle)
{
#if WITH_SERVER_CODE
    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(InventoryOwner.GetObject());
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!PlayerController && InventoryOwner.GetInterface() && Natives::IFortInventoryOwnerInterface_GetWorldInventoryIndex >= 0)
    {
        Inventory = InventoryOwner->GetWorldInventory();
    }
    if (!Inventory || !ItemDefinition || NumberToGive <= 0)
    {
        return;
    }
    // As CreateTemporaryItemInstanceBP (8.20: 0x12C5A40): a level of -1 or less is the definition's MinLevel. The entry
    // below takes it unchanged, and an existing stack only takes more of the same level.
    if (Level <= -1)
    {
        Level = UFortItemDefinition::HasMinLevel() ? static_cast<int32_t>(ItemDefinition->MinLevel) : 1;
    }

    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    FFortItemEntry* ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    FFortItemEntry::Construct(ItemEntry, ItemDefinition, NumberToGive, Level);
    UFortPickupInstigatorRegistryComponent::SetTrackedIndex(*ItemEntry, PickupInstigatorHandle);

    // The game's give keeps a backpack-limited item (a weapon, a trap) past the backpack's size, marked as overflow. A
    // cheat's (#188), an ability's and a foraged item's in Battle Royale (DropsGiveOverflow) give only what fits, as a
    // pickup does (GiveItemEntry): the overflow is measured for those items too, existing stacks fill first, no new stack goes in once
    // the backpack is full, and the rest drops below.
    const bool bBackpack = PlayerController && static_cast<AFortInventory*>(PlayerController->WorldInventory) == Inventory;
    const bool bFitOnly = bDropOverflow && bBackpack;
    const int32_t Count = NumberToGive - Inventory->GetOverflowAmount(*ItemEntry, bFitOnly);
    const int32_t Given = Inventory->AddItemStacks(*ItemEntry, Count, -1, bBackpack, !bFitOnly,
        [&](UFortWorldItem* Existing, int32_t Added)
        {
            FFortItemEntry& ExistingEntry = Existing->ItemEntry;
            Inventory->UpdateWorldItemCount(Existing, ExistingEntry.Count + Added);
            if (PlayerController && bNotifyPlayer)
            {
                ExistingEntry.AddNewItemCount(Added, true);
            }
            else if (PlayerController && EFortItemEntryState::GetNewItemCount() != Reflection::InvalidEnumValue)
            {
                // A silent add (a harvest, #594) onto a stack that kept its pickup's toast states shows no toast: the
                // client toasts every entry with NewItemCount and ShouldShowItemToast (64e3cffe), so drop both.
                ExistingEntry.RemoveStateValue(EFortItemEntryState::GetNewItemCount());
                ExistingEntry.RemoveStateValue(EFortItemEntryState::GetShouldShowItemToast());
            }
        },
        [&](int32_t StackCount, bool bOverflow) -> UFortWorldItem*
        {
            UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(StackCount, Level));
            if (!WorldItem)
            {
                return nullptr;
            }

            FFortItemEntry& NewEntry = WorldItem->ItemEntry;
            NewEntry.inventory_overflow_date = bOverflow;
            if (bLoadFullClip || HasUnconsumedAmmo(ItemDefinition))
            {
                NewEntry.LoadFullClip();
            }
            if (PlayerController)
            {
                WorldItem->SetOwningControllerForTemporaryItem(PlayerController);
            }
            UFortPickupInstigatorRegistryComponent::SetTrackedIndex(NewEntry, PickupInstigatorHandle);
            Inventory->AddWorldItem(WorldItem);
            if (PlayerController)
            {
                if (bNotifyPlayer)
                {
                    NewEntry.SetNewItemCount(StackCount, true);
                }
                if (!bOverflow)
                {
                    PlayerController->TryAddToQuickBar(WorldItem);
                }
            }
            return WorldItem;
        });

    AFortPawn* Pawn = PlayerController ? static_cast<AFortPawn*>(PlayerController->MyFortPawn) : nullptr;
    if (Given < NumberToGive && Pawn)
    {
        ItemEntry->Count = NumberToGive - Given;
        UE_LOG(LogFort, Log, TEXT("GiveItemToInventoryOwner: %d of %d %s for %s didn't fit, they drop at the pawn"), static_cast<int32_t>(ItemEntry->Count), NumberToGive, *ItemDefinition->GetName(), *PlayerController->GetName());
        if (bLoadFullClip)
        {
            ItemEntry->LoadFullClip();
        }
        const FVector Location = Pawn->GetTransform().GetLocation();
        const bool bTracked = UFortPickupInstigatorRegistryComponent::GetTrackedIndex(*ItemEntry) != INDEX_NONE;
        if (!UFortItemEntryComponent::SpawnDroppedActor(Pawn, *ItemEntry, Location))
        {
            if (AFortPickup* Pickup = bTracked ? PlayerController->SpawnDropPickup(*ItemEntry, &Location, nullptr) : AFortPickup::CreatePickup(PlayerController->GetWorld(), *ItemEntry, &Location))
            {
                Pickup->TossPickup(Location, Pawn, 0);
            }
        }
    }
    EntryStruct->DestroyStruct(ItemEntry);

    if (PlayerController && Given > 0)
    {
        UFortItemCollectedParams::SendItemCollected(PlayerController, ItemDefinition, Given);
    }
#endif
}

void UFortKismetLibrary::AddRegenItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const UFortWorldItemDefinition* RegenItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, bool bResetRegenCooldown)
{
#if WITH_SERVER_CODE
    // Save the World's hero perks give ability charges with it: Grenade Generation (grenades for eliminations), In and
    // Outlander (Phase Shift charges) and the Cool Customer team perk. GiveItemToInventoryOwner can't: a recharging stack
    // takes no more items (CanStackWith's BaseRegenCooldown test).
    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(InventoryOwner.GetObject());
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory || !RegenItemDefinition || NumberToGive <= 0)
    {
        return;
    }
    // Best guess, no build has the body. Only a stack the player has gets more, up to what it recharges to: the last
    // charge's use leaves the stack at 0 (RemoveInventoryItem), so without one the hero hasn't the ability.
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* const WorldItem = Instances[Index];
        FFortItemEntry* const Entry = WorldItem ? &static_cast<FFortItemEntry&>(WorldItem->ItemEntry) : nullptr;
        if (!Entry || static_cast<UFortItemDefinition*>(Entry->ItemDefinition) != RegenItemDefinition)
        {
            continue;
        }
        const int32_t Count = Entry->Count;
        const int32_t MaxStack = WorldItem->GetMaxStackRegen();
        const int32_t Added = FMath::Min(NumberToGive, MaxStack - Count);
        if (Added > 0)
        {
            Inventory->UpdateWorldItemCount(WorldItem, Count + Added, bResetRegenCooldown);
            if (bNotifyPlayer)
            {
                Entry->AddNewItemCount(Added, true);
            }
        }
        UE_LOG(LogFortKismetLibrary, Log, TEXT("AddRegenItemToInventoryOwner: %s gets %d of %d %s, %d + %d of %d"), *PlayerController->GetName(), FMath::Max(Added, 0), NumberToGive, *RegenItemDefinition->GetName(), Count, FMath::Max(Added, 0), MaxStack);
        return;
    }
    UE_LOG(LogFortKismetLibrary, Log, TEXT("AddRegenItemToInventoryOwner: %s has no %s"), *PlayerController->GetName(), *RegenItemDefinition->GetName());
#endif
}

void UFortKismetLibrary::K2_GiveItemToPlayer(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, int32_t Level, bool bLoadFullClip, bool bDropOverflow)
{
#if WITH_SERVER_CODE
    if (PlayerController && ItemDefinition)
    {
        GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(PlayerController, nullptr), ItemDefinition, NumberToGive, bNotifyPlayer, Level, bLoadFullClip, bDropOverflow);
    }
#endif
}

void UFortKismetLibrary::K2_GiveItemToAllPlayers(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !ItemDefinition)
    {
        return;
    }

    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (PlayerController)
        {
            K2_GiveItemToPlayer(PlayerController, ItemDefinition, NumberToGive, bNotifyPlayer, 1, GivesLoadedWeapons(World));
        }
    }
#endif
}

int32_t UFortKismetLibrary::K2_RemoveItemFromPlayer(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t AmountToRemove, bool bForceRemoval)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory || !ItemDefinition)
    {
        return 0;
    }

    TArray<UFortWorldItem*> Matching;
    FFortItemList& ItemList = Inventory->Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        if (Instances[Index] && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry).ItemDefinition) == ItemDefinition)
        {
            Matching.Add(Instances[Index]);
        }
    }

    int32_t Removed = 0;
    for (UFortWorldItem* Item : Matching)
    {
        if (AmountToRemove >= 0 && Removed >= AmountToRemove)
        {
            break;
        }

        FFortItemEntry& Entry = Item->ItemEntry;
        const int32_t Count = Entry.Count;
        const int32_t Taken = AmountToRemove < 0 ? Count : FMath::Min(Count, AmountToRemove - Removed);
        const FGuid ItemGuid = Entry.ItemGuid;
        if (PlayerController->RemoveInventoryItem(ItemGuid, Taken, true, bForceRemoval))
        {
            Removed += Taken;
        }
    }
    return Removed;
#else
    return 0;
#endif
}

int32_t UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(AFortPlayerController* PlayerController, const FGuid& ItemGuid, int32_t AmountToRemove, bool bForceRemoval)
{
#if WITH_SERVER_CODE
    // 5.40's native (CL-4352937 0xEBD4D0) keeps only its check, a controller and a valid guid, around a call to the shared
    // return-0 stub, so a Blueprint's removal by guid took nothing. The Grappler's is one: GA_Athena_HookDestroy (granted
    // while it is held, by GA_Athena_HookPassive's GE_Athena_HookPassive, and triggered by each shot's Event.Weapons.Fire)
    // finds the magazine at 0 at the grapple travel montage's notify, plays the gun toss and, at its notify, removes the
    // gun with K2_RemoveItemFromPlayerByGuid(its controller, the weapon's GetInventoryGUID, 1, true). The spent Grappler
    // stayed in the inventory at 0 (#391).
    AFortInventory* Inventory = PlayerController && ItemGuid.IsValid() ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    UFortWorldItem* WorldItem = Inventory ? Inventory->FindWorldItem(ItemGuid) : nullptr;
    if (!WorldItem || !AFortPlayerController::HasInventoryRemovalHook())
    {
        return 0;
    }

    // As K2_RemoveItemFromPlayer takes from each stack: the stack's count at most, all of it for a negative amount.
    const int32_t Count = static_cast<FFortItemEntry&>(WorldItem->ItemEntry).Count;
    const int32_t Taken = AmountToRemove < 0 ? Count : FMath::Min(Count, AmountToRemove);
    return PlayerController->RemoveInventoryItem(ItemGuid, Taken, true, bForceRemoval) ? Taken : 0;
#else
    return 0;
#endif
}

bool UFortKismetLibrary::IsActorWithinGoldenPOI(UObject* WorldContextObject, AActor* InActor)
{
    Reflection::FParams Params(FindStaticFunction_IsActorWithinGoldenPOI(), true);
    return Params.Set(L"WorldContextObject", WorldContextObject) && Params.Set(L"InActor", InActor) && Params.Call(StaticClass()->GetDefaultObject()) && Params.Take<bool>(L"ReturnValue");
}

bool UFortKismetLibrary::IsActorSubmergedInOcean(const AActor* InActor)
{
    Reflection::FParams Params(FindStaticFunction_IsActorSubmergedInOcean(), true);
    return Params.Set(L"Actor", const_cast<AActor*>(InActor)) && Params.Call(StaticClass()->GetDefaultObject()) && Params.Take<bool>(L"ReturnValue");
}

ABuildingGameplayActor* UFortKismetLibrary::SpawnBuildingGameplayActor(UClass* BGAClass, const FTransform& Transform, AActor* Instigator)
{
    Reflection::FParams Params(FindStaticFunction_SpawnBuildingGameplayActor(), true);
    return Params.Set(L"BGAClass", BGAClass) && Params.Set(L"Transform", Transform) && Params.Set(L"Instigator", Instigator) && Params.Call(StaticClass()->GetDefaultObject()) ?
        Params.Take<ABuildingGameplayActor*>(L"ReturnValue") : nullptr;
}

int32_t UFortKismetLibrary::K2_RemoveFortItemFromPlayer(AFortPlayerController* PlayerController, UFortItem* Item, int32_t AmountToRemove, bool bForceRemoval)
{
#if WITH_SERVER_CODE
    // Stripped as K2_RemoveItemFromPlayerByGuid was: 8.00's native (CL-5203069 0x10D6190), 8.20's (CL-5625478 0x11E2110) and 8.30's (CL-5793395
    // 0x129F460, whose exec 0x1969D60 K2_RemoveItemFromPlayer shares) only check for a controller and an item around the
    // shared return-0 stub. The Sneaky Snowman's weapon (B_SneakySnowman_Athena's K2_OnUnEquip) takes each of its items
    // that is at 0 with it (-1, true): its definition keeps the last one at 0 (bPersistInInventoryWhenFinalStackEmpty)
    // once worn, and it stayed in the inventory at 0 (#587).
    // 21.40's (0x149EF2050) is this check and the controller's RemoveFortItemFromPlayer, stripped as well; Core's body is there.
    return PlayerController && Item ? PlayerController->RemoveFortItemFromPlayer(Item, AmountToRemove, bForceRemoval) : 0;
#else
    return 0;
#endif
}

int32_t UFortKismetLibrary::K2_RemoveItemsFromPlayerByIntStateValue(AFortPlayerController* PlayerController, uint8_t StateType, int32_t StateValue, bool bForceRemoval)
{
#if WITH_SERVER_CODE
    // Stripped as K2_RemoveItemFromPlayerByGuid was: 11.01's native (CL-9728272 0x174EA40) only checks for a controller and a
    // state around the shared return-0 stub. The Class Designer (BP_Creative_ClassSettings) takes its class's items with it,
    // by their PickupInstigatorHandle, as a player leaves the class and before it gives them again on a respawn.
    AFortInventory* Inventory = PlayerController && StateType != 0 ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory || !AFortPlayerController::HasInventoryRemovalHook())
    {
        return 0;
    }
    // Collected first: a removal changes the inventory's item list.
    TArray<FGuid> Matching;
    TArray<UFortWorldItem*>& Instances = Inventory->Inventory.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        int32_t Value = 0;
        if (Entry && Entry->FindIntValue(EFortItemEntryState{ StateType }, Value) && Value == StateValue)
        {
            Matching.Add(Entry->ItemGuid);
        }
    }
    int32_t Removed = 0;
    for (const FGuid& ItemGuid : Matching)
    {
        Removed += K2_RemoveItemFromPlayerByGuid(PlayerController, ItemGuid, -1, bForceRemoval);
    }
    if (Removed > 0)
    {
        UE_LOG(LogFortKismetLibrary, Log, TEXT("K2_RemoveItemsFromPlayerByIntStateValue: %s loses %d item(s) whose state %d is %d"), *PlayerController->GetName(), Removed, StateType, StateValue);
    }
    return Removed;
#else
    return 0;
#endif
}

AFortTeamInfo* UFortKismetLibrary::GetActorTeamInfo(AActor* Actor)
{
    UFunction* const Function = FindStaticFunction_GetActorTeamInfo();
    UObject* const LibraryDefault = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
    Reflection::FParams Params(Function);
    return LibraryDefault && Params.Set(L"Actor", Actor) && Params.Call(LibraryDefault) ? Params.Take<AFortTeamInfo*>(L"ReturnValue") : nullptr;
}

uint8_t UFortKismetLibrary::GetActorTeam(const AActor* Actor)
{
    UFunction* Function = FindStaticFunction_GetActorTeam();
    UObject* LibraryDefault = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
    Reflection::FParams Params(Function);
    if (!LibraryDefault || !Params.Set(L"Actor", Actor) || !Params.Call(LibraryDefault))
    {
        return Reflection::InvalidEnumValue;
    }
    return Params.Take<uint8_t>(L"ReturnValue");
}

uint8_t UFortKismetLibrary::GetTeamAffiliation(const AActor* ActorA, const AActor* ActorB)
{
    UFunction* Function = FindStaticFunction_GetTeamAffiliation();
    UObject* LibraryDefault = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
    Reflection::FParams Params(Function);
    if (!LibraryDefault || !Params.Set(L"ActorA", ActorA) || !Params.Set(L"ActorB", ActorB) || !Params.Call(LibraryDefault))
    {
        return Reflection::InvalidEnumValue;
    }
    return Params.Take<uint8_t>(L"ReturnValue");
}

bool UFortKismetLibrary::OnSameTeam(const AActor* ActorA, const AActor* ActorB)
{
    UFunction* Function = FindStaticFunction_OnSameTeam();
    UObject* LibraryDefault = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
    Reflection::FParams Params(Function);
    return LibraryDefault && Params.Set(L"ActorA", ActorA) && Params.Set(L"ActorB", ActorB) && Params.Call(LibraryDefault) && Params.Take<bool>(L"ReturnValue");
}

UFortWorldItemDefinition* UFortKismetLibrary::GetUpgradedWeaponItemVerticalToRarity(const UFortWorldItemDefinition* ItemToUpgrade, uint8_t NewRarity)
{
    UFunction* const Function = FindStaticFunction_GetUpgradedWeaponItemVerticalToRarity();
    UObject* const LibraryDefault = Function && ItemToUpgrade ? StaticClass()->GetDefaultObject(false) : nullptr;
    Reflection::FParams Params(Function);
    return LibraryDefault && Params.Set(L"ItemToUpgrade", ItemToUpgrade) && Params.Set(L"NewRarity", NewRarity) && Params.Call(LibraryDefault)
        ? Params.Take<UFortWorldItemDefinition*>(L"ReturnValue") : nullptr;
}

bool UFortKismetLibrary::UpgradeAllWeaponsVerticalToRarity(AFortPlayerController* PlayerController, uint8_t NewRarity)
{
#if WITH_SERVER_CODE
    // Best guess, no build has the body (21.40's exec 0x148226860 adds a bThrottle): each weapon becomes the one its upgrade
    // path has at NewRarity, as the upgrade bench swaps it (ABuildingItemWeaponUpgradeActor): the old one goes, the new one
    // comes loaded. The Midas Flopper (14.10's GA_Athena_MechanicFlopper) asks for Legendary.
    AFortInventory* const Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!Inventory)
    {
        return false;
    }
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    TArray<TPair<FGuid, UFortWorldItemDefinition*>> Upgrades;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry* const Entry = Instances[Index] ? &static_cast<const FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortWeaponItemDefinition* const Weapon = Entry ? Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        UFortWorldItemDefinition* const Upgraded = Weapon ? GetUpgradedWeaponItemVerticalToRarity(Weapon, NewRarity) : nullptr;
        if (Upgraded && Upgraded != Weapon)
        {
            Upgrades.Add({ static_cast<FGuid>(Entry->ItemGuid), Upgraded });
        }
    }

    const AFortPawn* const Pawn = PlayerController->MyFortPawn;
    const AFortWeapon* const HeldWeapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const FGuid HeldGuid = HeldWeapon ? static_cast<FGuid>(HeldWeapon->ItemEntryGuid) : FGuid();
    int32_t Upgraded = 0;
    for (const auto& [ItemGuid, UpgradedItem] : Upgrades)
    {
        if (K2_RemoveItemFromPlayerByGuid(PlayerController, ItemGuid, -1, true) <= 0)
        {
            continue;
        }
        const TArray<UFortWorldItem*> Before = Instances;
        K2_GiveItemToPlayer(PlayerController, UpgradedItem, 1, true, 1, true);
        ++Upgraded;
        // A weapon in hand is followed by its upgrade, as a pickup's swap does (AFortPickup::GivePickupToPlayer).
        for (int32_t Index = 0; HeldGuid.IsValid() && HeldGuid == ItemGuid && Index < Instances.Num(); ++Index)
        {
            const FFortItemEntry* const Entry = Instances[Index] && !Before.Contains(Instances[Index]) ? &static_cast<const FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
            if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == UpgradedItem && AFortPlayerController::FindStaticFunction_ClientEquipItem())
            {
                PlayerController->ClientEquipItem(Entry->ItemGuid, true);
                break;
            }
        }
    }
    UE_LOG(LogFortKismetLibrary, Log, TEXT("UpgradeAllWeaponsVerticalToRarity: %d of %s's weapons upgraded to rarity %d"), Upgraded, *PlayerController->GetName(), NewRarity);
    return Upgraded > 0;
#else
    return false;
#endif
}

bool UFortKismetLibrary::MakeGameplayEffectContainerSpecFromAbilityComponent(const void* EffectContainer, UAbilitySystemComponent* AbilityComp, int32_t GameplayEffectLevel, void* OutSpec)
{
    UFunction* Function = FindStaticFunction_MakeGameplayEffectContainerSpecFromAbilityComponent();
    UObject* LibraryDefault = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
    UScriptStruct* SpecStruct = FFortGameplayEffectContainerSpec::StaticStruct();
    if (!LibraryDefault || !SpecStruct || !EffectContainer || !AbilityComp || !OutSpec)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    if (!Params.CopyStruct(L"EffectContainer", EffectContainer) || !Params.Set(L"AbilityComp", AbilityComp) || !Params.Set(L"GameplayEffectLevel", GameplayEffectLevel)
        || !Params.Call(LibraryDefault))
    {
        return false;
    }
    const void* Spec = Params.GetAddress(L"ReturnValue");
    if (!Spec)
    {
        return false;
    }
    SpecStruct->CopyScriptStruct(OutSpec, Spec);
    return true;
}

AActor* UFortKismetLibrary::SpawnProjectile(UClass* ProjectileClass, AActor* RequestedBy, const FVector& SpawnLocation, const FRotator& SpawnRotation, const FRotator& SpawnDirection,
    const void* EffectContainerSpecToApplyOnHit, const void* EffectContainerSpecToApplyOnExplode, bool bUseDefaultPhysics, AActor* HomingTarget, float InitialSpeed,
    float GravityScale, float ChargePercent)
{
    UFunction* Function = FindStaticFunction_SpawnProjectile();
    UObject* LibraryDefault = Function ? StaticClass()->GetDefaultObject(false) : nullptr;
    if (!LibraryDefault || !ProjectileClass || !RequestedBy)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function, true);
    if (!Params.Set(L"ProjectileClass", ProjectileClass) || !Params.Set(L"RequestedBy", RequestedBy) || !Params.Set(L"SpawnLocation", SpawnLocation)
        || !Params.Set(L"SpawnRotation", SpawnRotation))
    {
        return nullptr;
    }
    // The rest as each build's function has them (1.11 has every one; 21.40 adds OptionalAssociatedItemDef, left null).
    if (Params.Has(L"SpawnDirection"))
    {
        Params.Set(L"SpawnDirection", SpawnDirection);
    }
    if (EffectContainerSpecToApplyOnHit && Params.Has(L"EffectContainerSpecToApplyOnHit"))
    {
        Params.CopyStruct(L"EffectContainerSpecToApplyOnHit", EffectContainerSpecToApplyOnHit);
    }
    if (EffectContainerSpecToApplyOnExplode && Params.Has(L"EffectContainerSpecToApplyOnExplode"))
    {
        Params.CopyStruct(L"EffectContainerSpecToApplyOnExplode", EffectContainerSpecToApplyOnExplode);
    }
    if (Params.Has(L"bUseDefaultPhysics"))
    {
        Params.Set(L"bUseDefaultPhysics", bUseDefaultPhysics);
    }
    if (Params.Has(L"HomingTarget"))
    {
        Params.Set(L"HomingTarget", HomingTarget);
    }
    if (Params.Has(L"InitialSpeed"))
    {
        Params.Set(L"InitialSpeed", InitialSpeed);
    }
    if (Params.Has(L"GravityScale"))
    {
        Params.Set(L"GravityScale", GravityScale);
    }
    if (Params.Has(L"ChargePercent"))
    {
        Params.Set(L"ChargePercent", ChargePercent);
    }
    return Params.Call(LibraryDefault) ? Params.Take<AActor*>(L"ReturnValue") : nullptr;
}

bool UFortKismetLibrary::HasForceRemoval()
{
    static const bool bHasForceRemoval = StaticFunction_K2_RemoveItemFromPlayer()->FindPropertyByName(FName(L"bForceRemoval", FNAME_Find)) != nullptr;
    return bHasForceRemoval;
}

int32_t UFortKismetLibrary::K2_RemoveItemFromPlayerHK(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t AmountToRemove, bool bForceRemoval)
{
    return K2_RemoveItemFromPlayer(PlayerController, ItemDefinition, AmountToRemove, HasForceRemoval() && bForceRemoval);
}

bool UFortKismetLibrary::HasItemLevel()
{
    static const bool bHasItemLevel = StaticFunction_GiveItemToInventoryOwner()->FindPropertyByName(FName(L"ItemLevel", FNAME_Find)) != nullptr;
    return bHasItemLevel;
}

// AFortPlayerControllerGameplay's GhostModeRepData.GhostModeItemDef; -1 where the build has none.
static ptrdiff_t GhostModeItemDefOffset()
{
    static const ptrdiff_t Offset = []() -> ptrdiff_t
    {
        UClass* const Class = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortPlayerControllerGameplay");
        UScriptStruct* const Struct = FindObject<UScriptStruct>(nullptr, L"/Script/FortniteGame.GhostModeRepData");
        const UProperty* const RepData = Class ? Class->FindPropertyByName(FName(L"GhostModeRepData", FNAME_Find)) : nullptr;
        const UProperty* const ItemDef = Struct ? Struct->FindPropertyByName(FName(L"GhostModeItemDef", FNAME_Find)) : nullptr;
        return RepData && ItemDef ? RepData->GetOffset_ForInternal() + ItemDef->GetOffset_ForInternal() : -1;
    }();
    return Offset;
}

// Core's names for the calls 16.00 has inlined away. StartGhostMode's give, on the authority only (it tested the role): one item, with
// the notification, of the item's own level.
static void GiveGhostModeItem(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemProvidingGhostMode)
{
    UFortKismetLibrary::GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface>(reinterpret_cast<UObject*>(PlayerController), nullptr), ItemProvidingGhostMode, 1, true, -1);
}

// EndGhostMode takes the item, all of it and forced, before anything else (15.21 0x2C7B1A0).
static void (*EndGhostModeOG)(AFortPlayerController* PlayerController) = nullptr;
static void EndGhostModeCall(AFortPlayerController* PlayerController)
{
    if (PlayerController && PlayerController->Role == ROLE_Authority)
    {
        if (UFortWorldItemDefinition* const Item = *reinterpret_cast<UFortWorldItemDefinition**>(reinterpret_cast<uint8_t*>(PlayerController) + GhostModeItemDefOffset()))
        {
            UFortKismetLibrary::K2_RemoveItemFromPlayer(PlayerController, Item, -1, true);
        }
    }
    EndGhostModeOG(PlayerController);
}

void UFortKismetLibrary::GiveItemToInventoryOwnerHK(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, int32_t ItemLevel)
{
    GiveItemToInventoryOwner(InventoryOwner, ItemDefinition, NumberToGive, bNotifyPlayer, HasItemLevel() ? ItemLevel : 1);
}

void UFortKismetLibrary::K2_RemoveItemFromAllPlayers(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t AmountToRemove)
{
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !ItemDefinition)
    {
        return;
    }

    for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
    {
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(Iterator->Get()));
        if (PlayerController)
        {
            K2_RemoveItemFromPlayer(PlayerController, ItemDefinition, AmountToRemove);
        }
    }
#endif
}

UFortWorldItemDefinition* UFortKismetLibrary::K2_GetResourceItemDefinition(uint8_t ResourceType)
{
    // The game data's item of each resource type, as a harvested piece gives (ABuildingSMActor::OnDamageServer).
    UFortGameData* GameData = UFortAssetManager::Get().GetGameData();
    if (!GameData)
    {
        return nullptr;
    }
    if (ResourceType == EFortResourceType::GetWood())
    {
        return GameData->GetWoodItemDefinition();
    }
    if (ResourceType == EFortResourceType::GetStone())
    {
        return GameData->GetStoneItemDefinition();
    }
    if (ResourceType == EFortResourceType::GetMetal())
    {
        return GameData->GetMetalItemDefinition();
    }
    if (ResourceType == EFortResourceType::GetPermanite())
    {
        return GameData->GetPermaniteItemDefinition();
    }
    // 11.20's Round Settings device gives gold per round through K2_GiveBuildingResource (BP_RoundSettings' HandleInWarmup).
    static const uint8_t GoldCurrency = EFortResourceType::StaticEnumInfo().FindValue(L"GoldCurrency");
    if (GoldCurrency != Reflection::InvalidEnumValue && ResourceType == GoldCurrency)
    {
        return GameData->GetGoldCurrencyItemDefinition();
    }
    return nullptr;
}

void UFortKismetLibrary::K2_GiveBuildingResource(AFortPlayerController* Controller, uint8_t ResourceType, int32_t ResourceAmount)
{
#if WITH_SERVER_CODE
    // The client builds strip its body: 6.21's exec (0x1553060) steps its three parameters and calls the shared empty
    // function. 6.20's and 6.21's Playground building challenges (MinigameMode_BuildTheStructure: Build The Box, Ramp,
    // Tower and Llama) call it from their K2_PreGameTransitionEvent's GiveWood: K2_RemoveItemFromPlayer takes all of the
    // player's wood, then this gives AmmountOfWood (500) of it back. Stripped, starting a building challenge only took
    // the player's wood (CoreV2 #438). 🟡 The body is inferred from its parameters: the resource type's item, given as a
    // harvest gives it.
    UFortWorldItemDefinition* ResourceItem = K2_GetResourceItemDefinition(ResourceType);
    if (!Controller || !ResourceItem || ResourceAmount <= 0)
    {
        return;
    }
    K2_GiveItemToPlayer(Controller, ResourceItem, ResourceAmount, false);
#endif
}

AFortPickup* UFortKismetLibrary::K2_SpawnPickupInWorld(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss, bool bRandomRotation, bool bBlockedFromAutoPickup, int32_t PickupInstigatorHandle,
    int32_t SourceType, uint8_t Source, AFortPlayerController* OptionalOwnerPC, bool bPickupOnlyRelevantToOwner)
{
    return K2_SpawnPickupInWorldWithClass(WorldContextObject, ItemDefinition, nullptr, NumberToSpawn, Position, Direction, OverrideMaxStackCount, bToss, bRandomRotation, bBlockedFromAutoPickup,
        PickupInstigatorHandle, SourceType, Source, OptionalOwnerPC, bPickupOnlyRelevantToOwner);
}

AFortPickup* UFortKismetLibrary::K2_SpawnPickupInWorldCall(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss, bool bRandomRotation, bool bBlockedFromAutoPickup, int32_t PickupInstigatorHandle,
    uint8_t SourceType, uint8_t Source, AFortPlayerController* OptionalOwnerPC, bool bPickupOnlyRelevantToOwner)
{
    // The call passes what the build's native takes, the parameters its UFunction has (as the exec reads them). 12.21's
    // ItemDropOnDeath drop (CL-12353830 0x1A1B8B0, calls 0x1A1BBD2 and 0x1A1C218; 12.10 0x19B2A72 and 0x19B30B8) passes
    // fourteen: handle INDEX_NONE, SourceType Tossed (0x10, a byte store), Source Unset, no owner and
    // bPickupOnlyRelevantToOwner true. CreateFromData (12.21 0x1EFC9F0) ors SourceType into the pickup's
    // PickupSourceTypeFlags; it applies bOnlyRelevantToOwner only with an owner, so without one the flag changes nothing.
    static const bool bHasPickupInstigatorHandle = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"PickupInstigatorHandle", FNAME_Find)) != nullptr;
    static const bool bHasSource = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"SourceType", FNAME_Find)) != nullptr;
    static const bool bHasOptionalOwnerPC = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"OptionalOwnerPC", FNAME_Find)) != nullptr;
    return K2_SpawnPickupInWorld(WorldContextObject, ItemDefinition, NumberToSpawn, Position, Direction, OverrideMaxStackCount, bToss, bRandomRotation, bBlockedFromAutoPickup,
        bHasPickupInstigatorHandle ? PickupInstigatorHandle : -1, bHasSource ? static_cast<int32_t>(SourceType) : -1, bHasSource ? Source : 0,
        bHasOptionalOwnerPC ? OptionalOwnerPC : nullptr, bHasOptionalOwnerPC && bPickupOnlyRelevantToOwner);
}

AFortPickup* UFortKismetLibrary::K2_SpawnPickupInWorldWithClass(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, UClass* PickupClass, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss, bool bRandomRotation, bool bBlockedFromAutoPickup, int32_t PickupInstigatorHandle,
    int32_t SourceType, uint8_t Source, AFortPlayerController* OptionalOwnerPC, bool bPickupOnlyRelevantToOwner)
{
    // bBlockedFromAutoPickup (5.30): 5.30's native is cut (the exec calls a return-0 stub) and its AFortPickup has no
    // member the flag lands on, so it's taken for the call's sake and left unused.
    (void)bBlockedFromAutoPickup;
#if WITH_SERVER_CODE
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || !ItemDefinition || NumberToSpawn <= 0)
    {
        return nullptr;
    }

    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    FFortItemEntry::Construct(ItemEntry, ItemDefinition, NumberToSpawn, 0);
    // Battle Royale's supply drop (AthenaSupplyDrop_02) spawns its loot through here: its weapons come loaded (#85).
    if (AFortGameModeAthena::GetCurrent(World))
    {
        ItemEntry->LoadFullClip();
    }
    // 9.10's Creative Item Spawner passes its trap's tracked index (Minigame_Spawner_Component's GetInstigatorHandle).
    // The entry carries it as a state value: AFortPickupCreative (9.10 0x10FFD20) takes it as its PickupInstigatorIndex,
    // binds the registry's delegates and calls the instigator's ApplyToPickup, where the spawner binds the pickup's
    // OnPickup; AFortWeapon::GetPickupInstigatorData (0x19EAE50) reads it on the weapon's entry. Builds without the
    // parameter pass INDEX_NONE (or nothing, in the redirected mutator calls), so the value is only used where it exists.
    static const uint8_t PickupInstigatorHandleState = EFortItemEntryState::StaticEnumInfo().FindValue(L"PickupInstigatorHandle");
    static const bool bHasPickupInstigatorHandle = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"PickupInstigatorHandle", FNAME_Find)) != nullptr;
    if (bHasPickupInstigatorHandle && PickupInstigatorHandle != -1 && PickupInstigatorHandleState != Reflection::InvalidEnumValue)
    {
        ItemEntry->SetStateValue(EFortItemEntryState{ PickupInstigatorHandleState }, PickupInstigatorHandle);
    }

    const FRotator SpawnRotation = Direction.Rotation();
    AFortPickup* Pickup = AFortPickup::CreatePickup(World, *ItemEntry, &Position, &SpawnRotation, OptionalOwnerPC, PickupClass, SourceType, Source, bPickupOnlyRelevantToOwner);
    EntryStruct->DestroyStruct(ItemEntry);

    // 3.0 replicates the choice on the pickup (AFortPickup::bRandomRotation).
    if (Pickup && bRandomRotation && AFortPickup::HasRandomRotation())
    {
        Pickup->bRandomRotation = true;
    }

    // Every pickup spawned here goes through TossPickup, with the caller's bToss (1.8 gave both functions the parameter;
    // before 1.8 every pickup spawned here is tossed). bToss false is a pickup placed on Position rather than flown
    // there: the toss (7.20's AFortPickup slot 0xD6, 0x114AEF0) then starts it at FinalLocation instead of where it is.
    // A pickup that never reaches the toss isn't set up as one: its constructor (7.20 0x1146930) spawns it dormant
    // (NetDormancy DORM_DormantAll) with its TouchCapsule's collision off; only TossPickup wakes it (0x1165BB0), and
    // only SetupForMovementCompToss (0x1164720) gives the capsule the FortPickup profile, on the server and, from the
    // replicated PickupLocationData (OnRep_PickupLocationData, 0x115F660), on clients. 7.00+ Creative's Item Spawner
    // (#485) spawns its items with bToss false, and players never got them.
    if (Pickup)
    {
        Pickup->TossPickup(Position, nullptr, OverrideMaxStackCount, bToss, SourceType >= 0 ? static_cast<uint8_t>(SourceType) : 0);
    }

    // 7.00+ Creative (#485): an Item Spawner's Minigame_Spawner_Component spawns its items here (its Spawn event, from
    // the spawner's MinigameStartedDelegate and its SpawnTimer; 9.00's through K2_SpawnPickupInWorldWithClass). Said in the log, so a report of a spawner that drops
    // nothing shows whether the server spawned the item.
    static UClass* const SpawnerComponentClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortMinigameSpawnerComponent");
    if (SpawnerComponentClass && WorldContextObject->IsA(SpawnerComponentClass))
    {
        const FVector Where = Pickup ? Pickup->GetTransform().GetLocation() : Position;
        UE_LOG(LogFort, Log, TEXT("Minigame: %s's item spawner spawns %d %s as %s at (%.0f, %.0f, %.0f)"), *GetNameSafe(WorldContextObject->GetOuter()), NumberToSpawn,
            *ItemDefinition->GetName(), *GetNameSafe(reinterpret_cast<UObject*>(Pickup)), Where.X, Where.Y, Where.Z);
    }
    return Pickup;
#else
    return nullptr;
#endif
}

AFortPickup* UFortKismetLibrary::SpawnItemVariantPickupInWorld(UObject* WorldContextObject, UFortWorldItemDefinition* WorldItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount,
    bool bToss, bool bRandomRotation, bool bBlockedFromAutoPickup, int32_t PickupInstigatorHandle, uint8_t SourceType, uint8_t Source, AFortPlayerController* OptionalOwnerPC, bool bPickupOnlyRelevantToOwner,
    const FGameplayTagContainer& RequiredTags)
{
    // Best guess: no build on hand has the body (13.00's native and 21.40's, 0x149f007a0, are client stubs). It spawns as
    // K2_SpawnPickupInWorld does with the same values, then gives the item one of its variants. The fishing spot attaches
    // the pickup to its hook itself (K2_AttachToComponent) after this returns.
    AFortPickup* const Pickup = K2_SpawnPickupInWorld(WorldContextObject, WorldItemDefinition, NumberToSpawn, Position, Direction, OverrideMaxStackCount, bToss, bRandomRotation, bBlockedFromAutoPickup,
        PickupInstigatorHandle, static_cast<int32_t>(SourceType), Source, OptionalOwnerPC, bPickupOnlyRelevantToOwner);
#if WITH_SERVER_CODE
    if (const UFortItemDefToItemVariantDataMapping* const VariantMapping = Pickup ? UFortItemDefToItemVariantDataMapping::Get() : nullptr)
    {
        VariantMapping->PickVariantFor(Pickup->PrimaryPickupItemEntry, Pickup->GetWorld(), Position, RequiredTags);
    }
#endif
    return Pickup;
}

EFortDayPhase UFortKismetLibrary::GetCurrentDayPhase(UObject* WorldContextObject)
{
    Reflection::FParams Params(FindStaticFunction_GetCurrentDayPhase());
    Params.Set(L"WorldContextObject", WorldContextObject);
    return Params.Call(StaticClass()->GetDefaultObject()) ? Params.Take<EFortDayPhase>(L"ReturnValue") : EFortDayPhase::GetMorning();
}

bool UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(FName& OutLootTierKey, int32_t& OutLootTier, FName TierGroupName, int32_t WorldLevel, int32_t ForcedLootTier, const FGameplayTagContainer& ContextTags)
{
    TArray<FFortLootTierRow> Rows;
    float TotalWeight = 0.0f;
    UFortLootTier::GetLootTierRows(Rows, TotalWeight, TierGroupName, WorldLevel, -1, ContextTags, ELootQuotaLevel::GetUnlimited());

    // GA_Perk_H_DeadDrop_T01_C::CheckQuota asks for Destruction_OreMedium_NoQuota and Destruction_OreHigh_NoQuota. The tables
    // Core ships have no such group. Best guess from the name: the same rows, whatever their quota level.
    if (Rows.Num() == 0)
    {
        FString QuotaGroup = TierGroupName.ToString();
        if (QuotaGroup.RemoveFromEnd(L"_NoQuota"))
        {
            UFortLootTier::GetLootTierRows(Rows, TotalWeight, FName(*QuotaGroup), WorldLevel, -1, ContextTags, ELootQuotaLevel::GetNumLevels());
        }
    }

    if (ForcedLootTier != -1)
    {
        struct FTierGroup
        {
            int32_t LootTier;
            TArray<FFortLootTierRow> Rows;
            float Weight;
        };
        TArray<FTierGroup> Groups;
        for (const FFortLootTierRow& Row : Rows)
        {
            const int32_t LootTier = Row.LootTierData->LootTier;
            FTierGroup* Group = Groups.FindByPredicate([LootTier](const FTierGroup& Existing) { return Existing.LootTier == LootTier; });
            if (!Group)
            {
                Groups.Add({ LootTier, { Row }, Row.LootTierData->Weight });
            }
            else
            {
                Group->Rows.Add(Row);
                Group->Weight += Row.LootTierData->Weight;
            }
        }

        Rows.Reset();
        TotalWeight = 0.0f;
        int32_t LootTier = ForcedLootTier;
        do
        {
            const FTierGroup* Group = Groups.FindByPredicate([LootTier](const FTierGroup& Existing) { return Existing.LootTier == LootTier; });
            if (Group && Group->Rows.Num() > 0)
            {
                Rows = Group->Rows;
                TotalWeight = Group->Weight;
            }
            --LootTier;
        } while (LootTier >= 0 && Rows.Num() == 0);
    }

    return UFortLootTier::PickLootTierFromRows(OutLootTierKey, OutLootTier, TotalWeight, Rows, nullptr);
}

bool UFortKismetLibrary::PickLootDrops(TStructArray<FFortItemEntry>& OutLootToDrop, FName TierGroupName, int32_t WorldLevel, int32_t ForcedLootTier)
{
#if WITH_SERVER_CODE
    FName LootTierKey;
    int32_t LootTier = -1;
    const FGameplayTagContainer ContextTags;
    if (!PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, LootTier, TierGroupName, WorldLevel, ForcedLootTier, ContextTags))
    {
        return false;
    }
    return UFortLootPackage::PickLootDrops(OutLootToDrop, WorldLevel, LootTierKey, nullptr, ContextTags, false, false);
#else
    return false;
#endif
}

bool UFortKismetLibrary::PickLootDrops(UObject* WorldContextObject, TStructArray<FFortItemEntry>& OutLootToDrop, FName TierGroupName, int32_t WorldLevel, int32_t ForcedLootTier)
{
    // The match's named weights (8.51's Unvaulting's winner, AFortGameStateAthena::ModifyNamedWeights) go into the
    // Blueprints' rolls too: AthenaSupplyDrop_C's SpawnLoot picks Loot_AthenaSupplyDrop's packages here.
    TMap<FName, float> NamedWeights;
    AFortGameStateAthena::ModifyNamedWeights(WorldContextObject, NamedWeights);
    if (NamedWeights.Num() > 0)
    {
        return PickLootDropsWithNamedWeights(WorldContextObject, OutLootToDrop, TierGroupName, WorldLevel, NamedWeights, ForcedLootTier);
    }
    return PickLootDrops(OutLootToDrop, TierGroupName, WorldLevel, ForcedLootTier);
}

// The roll and the pickups of DropInstancedLoot(AtLocation). Epic's bodies are in no build Core has (12.21 strips
// both; the 21.40 PDB names them and UFortAnalytics::FireEvent_InstancedLootSpawned only). Best guess from the name and
// the data: "instanced" loot is each relevant player's own, so the tier group is rolled once for each of them and the
// pickups are spawned only relevant to that player and owned by them (AFortPickup::OptionalOwnerID, which the pickup's
// CanInteract compares with the taker's WorldPlayerId). Launch: the AI pawn's loot cone and speed for a pawn's drop, as
// its world items leave (AFortAIPawn::DropLoot), else the build's own toss onto DropLocation.
static TArray<AFortPickup*> DropInstancedLootFor(UWorld* World, AFortPawn* PawnContext, FName LootTierGroup, const TArray<AFortPlayerController*>& RelevantPlayers, bool bAllowCombining, const FVector& DropLocation, int32_t SourceTypeFlag)
{
    TArray<AFortPickup*> Pickups;
#if WITH_SERVER_CODE
    if (!World || LootTierGroup.IsNone() || RelevantPlayers.Num() == 0)
    {
        return Pickups;
    }
    AFortGameState* const GameState = Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState()));
    const int32_t WorldLevel = GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0;
    AFortAIPawn* const AIPawn = PawnContext ? Cast<AFortAIPawn>(reinterpret_cast<UObject*>(PawnContext)) : nullptr;
    const FRotator Rotation(0.0f, 0.0f, 0.0f);
    for (AFortPlayerController* const PlayerController : RelevantPlayers)
    {
        if (!PlayerController || PlayerController->GetWorld() != World)
        {
            continue;
        }
        const AFortPlayerState* const PlayerState = Cast<AFortPlayerState>(static_cast<APlayerState*>(PlayerController->PlayerState));
        TStructArray<FFortItemEntry> LootDrops{};
        UFortKismetLibrary::PickLootDrops(LootDrops, LootTierGroup, WorldLevel, -1);
        for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
        {
            const FFortItemEntry& Entry = LootDrops[Index];
            if (!Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition)))
            {
                continue;
            }
            AFortPickup* const Pickup = AFortPickup::CreatePickup(World, Entry, &DropLocation, &Rotation, PlayerController, nullptr, SourceTypeFlag, 0, true);
            if (!Pickup)
            {
                continue;
            }
            if (PlayerState && static_cast<int32_t>(Pickup->OptionalOwnerID) == -1)
            {
                Pickup->OptionalOwnerID = static_cast<int32_t>(PlayerState->WorldPlayerId);
            }
            if (AIPawn)
            {
                const float ConeHalfAngle = FMath::Max(static_cast<float>(AIPawn->LootDropConeHalfAngle), 0.0f) * 0.017453292f;
                const FVector Direction = UKismetMathLibrary::RandomUnitVectorInCone(FVector(0.0f, 0.0f, 1.0f), ConeHalfAngle);
                Pickup->TossFromContainer(DropLocation, Direction * static_cast<float>(AIPawn->LootDropSpeed));
            }
            else
            {
                Pickup->TossPickup(DropLocation, PawnContext, 0, true, SourceTypeFlag >= 0 ? static_cast<uint8_t>(SourceTypeFlag) : 0);
            }
            if (!bAllowCombining)
            {
                Pickup->SetCombinePickupsWhenTossCompletes(false);
            }
            Pickups.Add(Pickup);
        }
        LootDrops.Empty();
    }
    UE_LOG(LogFortKismetLibrary, Log, TEXT("DropInstancedLoot: %d pickup(s) of %s for %d player(s) at (%.0f, %.0f, %.0f) (world level %d)"), Pickups.Num(), *LootTierGroup.ToString(), RelevantPlayers.Num(),
        DropLocation.X, DropLocation.Y, DropLocation.Z, WorldLevel);
#endif
    return Pickups;
}

TArray<AFortPickup*> UFortKismetLibrary::DropInstancedLoot(AFortPawn* PawnContext, FName LootTierGroup, const TArray<AFortPlayerController*>& RelevantPlayers, bool bAllowCombining)
{
    if (!PawnContext)
    {
        return TArray<AFortPickup*>();
    }
    return DropInstancedLootFor(PawnContext->GetWorld(), PawnContext, LootTierGroup, RelevantPlayers, bAllowCombining, PawnContext->GetTransform().GetLocation(), -1);
}

TArray<AFortPickup*> UFortKismetLibrary::DropInstancedLootAtLocation(UObject* WorldContextObject, FName LootTierGroup, const TArray<AFortPlayerController*>& RelevantPlayers, bool bAllowCombining, const FVector& DropLocation, uint8_t SourceTypeFlag)
{
    return DropInstancedLootFor(WorldContextObject ? WorldContextObject->GetWorld() : nullptr, nullptr, LootTierGroup, RelevantPlayers, bAllowCombining, DropLocation, SourceTypeFlag);
}

TArray<AFortPickup*> UFortKismetLibrary::K2_SpawnPickupInWorldWithLootTier(UObject* WorldContextObject, FName LootTierName, const FVector& Position, int32_t OverrideMaxStackCount, bool bToss, uint8_t SourceType, uint8_t Source)
{
    TArray<AFortPickup*> Pickups;
#if WITH_SERVER_CODE
    // Epic's body is in no build Core has. Best guess from the parameters: PickLootDrops with the tier group's name, then a
    // pickup of each entry as K2_SpawnPickupInWorld spawns its one item.
    UWorld* const World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!World || LootTierName.IsNone())
    {
        return Pickups;
    }
    AFortGameState* const GameState = Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState()));
    TStructArray<FFortItemEntry> LootDrops{};
    PickLootDrops(WorldContextObject, LootDrops, LootTierName, GameState ? static_cast<int32_t>(GameState->WorldLevel) : 0, -1);
    const FRotator Rotation(0.0f, 0.0f, 0.0f);
    for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
    {
        const FFortItemEntry& Entry = LootDrops[Index];
        // The tables' empty rolls are an entry of none (WorldList.AthenaLoot.Empty).
        if (static_cast<int32_t>(Entry.Count) <= 0 || !Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition)))
        {
            continue;
        }
        if (AFortPickup* const Pickup = AFortPickup::CreatePickup(World, Entry, &Position, &Rotation, nullptr, nullptr, SourceType, Source))
        {
            Pickup->TossPickup(Position, nullptr, OverrideMaxStackCount, bToss, SourceType);
            Pickups.Add(Pickup);
        }
    }
    LootDrops.Empty();
    UE_LOG(LogFortKismetLibrary, Log, TEXT("K2_SpawnPickupInWorldWithLootTier: %s drops %d pickup(s) of %s"), *GetNameSafe(WorldContextObject), Pickups.Num(), *LootTierName.ToString());
#endif
    return Pickups;
}

bool UFortKismetLibrary::PickLootDropsWithNamedWeights(UObject* WorldContextObject, TStructArray<FFortItemEntry>& OutLootToDrop, FName TierGroupName, int32_t WorldLevel, const TMap<FName, float>& NamedWeightsMap, int32_t ForcedLootTier)
{
#if WITH_SERVER_CODE
    FName LootTierKey;
    int32_t LootTier = -1;
    const FGameplayTagContainer ContextTags;
    if (!PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, LootTier, TierGroupName, WorldLevel, ForcedLootTier, ContextTags))
    {
        return false;
    }
    return UFortLootPackage::PickLootDrops(OutLootToDrop, WorldLevel, LootTierKey, nullptr, ContextTags, false, false, &NamedWeightsMap);
#else
    return false;
#endif
}

bool UFortKismetLibrary::GetSafeZoneLocation(UObject* WorldContextObject, int32_t SafeZoneIndex, FVector& OutLocation)
{
    // The build's own, through its UFunction on the class default object (a static BlueprintCallable).
    UFunction* Function = FindStaticFunction_GetSafeZoneLocation();
    UObject* Default = Function && StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    if (!Default)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"SafeZoneIndex", SafeZoneIndex);
    Params.Call(Default);
    const bool* Result = Params.Get<bool>(L"ReturnValue");
    const FVector* Location = Params.Get<FVector>(L"OutLocation");
    if (!Result || !*Result || !Location)
    {
        return false;
    }
    OutLocation = *Location;
    return true;
}

bool UFortKismetLibrary::ApplyGlobalEnvironmentDamageToActor(AActor* DamageTargetActor, float EnvironmentDamage, UClass* EnvironmentDamageGE)
{
    UFunction* const Function = FindStaticFunction_ApplyGlobalEnvironmentDamageToActor();
    if (!Function || !DamageTargetActor)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    return Params.Set(L"DamageTargetActor", DamageTargetActor) && Params.Set(L"EnvironmentDamage", EnvironmentDamage) && Params.Set(L"EnvironmentDamageGE", EnvironmentDamageGE)
        && Params.Call(StaticClass()->GetDefaultObject());
}

bool UFortKismetLibrary::HasCreateTossAmmoPickup()
{
    static const bool bHas = FindStaticFunction_CreateTossAmmoPickupForWeaponItemDefinitionAtLocation() != nullptr;
    return bHas;
}

bool UFortKismetLibrary::HasTossPickupFromContainer()
{
    static const bool bHas = FindStaticFunction_TossPickupFromContainer() != nullptr;
    return bHas;
}

void UFortKismetLibrary::TossPickupFromContainer(UObject* WorldContextObject, AActor* Container, AFortPickup* Pickup, int32_t NumSteps, int32_t Step, float LootTossConeHalfAngle, const FRotator& LootTossDirection, float LootTossSpeed, bool bForceHidePickupMinimapIndicator)
{
    UFunction* Function = HasTossPickupFromContainer() ? FindStaticFunction_TossPickupFromContainer() : nullptr;
    UObject* Default = Function && StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    if (!Default || !Container || !Pickup)
    {
        return;
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"Container", Container);
    Params.Set(L"Pickup", Pickup);
    Params.Set(L"NumSteps", NumSteps);
    Params.Set(L"Step", Step);
    Params.Set(L"LootTossConeHalfAngle", LootTossConeHalfAngle);
    Params.Set(L"LootTossDirection", LootTossDirection);
    Params.Set(L"LootTossSpeed", LootTossSpeed);
    Params.Set(L"bForceHidePickupMinimapIndicator", bForceHidePickupMinimapIndicator);
    Params.Call(Default);
}

bool UFortKismetLibrary::ShouldTossAmmoForWeaponPickup()
{
    if (!HasCreateTossAmmoPickup())
    {
        return false;
    }
    static IConsoleVariable* AmmoDroppedFromContainers = IConsoleManager::Get().FindConsoleVariable(L"Athena.bAmmoDroppedFromContainersForWeaponPickup");
    return !AmmoDroppedFromContainers || AmmoDroppedFromContainers->GetInt() != 0;
}

AFortPickup* UFortKismetLibrary::CreateTossAmmoPickupForWeaponItemDefinitionAtLocation(UObject* WorldContextObject, const UFortWeaponItemDefinition* WeaponItemDefinition, const FGameplayTagContainer& SourceTags, const FVector& Location, uint8_t SourceTypeFlag, uint8_t SpawnSource)
{
    UFunction* Function = HasCreateTossAmmoPickup() ? FindStaticFunction_CreateTossAmmoPickupForWeaponItemDefinitionAtLocation() : nullptr;
    UObject* Default = Function && StaticClass() ? StaticClass()->GetDefaultObject() : nullptr;
    UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
    if (!Default || !World || !WeaponItemDefinition)
    {
        return nullptr;
    }
    // The UFunction returns nothing; the pickup is the one AFortPickup the call spawns (callers that keep their
    // pickups, the floor loot's spots, keep it too).
    AFortPickup* Spawned = nullptr;
    AFortPickup** SpawnedPtr = &Spawned;
    const FDelegateHandle Handle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([SpawnedPtr](AActor* Actor)
    {
        if (!*SpawnedPtr)
        {
            *SpawnedPtr = Cast<AFortPickup>(reinterpret_cast<UObject*>(Actor));
        }
    }));
    Reflection::FParams Params(Function, true);
    Params.Set(L"WorldContextObject", WorldContextObject);
    Params.Set(L"WeaponItemDefinition", WeaponItemDefinition);
    Params.CopyStruct(L"SourceTags", &SourceTags);
    Params.Set(L"Location", Location);
    Params.Set(L"SourceTypeFlag", SourceTypeFlag);
    Params.Set(L"SpawnSource", SpawnSource);
    Params.Call(Default);
    if (Handle.IsValid())
    {
        World->RemoveOnActorSpawnedHandler(Handle);
    }
    return Spawned;
}

DEFINE_FUNCTION(UFortKismetLibrary::execGetAIDirector)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<AFortAIDirector**>(RESULT_PARAM) = GetAIDirector(Z_Param_WorldContextObject);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execGetAIGoalManager)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<AFortAIGoalManager**>(RESULT_PARAM) = GetAIGoalManager(Z_Param_WorldContextObject);
    P_NATIVE_END;
}

// A foraged item's actor (15.10: CBGA_Parent's Gather gives each of its loot drops to the player).
static bool IsConsumableActor(const UObject* Giver)
{
    static UClass* const ConsumableClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.BuildingGameplayActorConsumable");
    return Giver && ConsumableClass && Giver->IsA(ConsumableClass);
}

// An actor picked up through its own Blueprint gives its item here (13.40's Gas Can, BGA_Petrol_Pickup; 13.20's bouncer and remote
// explosive). With a full backpack its client lets the player take it only where the held item can go (CountInventoryOverflowFromAddingItem
// with bFromPickup, 13.40 0x294BA30 -> AFortPlayerControllerAthena's 0x1F44D50), so the server swaps, as for a pickup. Without it the item
// went past the backpack, where Battle Royale shows nothing. Only a BuildingGameplayActor's give: Creative's devices are props, and
// loadouts, abilities and game modes give items the player didn't pick up. Not a foraged item's (IsConsumableActor): its
// Blueprint asks for no room, and what doesn't fit drops (DropsGiveOverflow).
static bool SwapForGivingActor(const UObject* Giver, UObject* InventoryOwner, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, int32_t Level)
{
#if WITH_SERVER_CODE
    static UClass* const GameplayActorClass = FindObject<UClass>(nullptr, L"/Script/FortniteGame.BuildingGameplayActor");
    AFortPlayerController* const PlayerController = Giver && GameplayActorClass && Giver->IsA(GameplayActorClass) && !IsConsumableActor(Giver) ? Cast<AFortPlayerController>(InventoryOwner) : nullptr;
    if (!PlayerController || !ItemDefinition || NumberToGive <= 0 || !AFortGameModeAthena::GetCurrent(PlayerController))
    {
        return false;
    }
    FStructOnScope EntryStorage(FFortItemEntry::StaticStruct());
    FFortItemEntry* const ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetStructMemory());
    FFortItemEntry::Construct(ItemEntry, ItemDefinition, NumberToGive, FMath::Max(Level, 0));
    return AFortPickup::DropHeldItemForSwap(PlayerController, *ItemEntry);
#else
    return false;
#endif
}

// An ability (GA_Athena_Fireflies_Grant's jar) or a foraged item's actor gives a player an item there is no room for: it drops
// at the pawn instead of lying past the backpack, where Battle Royale shows nothing. Best guess, the give's body is cut (21.40 0x149EE8BD0). Epic
// likely asked CountInventoryOverflowFromAddingItem (13.40 0x294BA30), whose IsItemDescriptionAllowedInOverflow (21.40's
// name, 13.40 0x1F44D50) refuses a weapon or consumable while the held item can't be replaced (the pickaxe). While it can,
// bDropCurrentItemOnOverflow, on by default, suggests that Epic dropped the held item; here it stays, as the player asked
// for no swap. A gadget is its ability's own equipment (the Shadow Bomb's) and stays past the backpack.
static bool DropsGiveOverflow(const UObject* Giver, UObject* InventoryOwner, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive)
{
#if WITH_SERVER_CODE
    const AFortPlayerController* const PlayerController = Cast<UGameplayAbility>(Giver) || IsConsumableActor(Giver) ? Cast<AFortPlayerController>(InventoryOwner) : nullptr;
    return PlayerController && PlayerController->MyFortPawn && AFortGameModeAthena::GetCurrent(PlayerController)
        && ItemDefinition && !Cast<UFortGadgetItemDefinition>(ItemDefinition) && UFortWorldItemDefinition::HasForceStayInOverflow()
        && ItemDefinition->bInventorySizeLimited && !ItemDefinition->bForceIntoOverflow && !ItemDefinition->bForceStayInOverflow
        && ItemDefinition->bCanBeDropped && !ItemDefinition->ShouldDestroyOnDrop(NumberToGive);
#else
    return false;
#endif
}

DEFINE_FUNCTION(UFortKismetLibrary::execGiveItemToInventoryOwner)
{
    // 8.20 added ItemLevel (CL-5625478's exec, 0x1892310, reads five parameters). Reading four left the call's bytecode
    // on it: P_FINISH stepped over its EX_IntConst token and the script ran the -1 that Blueprints pass as code ("Unknown
    // code token FF"). Creative's Athena_PlayerController GrantItem (entering an island, #556) and the item spawner's
    // GiveAdditionalAmmo (picking up from it, #561) killed the server that way.
    P_GET_TINTERFACE(IFortInventoryOwnerInterface, Z_Param_InventoryOwner);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToGive);
    P_GET_UBOOL(Z_Param_bNotifyPlayer);
    int32_t Z_Param_ItemLevel = 1;
    if (HasItemLevel())
    {
        P_GET_PROPERTY(UIntProperty, Z_Param_ItemLevelParam);
        Z_Param_ItemLevel = Z_Param_ItemLevelParam;
    }
    // 9.20 (CL-6822798) adds PickupInstigatorHandle after it, so the same crash came back. It is the tracked index of a
    // device's item (the Capture Item Spawner's flag), used where the registry is restored (11.00).
    int32_t Z_Param_PickupInstigatorHandle = -1;
    static const bool bHasPickupInstigatorHandle = StaticFunction_GiveItemToInventoryOwner()->FindPropertyByName(FName(L"PickupInstigatorHandle", FNAME_Find)) != nullptr;
    if (bHasPickupInstigatorHandle)
    {
        P_GET_PROPERTY(UIntProperty, Z_Param_PickupInstigatorHandleParam);
        Z_Param_PickupInstigatorHandle = Z_Param_PickupInstigatorHandleParam;
    }
    // 16.20 (CL-15987165) adds bUseItemPickupAnalyticEvent after it, for Epic's analytics.
    static const bool bHasUseItemPickupAnalyticEvent = StaticFunction_GiveItemToInventoryOwner()->FindPropertyByName(FName(L"bUseItemPickupAnalyticEvent", FNAME_Find)) != nullptr;
    if (bHasUseItemPickupAnalyticEvent)
    {
        P_GET_UBOOL(Z_Param_bUseItemPickupAnalyticEvent);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    const bool bSwapped = SwapForGivingActor(P_STACK.Object, Z_Param_InventoryOwner.GetObject(), Z_Param_ItemDefinition, Z_Param_NumberToGive, Z_Param_ItemLevel);
    GiveItemToInventoryOwner(Z_Param_InventoryOwner, Z_Param_ItemDefinition, Z_Param_NumberToGive, Z_Param_bNotifyPlayer, Z_Param_ItemLevel,
        GivesLoadedWeapons(Z_Param_InventoryOwner.GetObject()), DropsGiveOverflow(P_STACK.Object, Z_Param_InventoryOwner.GetObject(), Z_Param_ItemDefinition, Z_Param_NumberToGive),
        Z_Param_PickupInstigatorHandle);
    if (bSwapped && AFortPlayerController::FindStaticFunction_ClientEquipItem())
    {
        // The swapped-in item goes into the player's hands (AFortPickup::GivePickupToPlayer). The give adds new items at the end.
        AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(Z_Param_InventoryOwner.GetObject());
        const TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(static_cast<AFortInventory*>(PlayerController->WorldInventory)->Inventory).ItemInstances;
        for (int32_t Index = Instances.Num() - 1; Index >= 0; --Index)
        {
            if (!Instances[Index])
            {
                continue;
            }
            const FFortItemEntry& Entry = Instances[Index]->ItemEntry;
            if (static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == Z_Param_ItemDefinition && !Entry.inventory_overflow_date)
            {
                PlayerController->ClientEquipItem(Entry.ItemGuid, true);
                break;
            }
        }
    }
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execAddRegenItemToInventoryOwner)
{
    P_GET_TINTERFACE(IFortInventoryOwnerInterface, Z_Param_InventoryOwner);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_RegenItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToGive);
    P_GET_UBOOL(Z_Param_bNotifyPlayer);
    // Not a parameter before 8.20 (7.40's exec 0x171CD90 steps four).
    static const bool bHasResetRegenCooldown = StaticFunction_AddRegenItemToInventoryOwner()->FindPropertyByName(FName(L"bResetRegenCooldown", FNAME_Find)) != nullptr;
    bool Z_Param_bResetRegenCooldown = false;
    if (bHasResetRegenCooldown)
    {
        P_GET_UBOOL(Z_Param_bResetRegenCooldownParam);
        Z_Param_bResetRegenCooldown = Z_Param_bResetRegenCooldownParam;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    AddRegenItemToInventoryOwner(Z_Param_InventoryOwner, Z_Param_RegenItemDefinition, Z_Param_NumberToGive, Z_Param_bNotifyPlayer, Z_Param_bResetRegenCooldown);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_GiveItemToPlayer)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToGive);
    P_GET_UBOOL(Z_Param_bNotifyPlayer);
    P_FINISH;
    P_NATIVE_BEGIN;
    K2_GiveItemToPlayer(Z_Param_PlayerController, Z_Param_ItemDefinition, Z_Param_NumberToGive, Z_Param_bNotifyPlayer, 1, GivesLoadedWeapons(Z_Param_PlayerController));
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_GiveItemToAllPlayers)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToGive);
    P_GET_UBOOL(Z_Param_bNotifyPlayer);
    P_FINISH;
    P_NATIVE_BEGIN;
    K2_GiveItemToAllPlayers(Z_Param_WorldContextObject, Z_Param_ItemDefinition, Z_Param_NumberToGive, Z_Param_bNotifyPlayer);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_RemoveItemFromPlayer)
{
    // 3.2 added bForceRemoval (3.3's exec, 0x10C6710, reads four parameters). Reading three left the call's bytecode on
    // it, so P_FINISH stepped over its EX_True and the script loop spun on EX_EndFunctionParms, as K2_SpawnPickupInWorld's
    // did (#250): 3.3's Remote Explosives remove the emptied detonator with it true (GA_Athena_C4_Passive once the last
    // thrown charge has exploded, GAT_Athena_c4_Detonate after detonating with none left), and shooting a charge set
    // that off once the last one was thrown, which froze the server's game thread.
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_AmountToRemove);
    bool Z_Param_bForceRemoval = false;
    if (HasForceRemoval())
    {
        P_GET_UBOOL(Z_Param_bForceRemovalParam);
        Z_Param_bForceRemoval = Z_Param_bForceRemovalParam;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // A Blueprint spending a consumable it used: "cheat infiniteconsumables" (#155) keeps it, and the use counts as paid.
    // So does a gadget's charge for "cheat nocooldown" (#148).
    const bool bKeep = Z_Param_AmountToRemove > 0
        && (UFortCheatManager::KeepsConsumable(Z_Param_PlayerController, Z_Param_ItemDefinition) || UFortCheatManager::KeepsAbilityCharge(Z_Param_PlayerController, Z_Param_ItemDefinition));
#else
    const bool bKeep = false;
#endif
    *static_cast<int32_t*>(RESULT_PARAM) = bKeep ? Z_Param_AmountToRemove : K2_RemoveItemFromPlayer(Z_Param_PlayerController, Z_Param_ItemDefinition, Z_Param_AmountToRemove, Z_Param_bForceRemoval);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_RemoveItemFromPlayerByGuid)
{
    // 5.40's exec (0x145A840) reads the four parameters and calls the native.
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_STRUCT(FGuid, Z_Param_ItemGuid);
    P_GET_PROPERTY(UIntProperty, Z_Param_AmountToRemove);
    P_GET_UBOOL(Z_Param_bForceRemoval);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // As K2_RemoveItemFromPlayer's: a consumable a Blueprint spends stays for "cheat infiniteconsumables" (#155), and a
    // gadget's charge for "cheat nocooldown" (#148), the use counting as paid.
    const bool bKeep = Z_Param_PlayerController && Z_Param_AmountToRemove > 0
        && (UFortCheatManager::KeepsConsumable(Z_Param_PlayerController, Z_Param_ItemGuid) || UFortCheatManager::KeepsAbilityCharge(Z_Param_PlayerController, Z_Param_ItemGuid));
#else
    const bool bKeep = false;
#endif
    *static_cast<int32_t*>(RESULT_PARAM) = bKeep ? Z_Param_AmountToRemove : K2_RemoveItemFromPlayerByGuid(Z_Param_PlayerController, Z_Param_ItemGuid, Z_Param_AmountToRemove, Z_Param_bForceRemoval);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_RemoveFortItemFromPlayer)
{
    // 8.30's exec (0x1969D60) reads the four parameters and calls the native.
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_OBJECT(UFortItem, Z_Param_Item);
    P_GET_PROPERTY(UIntProperty, Z_Param_AmountToRemove);
    P_GET_UBOOL(Z_Param_bForceRemoval);
    P_FINISH;
    P_NATIVE_BEGIN;
#if WITH_SERVER_CODE
    // As K2_RemoveItemFromPlayerByGuid's: a consumable a Blueprint spends stays for "cheat infiniteconsumables" (#155), and a
    // gadget's charge for "cheat nocooldown" (#148), the use counting as paid.
    UFortWorldItem* WorldItem = Cast<UFortWorldItem>(Z_Param_Item);
    const bool bKeep = Z_Param_PlayerController && WorldItem && Z_Param_AmountToRemove > 0
        && (UFortCheatManager::KeepsConsumable(Z_Param_PlayerController, static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemGuid)
            || UFortCheatManager::KeepsAbilityCharge(Z_Param_PlayerController, static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemGuid));
#else
    const bool bKeep = false;
#endif
    *static_cast<int32_t*>(RESULT_PARAM) = bKeep ? Z_Param_AmountToRemove : K2_RemoveFortItemFromPlayer(Z_Param_PlayerController, Z_Param_Item, Z_Param_AmountToRemove, Z_Param_bForceRemoval);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_RemoveItemFromAllPlayers)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_AmountToRemove);
    P_FINISH;
    P_NATIVE_BEGIN;
    K2_RemoveItemFromAllPlayers(Z_Param_WorldContextObject, Z_Param_ItemDefinition, Z_Param_AmountToRemove);
    P_NATIVE_END;
}

// The parameters of 5.0 on, with the WorldContextObject.
DEFINE_FUNCTION(UFortKismetLibrary::execPickLootDrops)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    TStructArray<FFortItemEntry> OutLootToDropTemp{};
    TStructArray<FFortItemEntry>& Z_Param_Out_OutLootToDrop = P_STACK.StepCompiledInRef<UArrayProperty, TStructArray<FFortItemEntry>>(&OutLootToDropTemp);
    P_GET_PROPERTY(UNameProperty, Z_Param_TierGroupName);
    P_GET_PROPERTY(UIntProperty, Z_Param_WorldLevel);
    P_GET_PROPERTY(UIntProperty, Z_Param_ForcedLootTier);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = PickLootDrops(Z_Param_WorldContextObject, Z_Param_Out_OutLootToDrop, Z_Param_TierGroupName, Z_Param_WorldLevel, Z_Param_ForcedLootTier);
    P_NATIVE_END;
    OutLootToDropTemp.Empty();
}

DEFINE_FUNCTION(UFortKismetLibrary::execPickLootDropsWithNamedWeights)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    TStructArray<FFortItemEntry> OutLootToDropTemp{};
    TStructArray<FFortItemEntry>& Z_Param_Out_OutLootToDrop = P_STACK.StepCompiledInRef<UArrayProperty, TStructArray<FFortItemEntry>>(&OutLootToDropTemp);
    P_GET_PROPERTY(UNameProperty, Z_Param_TierGroupName);
    P_GET_PROPERTY(UIntProperty, Z_Param_WorldLevel);
    TMap<FName, float> NamedWeightsMapTemp;
    TMap<FName, float>& Z_Param_Out_NamedWeightsMap = P_STACK.StepCompiledInRef<UProperty, TMap<FName, float>>(&NamedWeightsMapTemp);
    P_GET_PROPERTY(UIntProperty, Z_Param_ForcedLootTier);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = PickLootDropsWithNamedWeights(Z_Param_WorldContextObject, Z_Param_Out_OutLootToDrop, Z_Param_TierGroupName, Z_Param_WorldLevel, Z_Param_Out_NamedWeightsMap, Z_Param_ForcedLootTier);
    P_NATIVE_END;
    OutLootToDropTemp.Empty();
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_SpawnPickupInWorld)
{
    // 1.8 added bToss (its exec, 0xB16580, reads seven parameters); 1.1 to 1.7.2 have six. Reading six left a 1.8 call's
    // bytecode on its last parameter: P_FINISH stepped over bToss's EX_True instead of EX_EndFunctionParms, and the
    // script loop then ran EX_EndFunctionParms as a statement, whose handler (0x1432C00) steps the code back onto itself.
    // The server's game thread spun there for good: the Save the World supply drop's SpawnTierDrops calls this with bToss
    // true when it is searched. 3.0 added bRandomRotation after it (its exec, 0x1046D70, reads eight), and reading seven
    // spun 3.0's game thread the same way when a quest prop dropped its quest item (#232: the harvesting quests'
    // InternalSpawnQuestItem calls this with bToss and bRandomRotation true). 5.30 added bBlockedFromAutoPickup after
    // that (CL-4305896's exec, 0x1443EB0, reads nine), and reading eight spun 5.30's game thread again when the Save the
    // World supply drop gadget's crate (B_SupplyDropPlacement_C) was searched: its SpawnTierDrops passes it false.
    static const bool bHasToss = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"bToss", FNAME_Find)) != nullptr;
    static const bool bHasRandomRotation = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"bRandomRotation", FNAME_Find)) != nullptr;
    static const bool bHasBlockedFromAutoPickup = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"bBlockedFromAutoPickup", FNAME_Find)) != nullptr;
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToSpawn);
    P_GET_STRUCT(FVector, Z_Param_Position);
    P_GET_STRUCT(FVector, Z_Param_Direction);
    P_GET_PROPERTY(UIntProperty, Z_Param_OverrideMaxStackCount);
    bool Z_Param_bToss = true;
    if (bHasToss)
    {
        P_GET_UBOOL(Z_Param_bTossParam);
        Z_Param_bToss = Z_Param_bTossParam;
    }
    bool Z_Param_bRandomRotation = false;
    if (bHasRandomRotation)
    {
        P_GET_UBOOL(Z_Param_bRandomRotationParam);
        Z_Param_bRandomRotation = Z_Param_bRandomRotationParam;
    }
    bool Z_Param_bBlockedFromAutoPickup = false;
    if (bHasBlockedFromAutoPickup)
    {
        P_GET_UBOOL(Z_Param_bBlockedFromAutoPickupParam);
        Z_Param_bBlockedFromAutoPickup = Z_Param_bBlockedFromAutoPickupParam;
    }
    // 9.10 added PickupInstigatorHandle after it (CL-6639283's exec, 0x1BAB370, reads ten).
    static const bool bHasPickupInstigatorHandle = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"PickupInstigatorHandle", FNAME_Find)) != nullptr;
    int32_t Z_Param_PickupInstigatorHandle = -1;
    if (bHasPickupInstigatorHandle)
    {
        P_GET_PROPERTY(UIntProperty, Z_Param_PickupInstigatorHandleParam);
        Z_Param_PickupInstigatorHandle = Z_Param_PickupInstigatorHandleParam;
    }
    // 9.30 added SourceType and Source after it (CL-7095426's exec, 0x1CE2EE0, reads twelve).
    static const bool bHasSource = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"SourceType", FNAME_Find)) != nullptr;
    int32_t Z_Param_SourceType = -1;
    uint8_t Z_Param_Source = 0;
    if (bHasSource)
    {
        P_GET_PROPERTY(UByteProperty, Z_Param_SourceTypeParam);
        P_GET_PROPERTY(UByteProperty, Z_Param_SourceParam);
        Z_Param_SourceType = Z_Param_SourceTypeParam;
        Z_Param_Source = Z_Param_SourceParam;
    }
    // 10.00 added OptionalOwnerPC and bPickupOnlyRelevantToOwner after them (CL-7704164's exec, 0x1DF4E90, reads
    // fourteen into the return-zero stub).
    static const bool bHasOptionalOwnerPC = StaticFunction_K2_SpawnPickupInWorld()->FindPropertyByName(FName(L"OptionalOwnerPC", FNAME_Find)) != nullptr;
    AFortPlayerController* Z_Param_OptionalOwnerPC = nullptr;
    bool Z_Param_bPickupOnlyRelevantToOwner = false;
    if (bHasOptionalOwnerPC)
    {
        P_GET_OBJECT(AFortPlayerController, Z_Param_OptionalOwnerPCParam);
        P_GET_UBOOL(Z_Param_bPickupOnlyRelevantToOwnerParam);
        Z_Param_OptionalOwnerPC = Z_Param_OptionalOwnerPCParam;
        Z_Param_bPickupOnlyRelevantToOwner = Z_Param_bPickupOnlyRelevantToOwnerParam;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<AFortPickup**>(RESULT_PARAM) = K2_SpawnPickupInWorld(Z_Param_WorldContextObject, Z_Param_ItemDefinition, Z_Param_NumberToSpawn, Z_Param_Position, Z_Param_Direction, Z_Param_OverrideMaxStackCount, Z_Param_bToss, Z_Param_bRandomRotation, Z_Param_bBlockedFromAutoPickup,
        Z_Param_PickupInstigatorHandle, Z_Param_SourceType, Z_Param_Source, Z_Param_OptionalOwnerPC, Z_Param_bPickupOnlyRelevantToOwner);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_SpawnPickupInWorldWithClass)
{
    // 6.00 to 9.01 have these ten parameters; 9.00's exec (0x1B0FCD0) reads them and returns the shared return-0 stub's
    // result. 9.10 adds PickupInstigatorHandle (CL-6639283's exec, 0x1BAB640, reads eleven); 9.30 SourceType and Source
    // (CL-7095426's exec, 0x1CE3230, reads thirteen into the return-zero stub).
    static const bool bHasPickupInstigatorHandle = StaticFunction_K2_SpawnPickupInWorldWithClass()->FindPropertyByName(FName(L"PickupInstigatorHandle", FNAME_Find)) != nullptr;
    static const bool bHasSource = StaticFunction_K2_SpawnPickupInWorldWithClass()->FindPropertyByName(FName(L"SourceType", FNAME_Find)) != nullptr;
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_ItemDefinition);
    P_GET_OBJECT(UClass, Z_Param_PickupClass);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToSpawn);
    P_GET_STRUCT(FVector, Z_Param_Position);
    P_GET_STRUCT(FVector, Z_Param_Direction);
    P_GET_PROPERTY(UIntProperty, Z_Param_OverrideMaxStackCount);
    P_GET_UBOOL(Z_Param_bToss);
    P_GET_UBOOL(Z_Param_bRandomRotation);
    P_GET_UBOOL(Z_Param_bBlockedFromAutoPickup);
    int32_t Z_Param_PickupInstigatorHandle = -1;
    if (bHasPickupInstigatorHandle)
    {
        P_GET_PROPERTY(UIntProperty, Z_Param_PickupInstigatorHandleParam);
        Z_Param_PickupInstigatorHandle = Z_Param_PickupInstigatorHandleParam;
    }
    int32_t Z_Param_SourceType = -1;
    uint8_t Z_Param_Source = 0;
    if (bHasSource)
    {
        P_GET_PROPERTY(UByteProperty, Z_Param_SourceTypeParam);
        P_GET_PROPERTY(UByteProperty, Z_Param_SourceParam);
        Z_Param_SourceType = Z_Param_SourceTypeParam;
        Z_Param_Source = Z_Param_SourceParam;
    }
    // 10.00's OptionalOwnerPC and bPickupOnlyRelevantToOwner (CL-7704164's exec, 0x1DF5260, reads fifteen).
    static const bool bHasOptionalOwnerPC = StaticFunction_K2_SpawnPickupInWorldWithClass()->FindPropertyByName(FName(L"OptionalOwnerPC", FNAME_Find)) != nullptr;
    AFortPlayerController* Z_Param_OptionalOwnerPC = nullptr;
    bool Z_Param_bPickupOnlyRelevantToOwner = false;
    if (bHasOptionalOwnerPC)
    {
        P_GET_OBJECT(AFortPlayerController, Z_Param_OptionalOwnerPCParam);
        P_GET_UBOOL(Z_Param_bPickupOnlyRelevantToOwnerParam);
        Z_Param_OptionalOwnerPC = Z_Param_OptionalOwnerPCParam;
        Z_Param_bPickupOnlyRelevantToOwner = Z_Param_bPickupOnlyRelevantToOwnerParam;
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<AFortPickup**>(RESULT_PARAM) = K2_SpawnPickupInWorldWithClass(Z_Param_WorldContextObject, Z_Param_ItemDefinition, Z_Param_PickupClass, Z_Param_NumberToSpawn, Z_Param_Position, Z_Param_Direction,
        Z_Param_OverrideMaxStackCount, Z_Param_bToss, Z_Param_bRandomRotation, Z_Param_bBlockedFromAutoPickup, Z_Param_PickupInstigatorHandle, Z_Param_SourceType, Z_Param_Source, Z_Param_OptionalOwnerPC,
        Z_Param_bPickupOnlyRelevantToOwner);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execSpawnItemVariantPickupInWorld)
{
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    static const bool bTakesParams = FindStaticFunction_SpawnItemVariantPickupInWorld()->FindPropertyByName(FName(L"Params", FNAME_Find)) != nullptr;
    if (bTakesParams)
    {
        FStructOnScope Z_Param_Params(FSpawnItemVariantParams::StaticStruct());
        P_STACK.StepCompiledIn<UStructProperty>(Z_Param_Params.GetStructMemory());
        P_FINISH;
        P_NATIVE_BEGIN;
        const FSpawnItemVariantParams& Params = *reinterpret_cast<const FSpawnItemVariantParams*>(Z_Param_Params.GetStructMemory());
        *static_cast<AFortPickup**>(RESULT_PARAM) = SpawnItemVariantPickupInWorld(Z_Param_WorldContextObject, Params.WorldItemDefinition, Params.NumberToSpawn, Params.Position, Params.Direction, Params.OverrideMaxStackCount,
            Params.bToss, Params.bRandomRotation, Params.bBlockedFromAutoPickup, Params.PickupInstigatorHandle, Params.SourceType, Params.Source, Params.OptionalOwnerPC, Params.bPickupOnlyRelevantToOwner, Params.RequiredTags);
        P_NATIVE_END;
        return;
    }
    // 13.00's exec (0xffff8008cb414f00, RVA 0x2DD4F00) steps these fourteen and calls the return-0 stub at +0x3B2.
    P_GET_OBJECT(UFortWorldItemDefinition, Z_Param_WorldItemDefinition);
    P_GET_PROPERTY(UIntProperty, Z_Param_NumberToSpawn);
    P_GET_STRUCT(FVector, Z_Param_Position);
    P_GET_STRUCT(FVector, Z_Param_Direction);
    P_GET_PROPERTY(UIntProperty, Z_Param_OverrideMaxStackCount);
    P_GET_UBOOL(Z_Param_bToss);
    P_GET_UBOOL(Z_Param_bRandomRotation);
    P_GET_UBOOL(Z_Param_bBlockedFromAutoPickup);
    P_GET_PROPERTY(UIntProperty, Z_Param_PickupInstigatorHandle);
    P_GET_PROPERTY(UByteProperty, Z_Param_SourceType);
    P_GET_PROPERTY(UByteProperty, Z_Param_Source);
    P_GET_OBJECT(AFortPlayerController, Z_Param_OptionalOwnerPC);
    P_GET_UBOOL(Z_Param_bPickupOnlyRelevantToOwner);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<AFortPickup**>(RESULT_PARAM) = SpawnItemVariantPickupInWorld(Z_Param_WorldContextObject, Z_Param_WorldItemDefinition, Z_Param_NumberToSpawn, Z_Param_Position, Z_Param_Direction, Z_Param_OverrideMaxStackCount, Z_Param_bToss,
        Z_Param_bRandomRotation, Z_Param_bBlockedFromAutoPickup, Z_Param_PickupInstigatorHandle, Z_Param_SourceType, Z_Param_Source, Z_Param_OptionalOwnerPC, Z_Param_bPickupOnlyRelevantToOwner);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_GiveBuildingResource)
{
    // 6.21's exec (0x1553060): the controller, the EFortResourceType byte and the amount.
    P_GET_OBJECT(AFortPlayerController, Z_Param_Controller);
    P_GET_PROPERTY(UByteProperty, Z_Param_ResourceType);
    P_GET_PROPERTY(UIntProperty, Z_Param_ResourceAmount);
    P_FINISH;
    P_NATIVE_BEGIN;
    K2_GiveBuildingResource(Z_Param_Controller, Z_Param_ResourceType, Z_Param_ResourceAmount);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execUpgradeAllWeaponsVerticalToRarity)
{
    // 14.10's exec (0x30B3C50): the controller and the EFortRarity byte. 15.00's (0x31E9190) steps a bThrottle after them,
    // whose use isn't known (no build has the body).
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_PROPERTY(UByteProperty, Z_Param_NewRarity);
    static const bool bHasThrottle = FindStaticFunction_UpgradeAllWeaponsVerticalToRarity()->NumParms == 4;
    if (bHasThrottle)
    {
        P_GET_UBOOL(Z_Param_bThrottle);
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<bool*>(RESULT_PARAM) = UpgradeAllWeaponsVerticalToRarity(Z_Param_PlayerController, Z_Param_NewRarity);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_RemoveItemsFromPlayerByIntStateValue)
{
    P_GET_OBJECT(AFortPlayerController, Z_Param_PlayerController);
    P_GET_PROPERTY(UByteProperty, Z_Param_StateType);
    P_GET_PROPERTY(UIntProperty, Z_Param_StateValue);
    P_GET_UBOOL(Z_Param_bForceRemoval);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<int32_t*>(RESULT_PARAM) = K2_RemoveItemsFromPlayerByIntStateValue(Z_Param_PlayerController, Z_Param_StateType, Z_Param_StateValue, Z_Param_bForceRemoval);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execSetExtendedSafeZoneInfo)
{
    // 14.40's exec (0x3100D50, shared with other functions of an object and a bool).
    P_GET_OBJECT(AActor, Z_Param_ControllerOrPawn);
    P_GET_UBOOL(Z_Param_bEnable);
    P_FINISH;
    P_NATIVE_BEGIN;
    SetExtendedSafeZoneInfo(Z_Param_ControllerOrPawn, Z_Param_bEnable);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execK2_SpawnPickupInWorldWithLootTier)
{
    // 14.00's exec (0x300A0D0) reads these seven.
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_PROPERTY(UNameProperty, Z_Param_LootTierName);
    P_GET_STRUCT(FVector, Z_Param_Position);
    P_GET_PROPERTY(UIntProperty, Z_Param_OverrideMaxStackCount);
    P_GET_UBOOL(Z_Param_bToss);
    P_GET_PROPERTY(UByteProperty, Z_Param_SourceType);
    P_GET_PROPERTY(UByteProperty, Z_Param_Source);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<TArray<AFortPickup*>*>(Z_Param__Result) = K2_SpawnPickupInWorldWithLootTier(Z_Param_WorldContextObject, Z_Param_LootTierName, Z_Param_Position, Z_Param_OverrideMaxStackCount, Z_Param_bToss, Z_Param_SourceType, Z_Param_Source);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execDropInstancedLoot)
{
    // 12.21's exec (0x...5FF28620): PawnContext, LootTierGroup, RelevantPlayers (a reference: stepped into a copy),
    // bAllowCombining.
    P_GET_OBJECT(AFortPawn, Z_Param_PawnContext);
    P_GET_PROPERTY(UNameProperty, Z_Param_LootTierGroup);
    TArray<AFortPlayerController*> Z_Param_RelevantPlayers;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_RelevantPlayers);
    P_GET_UBOOL(Z_Param_bAllowCombining);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<TArray<AFortPickup*>*>(Z_Param__Result) = DropInstancedLoot(Z_Param_PawnContext, Z_Param_LootTierGroup, Z_Param_RelevantPlayers, Z_Param_bAllowCombining);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UFortKismetLibrary::execDropInstancedLootAtLocation)
{
    // 12.21's exec (0x...5FF28800): WorldContextObject, LootTierGroup, RelevantPlayers, bAllowCombining, DropLocation,
    // SourceTypeFlag (EFortPickupSourceTypeFlag).
    P_GET_OBJECT(UObject, Z_Param_WorldContextObject);
    P_GET_PROPERTY(UNameProperty, Z_Param_LootTierGroup);
    TArray<AFortPlayerController*> Z_Param_RelevantPlayers;
    P_STACK.StepCompiledIn<UArrayProperty>(&Z_Param_RelevantPlayers);
    P_GET_UBOOL(Z_Param_bAllowCombining);
    P_GET_STRUCT(FVector, Z_Param_DropLocation);
    P_GET_PROPERTY(UByteProperty, Z_Param_SourceTypeFlag);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<TArray<AFortPickup*>*>(Z_Param__Result) = DropInstancedLootAtLocation(Z_Param_WorldContextObject, Z_Param_LootTierGroup, Z_Param_RelevantPlayers, Z_Param_bAllowCombining, Z_Param_DropLocation, Z_Param_SourceTypeFlag);
    P_NATIVE_END;
}

void UFortKismetLibrary::HookNatives()
{
    if (!Natives::FFrame_Step && !Finder::ResolveScriptFrame())
    {
        return;
    }

#if WITH_SERVER_CODE
    // 1.2 cut the loot roll: the exec calls a shared return-false stub instead of the native. 5.0's native takes the
    // WorldContextObject first (CL-4204761's exec calls it at 0x13B9876 with rcx = WorldContextObject, rdx = OutLootToDrop,
    // r8 = TierGroupName, r9d = WorldLevel and ForcedLootTier on the stack). Redirected to the four-parameter function,
    // every parameter was the one before it: the tier group was OutLootToDrop's address, no tier matched, and every
    // supply drop and Supply Llama opened onto nothing ("Failed to spawn tier 0 loot from Loot Crate.").
    bool bPickLootDropsRestored = false;
    if (uint8_t* PickLootDropsCall = Finder::ImplementationCall(StaticFunction_PickLootDrops()); PickLootDropsCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(PickLootDropsCall), 1, 5)))
    {
        const bool bHasWorldContext = StaticFunction_PickLootDrops()->FindPropertyByName(FName(L"WorldContextObject", FNAME_Find)) != nullptr;
        using FPickLootDrops = bool (*)(TStructArray<FFortItemEntry>&, FName, int32_t, int32_t);
        using FPickLootDropsWithWorldContext = bool (*)(UObject*, TStructArray<FFortItemEntry>&, FName, int32_t, int32_t);
        void* const Target = bHasWorldContext ? reinterpret_cast<void*>(static_cast<FPickLootDropsWithWorldContext>(&PickLootDrops)) : reinterpret_cast<void*>(static_cast<FPickLootDrops>(&PickLootDrops));
        Hooks::RedirectCall(bHasWorldContext ? L"UFortKismetLibrary::PickLootDrops (WorldContextObject)" : L"UFortKismetLibrary::PickLootDrops", PickLootDropsCall, Target);
        bPickLootDropsRestored = true;
    }
    // 16.00: the exec (0x4DA36AC) returns false by itself, with no call to redirect.
    else if (UFunction* const Function = StaticFunction_PickLootDrops(); Function->NumParms == 6 && Function->FindPropertyByName(FName(L"WorldContextObject", FNAME_Find)) && Finder::ExecHasNoBody(Function))
    {
        Function->SetNativeFunc(&execPickLootDrops);
        bPickLootDropsRestored = true;
        UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::PickLootDrops: native"));
    }
    if (bPickLootDropsRestored)
    {
        // Load (or, without them in the pak, create) the loot tables now, not from inside a level's PostLoad.
        if (UFortGameData* GameData = UFortAssetManager::Get().GetGameData())
        {
            GameData->GetLootTierDataTables();
        }
    }

    // 7.x's named-weight roll is cut the same way: 7.10's exec (0x15E0530) calls the shared return-false stub (0x2A7140),
    // so Frostnite's supply drops and its BluGlo drop (EndlessModeSupplyDrop_C's SpawnLoot) rolled nothing (#491).
    UFunction* PickLootDropsWithNamedWeightsFunction = FindStaticFunction_PickLootDropsWithNamedWeights();
    if (uint8_t* Call = PickLootDropsWithNamedWeightsFunction ? Finder::ImplementationCall(PickLootDropsWithNamedWeightsFunction) : nullptr; Call && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Call), 1, 5)))
    {
        Hooks::RedirectCall(L"UFortKismetLibrary::PickLootDropsWithNamedWeights", Call, reinterpret_cast<void*>(&PickLootDropsWithNamedWeights));
    }
    else if (PickLootDropsWithNamedWeightsFunction && PickLootDropsWithNamedWeightsFunction->NumParms == 7 && Finder::ExecHasNoBody(PickLootDropsWithNamedWeightsFunction))
    {
        PickLootDropsWithNamedWeightsFunction->SetNativeFunc(&execPickLootDropsWithNamedWeights);
        UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::PickLootDropsWithNamedWeights: native"));
    }

    // ABuildingItemCollectorActor's deposit calls the folded native directly instead of the UFunction.
    UFunction* RemoveItemFromPlayer = StaticFunction_K2_RemoveItemFromPlayer();
    const uintptr_t RemoveItemFromPlayerExec = RemoveItemFromPlayer ? reinterpret_cast<uintptr_t>(RemoveItemFromPlayer->GetNativeFunc()) : 0;
    const uintptr_t RemoveItemFromPlayerExecEnd = RemoveItemFromPlayerExec ? Finder::FunctionEnd(RemoveItemFromPlayerExec) : 0;
    const std::vector<std::pair<uintptr_t, uintptr_t>> RemoveItemFromPlayerExecCalls = RemoveItemFromPlayerExecEnd > RemoveItemFromPlayerExec ? Finder::DirectCalls(RemoveItemFromPlayerExec, RemoveItemFromPlayerExecEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>();
    const uintptr_t RemoveItemFromPlayerNative = RemoveItemFromPlayerExecCalls.empty() ? 0 : RemoveItemFromPlayerExecCalls.back().second;
    if (!RemoveItemFromPlayerNative || RemoveItemFromPlayerNative == reinterpret_cast<uintptr_t>(Natives::FFrame_Step) || RemoveItemFromPlayerNative == reinterpret_cast<uintptr_t>(Natives::FFrame_StepExplicitProperty))
    {
        // 16.00: its own callers have the empty body inlined, so only the UFunction's callers get Core's (below).
        if (!Finder::ExecHasNoBody(RemoveItemFromPlayer))
        {
            UE_LOG(LogFort, Error, TEXT("Finder: UFortKismetLibrary::K2_RemoveItemFromPlayer native not found"));
        }
    }
    else
    {
        for (const uintptr_t Site : Finder::CallsTo(RemoveItemFromPlayerNative, false))
        {
            Hooks::RedirectCall(L"UFortKismetLibrary::K2_RemoveItemFromPlayer", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&K2_RemoveItemFromPlayerHK));
        }
    }

    // With the classes' item handles (10.40 0x161DF10 is 11.01's body). Only the exec's call: the folded native is another
    // UFunction's too (K2_RemoveItemsFromPlayerByNameStateValue's, 11.01 0x1FF9800).
    UFunction* const RemoveByIntState = FindStaticFunction_K2_RemoveItemsFromPlayerByIntStateValue();
    if (uint8_t* const RemoveByIntStateCall = RemoveByIntState ? Finder::ImplementationCall(RemoveByIntState) : nullptr)
    {
        // test rcx, rcx; jz; test dl, dl; jz; movzx edx, dl; jmp <stub>
        const uintptr_t Body = Finder::RelativeTarget(reinterpret_cast<uintptr_t>(RemoveByIntStateCall), 1, 5);
        bool bStripped = Finder::IsStubFunction(Body);
        for (uintptr_t At = Body; !bStripped && At < Body + 0x18; ++At)
        {
            bStripped = *reinterpret_cast<const uint8_t*>(At) == 0xE9 && Finder::IsStubFunction(Finder::RelativeTarget(At, 1, 5));
        }
        if (bStripped)
        {
            Hooks::RedirectCall(L"UFortKismetLibrary::K2_RemoveItemsFromPlayerByIntStateValue", RemoveByIntStateCall, reinterpret_cast<void*>(&K2_RemoveItemsFromPlayerByIntStateValue));
        }
        UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::K2_RemoveItemsFromPlayerByIntStateValue (0x%llX) %s"), Body - Finder::ImageBase(), bStripped ? L"is stripped, restored" : L"is native in this build");
    }
    else if (RemoveByIntState && RemoveByIntState->NumParms == 5 && Finder::ExecHasNoBody(RemoveByIntState))
    {
        RemoveByIntState->SetNativeFunc(&execK2_RemoveItemsFromPlayerByIntStateValue);
        UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::K2_RemoveItemsFromPlayerByIntStateValue: native"));
    }

    // Stripped from 9.21 on at least (9.21, 9.30, 9.40, 9.41, 10.00-10.40, 11.00 CL-9603448 exec 0x1FEBCC0, 11.01 0x1FECE70,
    // through 12.30; 10.40 exec 0x1E5B770): the exec reads its five parameters and calls the shared empty function. Older
    // builds decide by the stub test: 7.40's exec (0x171CD90) has no bResetRegenCooldown and calls the empty function too.
    // A signature other than these two is left alone.
    UFunction* const AddRegenItem = FindStaticFunction_AddRegenItemToInventoryOwner();
    const bool bHasResetRegenCooldown = AddRegenItem && AddRegenItem->FindPropertyByName(FName(L"bResetRegenCooldown", FNAME_Find)) != nullptr;
    const bool bAddRegenItemSignature = AddRegenItem && AddRegenItem->NumParms == (bHasResetRegenCooldown ? 5 : 4) && AddRegenItem->FindPropertyByName(FName(L"RegenItemDefinition", FNAME_Find)) != nullptr
        && AddRegenItem->FindPropertyByName(FName(L"bNotifyPlayer", FNAME_Find)) != nullptr;
    uint8_t* const AddRegenItemCall = bAddRegenItemSignature ? Finder::ImplementationCall(AddRegenItem) : nullptr;
    if (const bool bNoBody = bAddRegenItemSignature && Finder::ExecHasNoBody(AddRegenItem); AddRegenItemCall || bNoBody)
    {
        const bool bStripped = bNoBody || Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(AddRegenItemCall), 1, 5));
        if (bStripped)
        {
            AddRegenItem->SetNativeFunc(&execAddRegenItemToInventoryOwner);
            if (Finder::ResolveWorldItemSetNumInStackLive(UFortAmmoItemDefinition::RegenCooldownOffset(), UFortWorldItem::ItemEntryOffset()))
            {
                Finder::ResolveWorldItemMaxStackRegenLive();
            }
        }
        UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::AddRegenItemToInventoryOwner %s"), bStripped ? L"is stripped, restored" : L"is native in this build");
    }

    // 6.00's Shadow Stones (#400). A stone's GA_Consume_SpookyMist applies GE_CBGA_SpookyMist at its montage's notify and
    // calls the controller's AFortPlayerControllerGameplay::StartGhostMode(AGID_SpookyMist), which gives that gadget with
    // GiveItemToInventoryOwner before it sets GhostModeRepData. That call reaches the stripped native, so nothing was
    // given: no shadow form ability set (GA_SpookyMist_PassiveSetup, GA_SpookyMist_Travel's Phase, the speed and
    // fall-damage effects), no shadow body, and the client's OnRep_GhostModeRepData waited for an item that never came
    // (CheckGhostModeItemReplicated). EndGhostMode's removal goes through the K2_RemoveItemFromPlayer native above.
    if (uint8_t* GiveItemCall = Finder::StartGhostModeGiveItemCall())
    {
        Hooks::RedirectCall(L"AFortPlayerControllerGameplay::StartGhostMode -> UFortKismetLibrary::GiveItemToInventoryOwner", GiveItemCall, reinterpret_cast<void*>(&GiveItemToInventoryOwnerHK));
    }
    // 16.00 has both empty bodies inlined: the give goes over what is left of its first argument, the removal before each call of
    // EndGhostMode.
    else if (uint8_t* GiveReturn = nullptr; uint8_t* const InlinedGive = Finder::StartGhostModeInlinedGive(GiveReturn))
    {
        constexpr uint8_t Arguments[] = { 0x48, 0x8B, 0xCB, 0x48, 0x8B, 0xD6 }; // mov rcx, rbx; mov rdx, rsi
        Hooks::InsertCall(L"AFortPlayerControllerGameplay::StartGhostMode -> UFortKismetLibrary::GiveItemToInventoryOwner (inlined away)", InlinedGive, Arguments, sizeof(Arguments),
            reinterpret_cast<void*>(&GiveGhostModeItem), GiveReturn);
        if (GhostModeItemDefOffset() > 0 && Finder::ExecHasNoBody(RemoveItemFromPlayer))
        {
            void* EndGhostMode = nullptr;
            const std::vector<uint8_t*> EndCalls = Finder::EndGhostModeCalls(EndGhostMode);
            EndGhostModeOG = reinterpret_cast<decltype(EndGhostModeOG)>(EndGhostMode);
            for (uint8_t* const Call : EndCalls)
            {
                Hooks::RedirectCall(L"AFortPlayerControllerGameplay::EndGhostMode (UFortKismetLibrary::K2_RemoveItemFromPlayer inlined away)", Call, reinterpret_cast<void*>(&EndGhostModeCall));
            }
        }
    }

    // 10.00+'s TrySmartConsumeResources, the B.R.U.T.E.'s Shield Overcharge cost (ShieldBoostResourceCost, 200): it takes
    // the wood, stone and metal with an inlined K2_RemoveItemFromPlayer whose inner call reaches the stripped native, so
    // the overcharge started without taking any materials.
    if (UFunction* TrySmartConsumeResourcesFunction = FindStaticFunction_TrySmartConsumeResources())
    {
        for (uint8_t* RemoveCall : Finder::TrySmartConsumeResourcesRemoveCalls(TrySmartConsumeResourcesFunction))
        {
            Hooks::RedirectCall(L"UFortKismetLibrary::TrySmartConsumeResources -> UFortKismetLibrary::K2_RemoveItemFromPlayer", RemoveCall, reinterpret_cast<void*>(&K2_RemoveItemFromPlayerHK));
        }
    }
#endif

    for (const auto& [Function, Native, Name] : {
             MakeTuple(StaticFunction_GetAIDirector(), &execGetAIDirector, L"UFortKismetLibrary::GetAIDirector"),
             MakeTuple(StaticFunction_GetAIGoalManager(), &execGetAIGoalManager, L"UFortKismetLibrary::GetAIGoalManager"),
             MakeTuple(StaticFunction_GiveItemToInventoryOwner(), &execGiveItemToInventoryOwner, L"UFortKismetLibrary::GiveItemToInventoryOwner"),
             MakeTuple(StaticFunction_K2_GiveItemToPlayer(), &execK2_GiveItemToPlayer, L"UFortKismetLibrary::K2_GiveItemToPlayer"),
             MakeTuple(StaticFunction_K2_GiveItemToAllPlayers(), &execK2_GiveItemToAllPlayers, L"UFortKismetLibrary::K2_GiveItemToAllPlayers"),
             MakeTuple(StaticFunction_K2_RemoveItemFromPlayer(), &execK2_RemoveItemFromPlayer, L"UFortKismetLibrary::K2_RemoveItemFromPlayer"),
             // From 5.40 (CL-4352937) only; older builds have no such UFunction.
             MakeTuple(FindStaticFunction_K2_RemoveItemFromPlayerByGuid(), &execK2_RemoveItemFromPlayerByGuid, L"UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid"),
             // From 7.30 only.
             MakeTuple(FindStaticFunction_K2_RemoveFortItemFromPlayer(), &execK2_RemoveFortItemFromPlayer, L"UFortKismetLibrary::K2_RemoveFortItemFromPlayer"),
             MakeTuple(StaticFunction_K2_RemoveItemFromAllPlayers(), &execK2_RemoveItemFromAllPlayers, L"UFortKismetLibrary::K2_RemoveItemFromAllPlayers") })
    {
        if (Function)
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFort, Log, TEXT("Hook %s: native"), Name);
        }
    }

#if WITH_SERVER_CODE
    // Only where the build's exec calls a stub (6.21's calls the shared empty function); a build with the body keeps it.
    if (UFunction* GiveBuildingResource = FindStaticFunction_K2_GiveBuildingResource())
    {
        uint8_t* NativeCall = Finder::ImplementationCall(GiveBuildingResource);
        if (Finder::ExecHasNoBody(GiveBuildingResource) || (NativeCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5))))
        {
            GiveBuildingResource->SetNativeFunc(&execK2_GiveBuildingResource);
            UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::K2_GiveBuildingResource: native"));
        }
        else
        {
            UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::K2_GiveBuildingResource is native in this build"));
        }
    }

    // From 14.10, where the exec (0x30B3C50) calls the return-false stub, with the two parameters the exec steps (15.00:
    // three, with bThrottle).
    if (UFunction* const UpgradeAllWeapons = FindStaticFunction_UpgradeAllWeaponsVerticalToRarity(); UpgradeAllWeapons
        && (UpgradeAllWeapons->NumParms == 3 || (UpgradeAllWeapons->NumParms == 4 && UpgradeAllWeapons->FindPropertyByName(FName(L"bThrottle", FNAME_Find))))
        && UpgradeAllWeapons->FindPropertyByName(FName(L"NewRarity", FNAME_Find)) && FindStaticFunction_GetUpgradedWeaponItemVerticalToRarity())
    {
        const bool bStripped = Finder::ExecHasNoBody(UpgradeAllWeapons) || Finder::StrippedBodyCall(UpgradeAllWeapons, &Finder::IsStubFunction) != nullptr;
        if (bStripped)
        {
            UpgradeAllWeapons->SetNativeFunc(&execUpgradeAllWeaponsVerticalToRarity);
        }
        UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::UpgradeAllWeaponsVerticalToRarity %s"), bStripped ? L"is stripped, restored" : L"is native in this build");
    }
#endif

#if WITH_SERVER_CODE
    // Only where the build's exec calls the empty-array stub instead of the body (12.21) and the UFunction has the
    // parameters the execs step (12.21's last ones); builds without the functions or with their bodies keep theirs.
    for (const auto& [Function, Native, Name, LastParameter] : {
             MakeTuple(FindStaticFunction_DropInstancedLoot(), &execDropInstancedLoot, L"UFortKismetLibrary::DropInstancedLoot", L"bAllowCombining"),
             MakeTuple(FindStaticFunction_DropInstancedLootAtLocation(), &execDropInstancedLootAtLocation, L"UFortKismetLibrary::DropInstancedLootAtLocation", L"SourceTypeFlag") })
    {
        if (Function && Function->FindPropertyByName(FName(LastParameter, FNAME_Find)) && (Finder::ExecHasNoBody(Function) || Finder::StrippedBodyCall(Function, &Finder::IsEmptyArrayReturn)))
        {
            Function->SetNativeFunc(Native);
            UE_LOG(LogFort, Log, TEXT("Hook %s: native"), Name);
        }
    }
#endif

#if WITH_SERVER_CODE
    // Only where the exec calls the empty-TArray stub and the UFunction has exactly the seven parameters (and the return
    // value) the exec steps.
    if (UFunction* const Function = FindStaticFunction_K2_SpawnPickupInWorldWithLootTier(); Function && Function->NumParms == 8 && Function->FindPropertyByName(FName(L"LootTierName", FNAME_Find))
        && Function->FindPropertyByName(FName(L"OverrideMaxStackCount", FNAME_Find)) && Function->FindPropertyByName(FName(L"bToss", FNAME_Find)) && Function->FindPropertyByName(FName(L"Source", FNAME_Find)))
    {
        const bool bStripped = Finder::ExecHasNoBody(Function) || Finder::StrippedBodyCall(Function, &Finder::IsEmptyArrayReturn) != nullptr;
        if (bStripped)
        {
            Function->SetNativeFunc(&execK2_SpawnPickupInWorldWithLootTier);
        }
        UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::K2_SpawnPickupInWorldWithLootTier %s"), bStripped ? L"is stripped, restored" : L"is native in this build");
    }
#endif

#if WITH_SERVER_CODE
    if (UFunction* const Function = FindStaticFunction_SetExtendedSafeZoneInfo(); Function && Function->NumParms == 2 && Function->FindPropertyByName(FName(L"ControllerOrPawn", FNAME_Find))
        && Function->FindPropertyByName(FName(L"bEnable", FNAME_Find)) && AFortSafeZoneIndicator::HasFutureReplicator() && AFortSafeZoneIndicatorFuture::HasNextNextCircle())
    {
        const bool bStripped = Finder::ExecHasNoBody(Function) || Finder::StrippedBodyCall(Function, &Finder::IsStubFunction) != nullptr;
        const bool bRestored = bStripped && Finder::ResolveSafeZoneWhitelistedPlayersLive(AFortSafeZoneIndicator::FutureReplicatorOffset());
        if (bRestored)
        {
            Function->SetNativeFunc(&execSetExtendedSafeZoneInfo);
        }
        UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::SetExtendedSafeZoneInfo %s"), bRestored ? L"is stripped, restored" : bStripped ? L"is stripped, not restored" : L"is native in this build");
    }
#endif

    HookSpawnPickupNatives();
}

// Epic's body is in no build Core has; the 21.40 names (AFortSafeZoneIndicatorFuture::SetWhitelistedPlayer) say what it does.
void UFortKismetLibrary::SetExtendedSafeZoneInfo(const AActor* ControllerOrPawn, bool bEnable)
{
#if WITH_SERVER_CODE
    AActor* const Actor = const_cast<AActor*>(ControllerOrPawn);
    const APawn* const Pawn = Cast<APawn>(Actor);
    AController* const Controller = Pawn ? static_cast<AController*>(Pawn->Controller) : Cast<AController>(Actor);
    if (const APlayerController* const PlayerController = Cast<APlayerController>(Controller))
    {
        UE_LOG(LogFort, Log, TEXT("SetExtendedSafeZoneInfo: %s %s"), *PlayerController->GetName(), bEnable ? L"is sent the storm circle after the next" : L"no longer is");
        AFortSafeZoneIndicatorFuture::SetWhitelistedPlayer(PlayerController, bEnable);
    }
#endif
}

void UFortKismetLibrary::ChangeTeam(AActor* PlayerToSwitch, AActor* Instigator, uint8_t NewTeam, const FGameplayTagContainer& ChangeTeamTags)
{
#if WITH_SERVER_CODE
    // Epic's body is in no build Core has. Best guess: the game mode's AttemptChangeTeam, which ServerSetTeam_Implementation
    // and AFortMinigame::SetTeamForPlayer ask for too; the first kills the pawn after it, which this function has no
    // parameters for. Who asked and the tags (the mutator's are empty) were likely for its events.
    AFortPlayerController* Controller = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerToSwitch));
    if (APawn* const Pawn = Controller ? nullptr : Cast<APawn>(reinterpret_cast<UObject*>(PlayerToSwitch)))
    {
        Controller = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller)));
    }
    AFortGameModeAthena* const GameMode = Controller ? AFortGameModeAthena::GetCurrent(Controller) : nullptr;
    if (!GameMode || Natives::AFortGameMode_AttemptChangeTeamIndex < 0)
    {
        return;
    }
    const bool bChanged = CallVirtual<bool>(GameMode, Natives::AFortGameMode_AttemptChangeTeamIndex, Controller, static_cast<uint32_t>(NewTeam));
    UE_LOG(LogFort, Log, TEXT("ChangeTeam: %s %s team %d"), *Controller->GetName(), bChanged ? L"is now on" : L"couldn't change to", static_cast<int32_t>(NewTeam));
#endif
}

// The native as the game calls it: ChangeTeamTags by value, so the callee frees it, which is all the build's own still does.
static void (*ChangeTeamOG)(AActor* PlayerToSwitch, AActor* Instigator, uint8_t NewTeam, FGameplayTagContainer* ChangeTeamTags) = nullptr;

static void ChangeTeamCall(AActor* PlayerToSwitch, AActor* Instigator, uint8_t NewTeam, FGameplayTagContainer* ChangeTeamTags)
{
    UFortKismetLibrary::ChangeTeam(PlayerToSwitch, Instigator, NewTeam, *ChangeTeamTags);
    ChangeTeamOG(PlayerToSwitch, Instigator, NewTeam, ChangeTeamTags);
}

DEFINE_FUNCTION(UFortKismetLibrary::execChangeTeam)
{
    P_GET_OBJECT(AActor, Z_Param_PlayerToSwitch);
    P_GET_OBJECT(AActor, Z_Param_Instigator);
    P_GET_PROPERTY(UByteProperty, Z_Param_NewTeam);
    P_GET_STRUCT(FGameplayTagContainer, Z_Param_ChangeTeamTags);
    P_FINISH;
    P_NATIVE_BEGIN;
    ChangeTeam(Z_Param_PlayerToSwitch, Z_Param_Instigator, Z_Param_NewTeam, Z_Param_ChangeTeamTags);
    P_NATIVE_END;
}

void UFortKismetLibrary::HookChangeTeam()
{
#if WITH_SERVER_CODE
    UFunction* const Function = FindStaticFunction_ChangeTeam();
    if (Function && Function->NumParms == 4 && Finder::ChangeTeamExecIsEmpty(Function) && (Natives::FFrame_Step || Finder::ResolveScriptFrame())
        && Finder::ResolveAttemptChangeTeamLive(FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:ServerSetTeam")))
    {
        // The mutators' own calls are inlined away with it; Blueprints come through here.
        Function->SetNativeFunc(&execChangeTeam);
        UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::ChangeTeam is stripped and inlined, restored (native)"));
        return;
    }
    const std::vector<uintptr_t> Calls = Function ? Finder::ChangeTeamCalls(Function) : std::vector<uintptr_t>();
    if (Calls.empty() || !Finder::ResolveAttemptChangeTeamLive(FindObject<UFunction>(nullptr, L"/Script/FortniteGame.FortPlayerControllerAthena:ServerSetTeam")))
    {
        return;
    }
    ChangeTeamOG = reinterpret_cast<decltype(ChangeTeamOG)>(Finder::RelativeTarget(Calls[0], 1, 5));
    for (const uintptr_t Call : Calls)
    {
        Hooks::RedirectCall(L"UFortKismetLibrary::ChangeTeam (stripped)", reinterpret_cast<uint8_t*>(Call), reinterpret_cast<void*>(&ChangeTeamCall));
    }
    UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::ChangeTeam (0x%llX) is stripped, restored at its %llu calls"), reinterpret_cast<uintptr_t>(ChangeTeamOG) - Finder::ImageBase(), Calls.size());
#endif
}

void UFortKismetLibrary::HookSpawnPickupNatives()
{
    // 10.40 / 11.00's The Combine (#883): the course's BGA_Crucible_ItemSpawner spawns its items with
    // K2_SpawnPickupInWorld from its ReceiveBeginPlay. A server's first map begins play inside LoadMap, before the boot's
    // game-thread queue runs HookNatives, so on the map players join first those calls reached the stripped native and
    // the course had none of its 10 pickups; only the map's next load (after the match) had them. Restored from
    // UWorld::ListenHK instead, before the map's actors begin play; HookNatives' later call does nothing once this has run.
    static bool bHooked = false;
    if (bHooked || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    bHooked = true;

#if WITH_SERVER_CODE
    // 6.01's Disco Domination. A player who dies while the mode still respawns its players leaves a share of each ammo
    // stack where they fell (Disco.AmmoDropPercent), and keeps the rest with everything else they held: the Disco
    // mutator's AFortGameModeAthena_OnPawnDeathBeforeRespawning spawns those pickups with K2_SpawnPickupInWorld, a call
    // that reaches the stripped native, so nothing dropped. It passes the native's nine parameters (6.x);
    // K2_SpawnPickupInWorldCall reads as many as the build's native has. The exec below still has the game's own function at this point: the finder reads
    // the stub from it.
    if (uint8_t* SpawnPickupCall = Finder::DiscoPawnDeathSpawnPickupCall(StaticFunction_K2_SpawnPickupInWorld()))
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Disco::AFortGameModeAthena_OnPawnDeathBeforeRespawning -> UFortKismetLibrary::K2_SpawnPickupInWorld", SpawnPickupCall,
            reinterpret_cast<void*>(&K2_SpawnPickupInWorldCall));
    }

    // 6.31's Team Rumble. A dead player leaves some of their ammo and a stack of wood, stone or metal: the
    // ItemDropOnDeath mutator's AFortGameModeAthena_OnPawnDeathBeforeRespawning spawns them with the same
    // K2_SpawnPickupInWorld call (nine parameters on 6.31, fourteen from 10.00, with SourceType Tossed), and gives each pickup it gets back its despawn time.
    for (uint8_t* SpawnPickupCall : Finder::ItemDropOnDeathSpawnPickupCalls(StaticFunction_K2_SpawnPickupInWorld()))
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_ItemDropOnDeath::AFortGameModeAthena_OnPawnDeathBeforeRespawning -> UFortKismetLibrary::K2_SpawnPickupInWorld", SpawnPickupCall,
            reinterpret_cast<void*>(&K2_SpawnPickupInWorldCall));
    }

    // 16.00 has those calls inlined away, so the whole drop is Core's there.
    for (uint8_t* DropCall : Finder::ItemDropOnDeathInlinedDropCalls())
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_ItemDropOnDeath's drop, its K2_SpawnPickupInWorld calls inlined away", DropCall, reinterpret_cast<void*>(&AFortAthenaMutator_ItemDropOnDeath::DropPlayerItemsOnDeath));
    }

    // 6.30's Food Fight. A player who dies while their team still respawns leaves Barrier.PercentAmmoToDrop of each ammo
    // stack and the mutator's ItemsToDrop (30 wood, 30 stone and 60 metal from AthenaCompositeGD_Barrier) where they
    // fell, and keeps everything else: the Barrier mutator's AFortGameModeAthena_OnPawnDeathBeforeRespawning spawns those
    // pickups with K2_SpawnPickupInWorld, two calls that reach the stripped native, so nothing dropped. They pass the
    // native's parameters, as Disco's does.
    for (uint8_t* SpawnPickupCall : Finder::BarrierPawnDeathSpawnPickupCalls(StaticFunction_K2_SpawnPickupInWorld()))
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Barrier::AFortGameModeAthena_OnPawnDeathBeforeRespawning -> UFortKismetLibrary::K2_SpawnPickupInWorld", SpawnPickupCall,
            reinterpret_cast<void*>(&K2_SpawnPickupInWorldCall));
    }
#endif

    if (UFunction* SpawnPickupInWorld = StaticFunction_K2_SpawnPickupInWorld())
    {
        SpawnPickupInWorld->SetNativeFunc(&execK2_SpawnPickupInWorld);
        UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::K2_SpawnPickupInWorld: native"));
    }

#if WITH_SERVER_CODE
    // Only where the build's exec calls a stub: 8.51's (0x1A3B000) and 9.00's (0x1B0FCD0) return the shared return-0
    // stub's result, so 9.00's Creative Item Spawner, which spawns through it, got no pickup.
    if (UFunction* SpawnPickupWithClass = FindStaticFunction_K2_SpawnPickupInWorldWithClass())
    {
        uint8_t* NativeCall = Finder::ImplementationCall(SpawnPickupWithClass);
        if (Finder::ExecHasNoBody(SpawnPickupWithClass) || (NativeCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5))))
        {
            SpawnPickupWithClass->SetNativeFunc(&execK2_SpawnPickupInWorldWithClass);
            UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::K2_SpawnPickupInWorldWithClass: native"));
        }
        else
        {
            UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::K2_SpawnPickupInWorldWithClass is native in this build"));
        }
    }

    // 13.00 on, where the exec calls a stub: 13.00's fourteen flat parameters or 13.20's one FSpawnItemVariantParams.
    if (UFunction* SpawnItemVariant = FindStaticFunction_SpawnItemVariantPickupInWorld())
    {
        uint8_t* NativeCall = Finder::ImplementationCall(SpawnItemVariant);
        const bool bFlatParameters = SpawnItemVariant->FindPropertyByName(FName(L"WorldItemDefinition", FNAME_Find)) != nullptr
            && SpawnItemVariant->FindPropertyByName(FName(L"bPickupOnlyRelevantToOwner", FNAME_Find)) != nullptr;
        const bool bParamsStruct = SpawnItemVariant->FindPropertyByName(FName(L"Params", FNAME_Find)) != nullptr && FSpawnItemVariantParams::StaticStruct();
        if (!bFlatParameters && !bParamsStruct)
        {
            UE_LOG(LogFort, Warning, TEXT("Finder: UFortKismetLibrary::SpawnItemVariantPickupInWorld has parameters Core doesn't step, left as the build has it"));
        }
        // With FSpawnItemVariantParams the stripped body only frees its RequiredTags and returns null (13.20 CL-13777676
        // 0x23EB690, 13.30 CL-13884634 0x2457EC0). The exec copies the struct before it calls that, so ImplementationCall
        // names the copy.
        else if (Finder::ExecHasNoBody(SpawnItemVariant) || (NativeCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)))
            || (bParamsStruct && Finder::StrippedBodyCall(SpawnItemVariant, &Finder::FreesArgumentsOnly)))
        {
            SpawnItemVariant->SetNativeFunc(&execSpawnItemVariantPickupInWorld);
            UE_LOG(LogFort, Log, TEXT("Hook UFortKismetLibrary::SpawnItemVariantPickupInWorld: native"));
        }
        else
        {
            UE_LOG(LogFort, Log, TEXT("Finder: UFortKismetLibrary::SpawnItemVariantPickupInWorld is native in this build"));
        }
    }
#endif
}
