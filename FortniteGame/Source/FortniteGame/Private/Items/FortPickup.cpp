#include "pch.h"
#include "Items/FortPickup.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaAIBotController.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/Systems/AthenaAIServiceLoot.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameModePickup_Wax.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Curves/CurveBase.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortAssetManager.h"
#include "FortGameData.h"
#include "FortGameState.h"
#include "FortRuntimeOptions.h"
#include "FortWorldManager.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameThread.h"
#include "Math/UnrealMathUtility.h"
#include "Hooks.h"
#include "Abilities/FortAbilitySet.h"
#include "Items/AthenaGadgetItemDefinition.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickupInstigatorRegistryComponent.h"
#include "Items/FortQuickBars.h"
#include "Items/InventoryManagementLibrary.h"
#include "Log.h"
#include "Missions/FortItemCollectedParams.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Pawns/FortAIPawn.h"
#include "Pawns/FortPawn.h"
#include "Pawns/FortPlayerPawn.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"
#include "Vehicles/FortCharacterVehicle_Ostrich.h"
#include "Weapons/FortWeapon.h"

#include <cmath>
#include "Logging/LogMacros.h"
#if WITH_SERVER_CODE
#include "FortAthenaMutator_Daybreak.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFortPickup, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortPickup)

// The entries with an item. A game mode pickup holds none: Wick's Bounty's coin (AFortGameModePickup_Wax) is
// "1 None", and its give is OnPickupGivenTo's; Core gave the empty entry and tossed it back down as an empty pickup.
static TArray<FFortItemEntry*> GetPickupEntries(AFortPickup* Pickup)
{
    TArray<FFortItemEntry*> Entries;
    FFortItemEntry& PrimaryEntry = Pickup->PrimaryPickupItemEntry;
    if (static_cast<UFortItemDefinition*>(PrimaryEntry.ItemDefinition))
    {
        Entries.Add(&PrimaryEntry);
    }
    TStructArray<FFortItemEntry>& MultiItemEntries = Pickup->MultiItemPickupEntries;
    for (int32_t Index = 0; Index < MultiItemEntries.Num(); ++Index)
    {
        if (static_cast<UFortItemDefinition*>(MultiItemEntries[Index].ItemDefinition))
        {
            Entries.Add(&MultiItemEntries[Index]);
        }
    }
    return Entries;
}

// A weapon swapped in for the dropped one goes into the primary slot the dropped one left (#88). The quickbar's add
// (1.7.2 0x67E220) keeps one item per slot and overwrites the one there (0x65F580); when the slot it is asked for is
// disabled or doesn't take the item's type it moves on to the next slot that does, occupied or not. That is how the
// new weapon took the next slot and pushed that slot's item off the quickbar (the report's screenshot: an empty slot
// with no key, the backpack at 5 of 5 with 4 items shown), and moving it back afterwards went through the same add.
// The slot is cleared of entries for items no longer in the inventory and enabled before the add, and never
// overwritten; returns whether the item is in it.
static bool PutInSwappedSlot(AFortPlayerController* PlayerController, UFortWorldItem* Item, int32_t Slot)
{
    AFortQuickBars* Bars = PlayerController->QuickBars;
    AFortInventory* Inventory = PlayerController->WorldInventory;
    const EFortQuickBars Primary = EFortQuickBars::GetPrimary();
    FFortItemEntry& ItemEntry = Item->ItemEntry;
    const UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    if (!Bars || !Inventory || !ItemDefinition || Slot <= 0 || Slot >= Bars->GetQuickBar(Primary).Slots.Num() || !Bars->GetSlotData(Primary, Slot).AcceptedItemTypes.Contains(ItemDefinition->ItemType))
    {
        return false;
    }

    FQuickBarSlot& SwapSlot = Bars->GetSlot(Primary, Slot);
    TArray<FGuid>& SlotItems = SwapSlot.Items;
    int32_t StaleItems = 0;
    for (int32_t Index = SlotItems.Num() - 1; Index >= 0; --Index)
    {
        if (!Inventory->FindWorldItem(SlotItems[Index]))
        {
            SlotItems.RemoveAt(Index);
            ++StaleItems;
        }
    }
    if (SlotItems.Num() > 0)
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: %s's quickbar slot %d still holds another item, the swapped-in weapon goes to the first free slot"), *PlayerController->GetName(), Slot);
        return false;
    }

    const bool bWasEnabled = SwapSlot.bEnabled;
    if (!bWasEnabled)
    {
        Bars->EnableSlot(Primary, Slot);
    }
    if (!bWasEnabled || StaleItems > 0)
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: %s's quickbar slot %d was %s with %d stale entries"), *PlayerController->GetName(), Slot, bWasEnabled ? L"enabled" : L"disabled", StaleItems);
    }

    const FGuid ItemGuid = ItemEntry.ItemGuid;
    Bars->ServerAddItemInternal(ItemGuid, Primary, Slot);
    if (Bars->GetSlot(Primary, Slot).Items.Contains(ItemGuid))
    {
        UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s's swapped-in %s is in quickbar slot %d"), *PlayerController->GetName(), *ItemDefinition->GetName(), Slot);
        return true;
    }
    UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: the quickbar didn't put %s's swapped-in weapon in slot %d"), *PlayerController->GetName(), Slot);
    return false;
}

// Whether nothing of the entry fits. An empty one (CanBePickupWithCount) has no overflow to count: it needs a slot.
static bool HasNoRoomFor(AFortInventory* Inventory, const FFortItemEntry& ItemEntry)
{
    if (ItemEntry.Count > 0)
    {
        return Inventory->GetOverflowAmount(ItemEntry, true) >= ItemEntry.Count;
    }
    const UFortWorldItemDefinition* const ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    return ItemDefinition && ItemDefinition->bInventorySizeLimited && Inventory->IsBackpackFull();
}

// OutItem: the first item the entry went into (an empty entry gives 0 with its item here).
static int32_t GiveItemEntry(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry, int32_t SwappedSlot = -1, UFortWorldItem** OutItem = nullptr)
{
    AFortInventory* Inventory = PlayerController->WorldInventory;
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    if (!Inventory || !ItemDefinition || !ItemDefinition->CanBePickupWithCount(ItemEntry.Count))
    {
        return 0;
    }

    const bool bShouldShowItemToast = ItemEntry.ShouldShowItemToast();
    const auto NewStack = [&](int32_t StackCount, bool) -> UFortWorldItem*
        {
            UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(FMath::Max(StackCount, 1), 1));
            if (!WorldItem)
            {
                return nullptr;
            }

            FFortItemEntry& NewEntry = WorldItem->ItemEntry;
            const FGuid ItemGuid = NewEntry.ItemGuid;
            FFortItemEntry::StaticStruct()->CopyScriptStruct(&NewEntry, &ItemEntry);
            NewEntry.ItemGuid = ItemGuid;
            NewEntry.Count = StackCount;
            // A dropped item's entry says it was past the backpack's size; only what fits is given here.
            NewEntry.inventory_overflow_date = false;

            if (OutItem && !*OutItem)
            {
                *OutItem = WorldItem;
            }
            WorldItem->SetOwningControllerForTemporaryItem(PlayerController);
            Inventory->AddWorldItem(WorldItem);
            // The pickup's magazine goes with the item: InitializeExistingItem runs on the new item as it is added.
            if (static_cast<FFortItemEntry&>(WorldItem->ItemEntry).LoadedAmmo != ItemEntry.LoadedAmmo)
            {
                WorldItem->SetLoadedAmmo(ItemEntry.LoadedAmmo);
            }
            if (FFortItemEntry::HasPhantomReserveAmmo())
            {
                WorldItem->SetPhantomReserveAmmo(ItemEntry.PhantomReserveAmmo);
            }
            // In a backpack it is no dropped item any more (AFortPlayerController::SpawnDropPickup marks it). Best guess: no build
            // has the code that took a pickup's item in.
            if (ItemEntry.GetIntValue(EFortItemEntryState::GetFromDroppedPickup()) != 0)
            {
                NewEntry.RemoveStateValue(EFortItemEntryState::GetFromDroppedPickup());
            }
            NewEntry.SetNewItemCount(StackCount, bShouldShowItemToast);
            if (SwappedSlot < 0 || !PutInSwappedSlot(PlayerController, WorldItem, SwappedSlot))
            {
                PlayerController->TryAddToQuickBar(WorldItem);
            }
            SwappedSlot = -1;
            return WorldItem;
        };
    if (ItemEntry.Count <= 0)
    {
        if (!HasNoRoomFor(Inventory, ItemEntry))
        {
            NewStack(0, false);
        }
        return 0;
    }
    const int32_t Count = ItemEntry.Count - Inventory->GetOverflowAmount(ItemEntry, true);
    return Inventory->AddItemStacks(ItemEntry, Count, -1, true, false,
        [&](UFortWorldItem* Existing, int32_t Added)
        {
            if (OutItem && !*OutItem)
            {
                *OutItem = Existing;
            }
            FFortItemEntry& ExistingEntry = Existing->ItemEntry;
            Inventory->UpdateWorldItemCount(Existing, ExistingEntry.Count + Added);
            ExistingEntry.AddNewItemCount(Added, bShouldShowItemToast);
        },
        NewStack);
}

// Battle Royale swaps a weapon (or consumable) picked up with a full backpack for the item in the player's hands (#88,
// #124). Its controller lets the client pick one up then (AFortPlayerControllerAthena's override of the overflow
// bypass, 1.7.2 0x434C20, slot 0x2B8, which the pickup's CanInteract 0x6618E0 asks before the overflow: a swappable
// item type, the backpack's count at its size, and the focused quickbar slot's item, 0x66BF80, one that
// bCanBeDropped; the pickaxe can't) and shows "Swap equipped" (0x66C3C0), but the swap was in the stripped give: Core's
// tossed the weapon back down. The held item is dropped as the player's own drop would be; returns the primary slot
// it emptied, or -1, and the dropped item's definition in OutDroppedDefinition.
//
// The slot stays focused through the drop. Removing the focused item activates the previous slot, or the harvesting
// tool's (slot 0), and that activation sends ClientExecuteInventoryItem for its item (1.7.2 0x67E190 -> 0x67F240 ->
// 0x8058A0), which the client equips and focuses on its own quickbar (0x7F8E30 -> 0x683DF0). The new weapon's
// activation that follows reaches the client before the inventory and quickbar that hold it (an RPC goes out at
// once, the actors replicate at the end of the tick), so the client keeps it pending and runs it again on the next
// inventory update (0x82EAB0), when its own quickbar may still lack the weapon: it then can't focus the weapon's
// slot, and the server's focus never changed, so nothing corrects it. The player held the new weapon with the
// pickaxe slot, or the previous one, focused (#88).
//
// The item types are the override's own. 1.1 to 1.8 (1.7.2 0x434C20, 1.8 0x438A30) take Weapon, WeaponMelee and
// WeaponRanged, the type consumables had too. 1.8.1 added EFortItemType::Consumable (enum value 6, the weapon types
// moved up one) and gave it to the consumables (Athena_Shields, Bandage, Medkit...: ItemType Consumable), and its
// override (0x427BD0, AFortPlayerControllerAthena slot 0x2BC) takes Consumable as well (#124). Core's swap only
// took the weapon types, so on 1.8.1 a consumable picked up with a full backpack flew in and was tossed straight
// back down, the held item staying where it was. 7.20's Glider item is an AthenaGadgetItemDefinition with
// bCanBeDropped (#520): it is held in an inventory slot like a consumable, so it swaps too. Its ItemType is
// AthenaGadget, which the class's constructor sets (7.40 0x1164ED0: ItemType = 13), not Gadget: #520 took Gadget,
// and a glider picked up with a full backpack still went back down (#548). 7.40's client takes AthenaGadget with
// the weapon types and Consumable for a swap (AFortPlayerControllerAthena's overflow bypass, 0xD98CE0).
//
// A stack that part fits, the overflow short of the pickup's count, isn't swapped: what fits tops up the player's
// stacks and the rest goes back down, as before. Only an item with no room at all takes the held slot, so ammo,
// resources and a consumable that stacks onto the player's own still stack.
static bool IsSwappableItemType(EFortItemType ItemType)
{
    const EFortItemType Consumable = EFortItemType::GetConsumable();
    const EFortItemType AthenaGadget = EFortItemType::GetAthenaGadget();
    return ItemType == EFortItemType::GetWeapon() || ItemType == EFortItemType::GetWeaponMelee() || ItemType == EFortItemType::GetWeaponRanged()
        || (Consumable != Reflection::InvalidEnumValue && ItemType == Consumable)
        || (AthenaGadget != Reflection::InvalidEnumValue && ItemType == AthenaGadget);
}

// Nothing in the exe broadcasts AFortPlayerControllerAthena::OnItemDroppedDueToOverflow (11.01 CL-9728272 +0x27F8): the
// stripped give that dropped the item for a pickup did. A pickup already flying in when the player fires the Grappler
// or throws the Shadow Bomb swaps that item out while its ability still blocks changing equipment and interacting.
// Best guess: every swap tells it, a held interact's too (its ability is left the same way), right after the drop.
static void BroadcastItemDroppedDueToOverflow(AFortPlayerController* PlayerController, UFortWorldItem* ItemDropped, const UFortItemDefinition* Definition)
{
    AFortPlayerControllerAthena* AthenaController = AFortPlayerControllerAthena::HasItemDroppedDueToOverflow() ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerController)) : nullptr;
    if (!AthenaController)
    {
        return;
    }
    const FMulticastScriptDelegate& Delegate = AthenaController->OnItemDroppedDueToOverflow;
    if (!Delegate.IsBound())
    {
        return;
    }
    UE_LOG(LogFortPickup, Log, TEXT("OnItemDroppedDueToOverflow: %s's abilities hear that its %s was swapped out"), *PlayerController->GetName(), *Definition->GetName());
    struct
    {
        UFortWorldItem* ItemDropped;
    } Parms{ ItemDropped };
    Delegate.ProcessMulticastDelegate(&Parms);
}

// From 7.40 (CL-5046157) the quickbars are the client's alone, so the server has no focused slot: the item a full
// backpack gives up is the one the client names (ServerHandlePickupWithSwap's Swap, kept in the pickup's
// PickupLocationData.PickupGuid), or else the held one (GivePickupToPlayer). It is dropped as a focused slot's item is where the server has quickbars, under
// the same rules: Battle Royale, an item with no room at all, one that can be dropped. True when it was dropped.
// bHoldSwap: the player held interact (7.40's hold to swap, AFortPlayerControllerAthena::bTryPickupSwap), so the
// held item goes even when the backpack has room; a pickup of the held item's own definition stacks instead, where
// the item stacks. One that doesn't (a weapon: one per stack) is swapped like any other: the second weapon of the
// same definition took a new slot, or with a full backpack went back down (#1171).
static bool DropRequestedItemForSwap(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry, const FGuid& SwapGuid, const UFortItemDefinition*& OutDroppedDefinition, bool bHoldSwap = false)
{
    const UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    AFortInventory* Inventory = PlayerController->WorldInventory;
    if (!SwapGuid.IsValid() || !ItemDefinition || !Inventory || !AFortGameModeAthena::GetCurrent(PlayerController))
    {
        return false;
    }
    const UFortWorldItemDefinition* WorldDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition);
    if (!WorldDefinition || !WorldDefinition->CanBePickupWithCount(ItemEntry.Count))
    {
        return false;
    }
    const EFortItemType ItemType = static_cast<EFortItemType>(ItemDefinition->ItemType);
    if (!IsSwappableItemType(ItemType) || (!bHoldSwap && !HasNoRoomFor(Inventory, ItemEntry)))
    {
        return false;
    }
    UFortWorldItem* SwapItem = Inventory->FindWorldItem(SwapGuid);
    FFortItemEntry* SwapEntry = SwapItem ? &static_cast<FFortItemEntry&>(SwapItem->ItemEntry) : nullptr;
    UFortWorldItemDefinition* SwapDefinition = SwapEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(SwapEntry->ItemDefinition)) : nullptr;
    if (bHoldSwap && SwapDefinition == ItemDefinition && Inventory->GetMaxStackSize(ItemDefinition) > 1)
    {
        return false;
    }
    // The hold to swap names the held item without asking whether it may go (13.00 0x24A56A0).
    if (!SwapDefinition || !SwapDefinition->bCanBeDropped || !SwapDefinition->CanBeReplacedByPickup())
    {
        UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s's %s isn't swapped: the item it asked to give up is %s"), *PlayerController->GetName(), *ItemDefinition->GetName(),
            SwapDefinition ? L"one that can't be dropped or replaced by a pickup" : L"not in its inventory");
        return false;
    }
    PlayerController->ServerSpawnInventoryDrop_Implementation(SwapGuid, SwapEntry->Count);
    if (Inventory->FindWorldItem(SwapGuid))
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: %s's %s wasn't dropped, so %s isn't swapped in"), *PlayerController->GetName(), *SwapDefinition->GetName(), *ItemDefinition->GetName());
        return false;
    }
    UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s swaps %s for %s (%s)"), *PlayerController->GetName(), *SwapDefinition->GetName(), *ItemDefinition->GetName(),
        bHoldSwap ? L"held interact: its held item" : L"the item its client named");
    BroadcastItemDroppedDueToOverflow(PlayerController, SwapItem, SwapDefinition);
    OutDroppedDefinition = SwapDefinition;
    return true;
}

bool AFortPickup::DropHeldItemForSwap(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry)
{
#if WITH_SERVER_CODE
    const AFortPawn* const Pawn = PlayerController->MyFortPawn;
    const AFortWeapon* const HeldWeapon = Pawn && !AFortPlayerController::HasQuickBars() ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    const UFortItemDefinition* DroppedDefinition = nullptr;
    return HeldWeapon && DropRequestedItemForSwap(PlayerController, ItemEntry, HeldWeapon->ItemEntryGuid, DroppedDefinition);
#else
    return false;
#endif
}

// Best guess: nothing left in 16.00 CL-15685441 or 16.10 CL-15913292 reads the entry's flag or the definition's. An entry is made
// with it on; what a player drops by choice has it off (AFortPlayerController's inventory drop), and only what always counts is then counted
// again. 16.00's bCountForCollectionQuestDroppedByAI (bones, toxic sacs) needs nothing: what an AI drops keeps its entry's flag.
bool AFortPickup::CountsForCollectionQuest(const FFortItemEntry& ItemEntry)
{
    const UFortWorldItemDefinition* const ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    return !ItemDefinition || !FFortItemEntry::HasUpdateStatsOnCollection() || !UFortWorldItemDefinition::HasAlwaysCountForCollectionQuest()
        || ItemEntry.bUpdateStatsOnCollection || ItemDefinition->bAlwaysCountForCollectionQuest;
}

bool AFortPickup::GiveItemEntryToPlayer(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry)
{
#if WITH_SERVER_CODE
    const bool bSwapped = DropHeldItemForSwap(PlayerController, ItemEntry);
    UFortWorldItem* GivenItem = nullptr;
    const int32_t Given = GiveItemEntry(PlayerController, ItemEntry, -1, &GivenItem);
    if (Given > 0)
    {
        UFortItemCollectedParams::SendItemCollected(PlayerController, Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition)), Given, CountsForCollectionQuest(ItemEntry));
    }
    // As GivePickupToPlayer: the new item goes into the player's hands.
    if (bSwapped && GivenItem && AFortPlayerController::FindStaticFunction_ClientEquipItem())
    {
        PlayerController->ClientEquipItem(static_cast<FFortItemEntry&>(GivenItem->ItemEntry).ItemGuid, true);
    }
    AFortPawn* const Pawn = PlayerController->MyFortPawn;
    bool bDropped = false;
    if (Given < ItemEntry.Count && Pawn)
    {
        FStructOnScope LeftoverStorage(FFortItemEntry::StaticStruct());
        FFortItemEntry* const Leftover = reinterpret_cast<FFortItemEntry*>(LeftoverStorage.GetStructMemory());
        FFortItemEntry::StaticStruct()->CopyScriptStruct(Leftover, &ItemEntry);
        Leftover->Count = ItemEntry.Count - Given;
        const FVector Location = Pawn->GetTransform().GetLocation();
        if (UFortItemEntryComponent::SpawnDroppedActor(Pawn, *Leftover, Location))
        {
            bDropped = true;
        }
        else if (AFortPickup* const Pickup = CreatePickup(PlayerController->GetWorld(), *Leftover, &Location))
        {
            Pickup->TossPickup(Location, Pawn, 0);
            bDropped = true;
        }
    }
    // True once the item has left its giver, into the backpack or onto the ground.
    return Given > 0 || bDropped;
#else
    return false;
#endif
}

static int32_t DropFocusedItemForSwap(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry, const UFortItemDefinition*& OutDroppedDefinition)
{
    const UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    const EFortItemType ItemType = ItemDefinition ? static_cast<EFortItemType>(ItemDefinition->ItemType) : EFortItemType::GetMax_None();
    AFortInventory* Inventory = PlayerController->WorldInventory;
    AFortQuickBars* Bars = PlayerController->QuickBars;
    if (!ItemDefinition || !Inventory || !Bars || ItemEntry.Count <= 0 || !AFortGameModeAthena::GetCurrent(PlayerController))
    {
        return -1;
    }
    const int32_t Overflow = IsSwappableItemType(ItemType) ? Inventory->GetOverflowAmount(ItemEntry, true) : 0;
    if (Overflow < ItemEntry.Count)
    {
        if (Overflow > 0)
        {
            UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %d of %s's %d %s fit, the rest goes back down instead of a swap"), static_cast<int32_t>(ItemEntry.Count) - Overflow,*PlayerController->GetName(), static_cast<int32_t>(ItemEntry.Count), *ItemDefinition->GetName());
        }
        return -1;
    }

    // Only a primary slot that takes the new item is swapped, never the harvesting tool's.
    const EFortQuickBars Primary = EFortQuickBars::GetPrimary();
    int32_t FocusedSlot = Bars->GetCurrentQuickBar() == Primary ? static_cast<int32_t>(Bars->GetQuickBar(Primary).CurrentFocusedSlot) : -1;
    // On 3.5 (CL-4000805) the client has its own quickbar and never tells the server it switched slots
    // (AFortQuickBars::IsReplicatedToOwner). The server's CurrentFocusedSlot follows the client's executes now, but it
    // stayed at the harvesting tool's 0 (a full backpack never swapped: every pickup flew in and back down) or at the
    // slot the server last focused (#269: the swap took that slot, not the held weapon's). The slot is the one holding
    // the pawn's current weapon's item: a weapon in none of the primary slots past the tool's (the harvesting tool
    // itself) takes no slot, so it isn't swapped.
    const AFortPawn* Pawn = PlayerController->MyFortPawn;
    const AFortWeapon* Weapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
    if (FocusedSlot >= 0 && Weapon)
    {
        FocusedSlot = 0;
        const int32_t SlotCount = Bars->GetQuickBar(Primary).Slots.Num();
        for (int32_t Slot = 1; Slot < SlotCount; ++Slot)
        {
            const TArray<FGuid>& Items = Bars->GetSlot(Primary, Slot).Items;
            if (Items.Num() > 0 && Items[0] == Weapon->ItemEntryGuid)
            {
                FocusedSlot = Slot;
                break;
            }
        }
    }
    if (FocusedSlot <= 0 || FocusedSlot >= Bars->GetQuickBar(Primary).Slots.Num() || !Bars->GetSlotData(Primary, FocusedSlot).AcceptedItemTypes.Contains(ItemType))
    {
        UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s's %s isn't swapped: the focused slot is %d on the %s bar"), *PlayerController->GetName(), *ItemDefinition->GetName(), FocusedSlot,
            Bars->GetCurrentQuickBar() == Primary ? L"primary" : L"other");
        return -1;
    }
    const TArray<FGuid>& SlotItems = Bars->GetSlot(Primary, FocusedSlot).Items;
    UFortWorldItem* FocusedItem = SlotItems.Num() > 0 ? Inventory->FindWorldItem(SlotItems[0]) : nullptr;
    FFortItemEntry* FocusedEntry = FocusedItem ? &static_cast<FFortItemEntry&>(FocusedItem->ItemEntry) : nullptr;
    UFortWorldItemDefinition* FocusedDefinition = FocusedEntry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(FocusedEntry->ItemDefinition)) : nullptr;
    if (!FocusedDefinition || !FocusedDefinition->bCanBeDropped || !FocusedDefinition->CanBeReplacedByPickup())
    {
        UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s's %s isn't swapped: quickbar slot %d holds %s"), *PlayerController->GetName(), *ItemDefinition->GetName(), FocusedSlot,
            FocusedDefinition ? L"an item that can't be dropped or replaced by a pickup" : L"no item");
        return -1;
    }

    const FGuid FocusedGuid = FocusedEntry->ItemGuid;
    {
        AFortQuickBars::FKeepFocusOnRemove KeepFocus;
        PlayerController->ServerSpawnInventoryDrop_Implementation(FocusedGuid, FocusedEntry->Count);
    }
    if (Inventory->FindWorldItem(FocusedGuid))
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: %s's %s in quickbar slot %d wasn't dropped, so %s isn't swapped in"), *PlayerController->GetName(), *FocusedDefinition->GetName(), FocusedSlot, *ItemDefinition->GetName());
        return -1;
    }
    UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s swaps %s for %s in quickbar slot %d (slot 0 is the harvesting tool's)"), *PlayerController->GetName(), *FocusedDefinition->GetName(), *ItemDefinition->GetName(), FocusedSlot);
    BroadcastItemDroppedDueToOverflow(PlayerController, FocusedItem, FocusedDefinition);
    OutDroppedDefinition = FocusedDefinition;
    return FocusedSlot;
}

// Battle Royale's gadgets are singletons in the inventory: a second Glider Redeploy picked up swaps with the one the
// player holds instead of becoming another stack (#620). The glider's definition allows several stacks
// (bAllowMultipleStacks) and carries no stack limit, so GiveItemEntry's add took every one; the check that stops it
// is the AthenaGadgetItemDefinition's bIgnoreSingletonInventoryCheck (7.00 to 7.40), which no code in the exe reads
// (7.20 CL-4727874: no reader of 0xA49 on the definition), so it is in the stripped server give. The held one is
// dropped and the new one takes its place, as for a full backpack. Returns whether it was dropped; OutSlot is the
// primary quickbar slot it left where the build has server quickbars, else -1.
//
// 8.00+ drop the member (8.00's to 9.40's AthenaGadgetItemDefinition has none; 7.10's AGID_SpookyMist was the asset
// that set it). 🟡 Core's: from then on a gadget whose item keeps tracked attributes stays one stack (#752, 9.30's
// Athena_Glider_Item: bAllowMultipleStacks, CurrentCharges of FortGliderPackSet). Those attributes live in the one
// attribute set of the gadget's class on the ability system, which every stack shares: ApplyGadgetItemAttributeSet
// (9.40 CL-7315705 0x198CAF0, intact) initialises it from AttributeInitKey again for each item it applies, so a
// second stack put the held glider's 3 charges back to 10 and every stack then kept the same value.
static bool DropSingletonItemForSwap(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry, const UFortItemDefinition*& OutDroppedDefinition, int32_t& OutSlot)
{
    OutSlot = -1;
    const UFortItemDefinition* ItemDefinition = ItemEntry.ItemDefinition;
    AFortInventory* Inventory = PlayerController->WorldInventory;
    const EFortItemType AthenaGadget = EFortItemType::GetAthenaGadget();
    const bool bHasSingletonCheck = UAthenaGadgetItemDefinition::HasIgnoreSingletonInventoryCheck();
    // 7.30+'s set of applied items' guids (Finder::GadgetTrackedAttributeBind), so 4.0 to 6.10 stay as they were.
    const bool bTrackedAttributeItemSet = UFortGadgetItemDefinition::HasTrackedAttributes() && Natives::AFortPlayerControllerZone_bGadgetTrackedAttributeItemGuidSet;
    if (!ItemDefinition || !Inventory || ItemEntry.Count <= 0 || AthenaGadget == Reflection::InvalidEnumValue || static_cast<EFortItemType>(ItemDefinition->ItemType) != AthenaGadget
        || (!bHasSingletonCheck && !bTrackedAttributeItemSet) || !AFortGameModeAthena::GetCurrent(PlayerController))
    {
        return false;
    }
    const UAthenaGadgetItemDefinition* GadgetDefinition = Cast<UAthenaGadgetItemDefinition>(const_cast<UFortItemDefinition*>(ItemDefinition));
    if (!GadgetDefinition || !GadgetDefinition->bCanBeDropped
        || (bHasSingletonCheck ? GadgetDefinition->bIgnoreSingletonInventoryCheck : GadgetDefinition->TrackedAttributes.Num() <= 0))
    {
        return false;
    }

    UFortWorldItem* Held = nullptr;
    FFortItemList& ItemList = Inventory->Inventory;
    for (UFortWorldItem* Item : ItemList.ItemInstances)
    {
        if (Item && static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition) == ItemDefinition)
        {
            Held = Item;
            break;
        }
    }
    if (!Held)
    {
        return false;
    }

    const FGuid HeldGuid = static_cast<FFortItemEntry&>(Held->ItemEntry).ItemGuid;
    const int32_t HeldCount = static_cast<FFortItemEntry&>(Held->ItemEntry).Count;
    AFortQuickBars* Bars = PlayerController->QuickBars;
    if (AFortPlayerController::HasQuickBars() && Bars)
    {
        const EFortQuickBars Primary = EFortQuickBars::GetPrimary();
        const int32_t SlotCount = Bars->GetQuickBar(Primary).Slots.Num();
        for (int32_t Slot = 1; Slot < SlotCount; ++Slot)
        {
            if (Bars->GetSlot(Primary, Slot).Items.Contains(HeldGuid))
            {
                OutSlot = Slot;
                break;
            }
        }
    }
    {
        AFortQuickBars::FKeepFocusOnRemove KeepFocus;
        PlayerController->ServerSpawnInventoryDrop_Implementation(HeldGuid, HeldCount);
    }
    if (Inventory->FindWorldItem(HeldGuid))
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: %s's %s wasn't dropped, so the %s picked up isn't swapped in"), *PlayerController->GetName(), *GadgetDefinition->GetName(), *GadgetDefinition->GetName());
        OutSlot = -1;
        return false;
    }
    UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s swaps its %s for the one picked up (a gadget has one stack, quickbar slot %d)"), *PlayerController->GetName(), *GadgetDefinition->GetName(), OutSlot);
    OutDroppedDefinition = GadgetDefinition;
    return true;
}

// 14.60: the action a power is on (Trait.HighTower.Power.Type.Primary, .Secondary, .Utility), empty for any other item and
// for the Battle Royale versions of the powers, which are held like weapons.
static FName GetActionTagForItem(const UFortItemDefinition* ItemDefinition)
{
    UFortGadgetItemDefinition* const Gadget = Cast<UFortGadgetItemDefinition>(const_cast<UFortItemDefinition*>(ItemDefinition));
    UFortAbilitySet* const AbilitySet = Gadget && UFortGadgetItemDefinition::HasAbilitySet() && UFortAbilitySet::HasAbilitiesActivatedByInput()
        ? static_cast<const TAssetPtr<UFortAbilitySet>&>(Gadget->AbilitySet).LoadSynchronous() : nullptr;
    return AbilitySet ? static_cast<const FGameplayTag&>(AbilitySet->AbilityActivatedByInputTag).TagName : FName();
}

// The Marvel modes' powers have one item per action (#1247). 14.60's client counts on it: the walk-over pickup leaves an
// Item.DisableAutoPickup.InputTag item alone while one with its ability set's AbilityActivatedByInputTag is held
// (TryToAutoPickupWeapon, 0x2B39200), so only an interact brings a second one; the icon is the first held item's with that
// tag (UFortInventorySubsystem::GetItemForActionTag, 0x2809E10), while the button goes to the last one given, whose input
// component is on top (ClientApplyItemAbilitySet, 0x2BB5DD0). She-Hulk's fists and Wolverine's claws held together showed
// the one's icon and used the other. Best guess: the give drops the held one, as for a full backpack. Its jump's item goes
// with its ability set (AFortPlayerControllerZone::RemoveAdditionalItems).
static bool DropItemOfSameActionForSwap(AFortPlayerController* PlayerController, const FFortItemEntry& ItemEntry, const UFortItemDefinition*& OutDroppedDefinition)
{
    UFortWorldItemDefinition* const ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    AFortInventory* const Inventory = PlayerController->WorldInventory;
    const FName ActionTag = ItemDefinition && Inventory && ItemEntry.Count > 0 ? GetActionTagForItem(ItemDefinition) : FName();
    if (ActionTag == FName() || !ItemDefinition->bCanBeDropped)
    {
        return false;
    }
    TArray<FGuid> HeldItems;
    FFortItemList& ItemList = Inventory->Inventory;
    for (UFortWorldItem* const Item : ItemList.ItemInstances)
    {
        const FFortItemEntry* const Entry = Item ? &static_cast<const FFortItemEntry&>(Item->ItemEntry) : nullptr;
        UFortWorldItemDefinition* const Held = Entry ? Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        if (Held && Held->bCanBeDropped && GetActionTagForItem(Held) == ActionTag)
        {
            HeldItems.Add(Entry->ItemGuid);
        }
    }
    bool bDropped = false;
    for (const FGuid& HeldGuid : HeldItems)
    {
        UFortWorldItem* const Item = Inventory->FindWorldItem(HeldGuid);
        if (!Item)
        {
            continue;
        }
        const FFortItemEntry& Entry = Item->ItemEntry;
        const UFortItemDefinition* const Held = Entry.ItemDefinition;
        PlayerController->ServerSpawnInventoryDrop_Implementation(HeldGuid, Entry.Count);
        const bool bGone = !Inventory->FindWorldItem(HeldGuid);
        UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: %s's %s %s for %s (one item for %s)"), *PlayerController->GetName(), *Held->GetName(), bGone ? L"is swapped" : L"wasn't dropped",
            *ItemDefinition->GetName(), *ActionTag.ToString());
        if (bGone)
        {
            OutDroppedDefinition = Held;
            bDropped = true;
        }
    }
    return bDropped;
}

// How close two pickups of the same item must lie to merge, and how long the one flies into the other. The search
// that picks them is server code no client build has (FindExistingPickupNear), so both are chosen: pickups are 60 across.
// A player's drop is tossed 512 ahead of the pawn and falls short (TossOntoFloor), coming down 60 to 140 ahead, so two
// drops from one spot facing different ways lie up to 280 apart: at 200, a second drop made after turning round
// (135 to 180 degrees) came down 230 to 280 from the first and stayed apart. 300 reaches any two drops from one spot,
// also with the drop's spread to the side (GetDropTossLocation: up to 40 either way, measured).
static constexpr float CombineRadius = 300.0f;
static constexpr float CombineFlyTime = 0.25f;
namespace
{

    // A combine in flight: the pickup flying into its target, the count it brings, and the timer that ends it when
    // CombineFlyTime is up (ReachedCombineTarget), with the serial its timer calls back with.
    struct FPickupCombine
    {
        TWeakObjectPtr<AFortPickup> Pickup;
        TWeakObjectPtr<AFortPickup> Target;
        int32_t Count;
        FTimerHandle TimerHandle;
        uint64_t Serial;
    };
}

static TArray<FPickupCombine> PickupCombines;

// What the pickups flying into Target bring.
static int32_t GetIncomingCount(const AFortPickup* Target)
{
    int32_t Count = 0;
    for (const FPickupCombine& Combine : PickupCombines)
    {
        if (Combine.Target.Get(true) == Target)
        {
            Count += Combine.Count;
        }
    }
    return Count;
}

// Room for any build's FHitResult (0x88 bytes in UE 4.21), for a delegate parameter Core doesn't get.
static constexpr size_t HitResultStorageSize = 0x200;

// The pickups at rest that can take more, by item and cell of CombineRadius, so a pickup coming to rest looks only at
// the cells around it (AFortPickup::FindExistingPickupNear). A pickup goes in where its toss completes and stays
// there; those gone, picked up, full or flying into another drop out as their cells are looked at.
static TMap<uint64_t, TArray<TWeakObjectPtr<AFortPickup>>> RestingPickupCells;

// The fallback's tossed pickups (WatchTossedPickups).
static TArray<TWeakObjectPtr<AFortPickup>> TossedPickups;
static bool bWatchTossedPickupsQueued = false;

// Core's hook bookkeeping (AFortPickup::HookNatives), not data Epic keeps on the class: the UFunction OnProjectileStop
// calls (the build's from 4.0, Core's before) and the build's OnServerStopCallback slot; before 4.0 Core binds its
// OnServerStopCallback to its tosses' OnProjectileStop (bBindServerStopCallback).
static UFunction* OnServerStopCallbackFunction = nullptr;
static int32_t OnServerStopCallbackIndex = -1;
static bool bBindServerStopCallback = false;
static UFunction* OnServerBounceCallbackFunction = nullptr;
static UFunction* HandleCombineTargetPickupAttemptedFunction = nullptr;

// Core's helpers for AFortPickup's server code, none of them a member Epic has (21.40 names none of them).
// Asks the pickup's IFortInteractInterface CanInteract with a simple interaction built for the pawn or controller.
static bool AskCanInteract(AFortPickup* Pickup, AFortPlayerPawn* RequestingPawn, AFortPlayerController* RequestingController, AFortPlayerPawn* InteractingPawn);
// Binds what the server's toss calls on Core's tosses: OnServerStopCallback before 4.0 (4.0 on, the build's
// PostInitializeComponents binds it) and OnServerBounceCallback.
static void BindServerMovementCallbacks(AFortPickup* Pickup);
// Takes the pickup's combine off the combines in flight, clearing its timer. It no longer hears its target's
// OnPickupAttempted. Returns the target (null when it is gone) and in bOutFound whether there was one.
static AFortPickup* TakeCombine(AFortPickup* Pickup, bool& bOutFound);
// Ends a combine that didn't take the whole pickup: it goes back to where it lay when the combine started, at rest,
// and tries again (ConfigureDataForCombine), leaving Except out.
static void CancelCombine(AFortPickup* Pickup, const AFortPickup* Except = nullptr);
// Where Core can't hear a toss end (no OnServerStopCallback of the build's or its own), the tossed pickups it watches.
static void WatchTossedPickups();
// OnPickup's broadcast, as SetPickupTarget broadcasts OnPickupAttempted: the pickup, the pawn it flew to, its item and
// where it was going (PickupLocationData's PickupTarget and LootFinalPosition).
static void BroadcastOnPickup(AFortPickup* Pickup);
// To one of Epic's player bots (11.00+), through its controller's Inventory and SlotItems.
static void GivePickupToBot(AFortPickup* Pickup, AFortAthenaAIBotController* Bot);
static void GivePickupToAI(AFortPickup* Pickup, AFortAIPawn* AIPawn, IFortInventoryOwnerInterface* InventoryOwner);

// Where a native Core added for a delegate (or the build's own OnServerStopCallback) finds its parameters: the
// broadcast (ProcessMulticastDelegate) calls it through ProcessEvent, which copies the signature's parameter struct
// to the frame's Locals. A parameter passed by reference (the hit, the impact velocity) isn't copied out by
// stepping (StepExplicitProperty only points at it), so it is read there, at its property's offset.
static const void* GetDelegateParameter(const FFrame& Stack, const UFunction* Function, int32_t Index)
{
    const UProperty* Field = Function ? Function->GetChildProperties() : nullptr;
    for (; Field && Index > 0; --Index)
    {
        Field = Field->Next;
    }
    uint8_t* const Locals = Natives::FFrame_Locals >= 0 ? Stack.Locals : nullptr;
    return Field && Locals ? Locals + reinterpret_cast<const UProperty*>(Field)->GetOffset_ForInternal() : nullptr;
}

static int32_t GetPickupMaxStackSize(const FFortItemEntry& Entry)
{
    const UFortItemDefinition* Definition = Entry.ItemDefinition;
    return Definition ? FMath::Max(Definition->GetMaxStackSize(), 1) : 1;
}

// Whether a pickup's toss is over. The toss (0x6622F0) sets TossState InProgress before it returns, but AtRest only
// comes 5s after the pickup stops: outside a pickup target or a combine, the stop (0x662120) is called from the
// pickup's tick once its movement has had no velocity for 5s (0x684A70). Measured on a 1.7.2 server, a drop lay still
// 0.65s after it was tossed and was AtRest at 5.5s, so a second drop lay apart from the first for 5.5s before it
// merged. The projectile stops simulating when it comes to rest (StopSimulating clears its UpdatedComponent, then
// broadcasts OnProjectileStop: OnServerStopCallback) and doesn't move again, so that ends the toss too: a second drop
// merges about 0.9s after it is made.
static bool IsTossOver(AFortPickup* Pickup)
{
    UProjectileMovementComponent* Movement = Pickup->MovementComponent;
    return static_cast<FFortPickupLocationData&>(Pickup->PickupLocationData).TossState != EFortPickupTossState::GetInProgress() || (Movement && Movement->HasStoppedSimulating());
}

// A pickup that can merge or take another: one item that stacks, short of a full stack, at rest, not picked up and
// not flying into another.
static bool CanCombine(AFortPickup* Pickup)
{
    FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    FFortPickupLocationData& LocationData = Pickup->PickupLocationData;
    const int32_t MaxStackSize = GetPickupMaxStackSize(Entry);
    return Pickup->Role == ROLE_Authority && !Pickup->bPickedUp && !LocationData.CombineTarget && IsTossOver(Pickup)
        && Pickup->SupportsPickupCombine() && Pickup->MultiItemPickupEntries.Num() == 0 && MaxStackSize > 1 && Entry.Count > 0 && Entry.Count < MaxStackSize;
}

// Whether two pickups hold the same stack: item, level and durability (AFortInventory::CanStackWith's rules for an
// inventory, 1.7.2 0x62E040), for the same owner and mission (Save the World's loot can be for one player).
static bool IsSameStack(const AFortPickup* Pickup, const AFortPickup* Other)
{
    FFortItemEntry& Entry = Pickup->PrimaryPickupItemEntry;
    FFortItemEntry& OtherEntry = Other->PrimaryPickupItemEntry;
    return static_cast<UFortItemDefinition*>(Entry.ItemDefinition) == static_cast<UFortItemDefinition*>(OtherEntry.ItemDefinition) && Entry.Level == OtherEntry.Level
        && Entry.Durability == OtherEntry.Durability && Pickup->OptionalOwnerID == Other->OptionalOwnerID && Pickup->OptionalMissionGuid == Other->OptionalMissionGuid;
}

// Where a pickup is: its root component's location, which is the world location for a root with no parent (a
// pickup's collision cylinder), without the call GetTransform makes for each of the world's pickups.
static FVector GetPickupLocation(AFortPickup* Pickup)
{
    USceneComponent* Root = Pickup->GetRootComponent();
    return Root && !Root->AttachParent ? static_cast<FVector>(Root->RelativeLocation) : Pickup->GetTransform().GetLocation();
}

static uint64_t CombineCell(const UFortItemDefinition* Definition, const FVector& Location, int32_t OffsetX, int32_t OffsetY)
{
    const int64_t CellX = static_cast<int64_t>(FMath::FloorToFloat(Location.X / CombineRadius)) + OffsetX;
    const int64_t CellY = static_cast<int64_t>(FMath::FloorToFloat(Location.Y / CombineRadius)) + OffsetY;
    return reinterpret_cast<uintptr_t>(Definition) ^ (static_cast<uint64_t>(CellX) * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(CellY) * 0xC2B2AE3D27D4EB4Full);
}
namespace
{

    // ETInteractionType, a namespaced enum: its UEnum is /Script/FortniteGame.TInteractionType in every build (1.1 to
    // 1.8.2). Looked up as ETInteractionType it wasn't found, IT_Simple came out as 0xFF and every pickup's CanInteract,
    // which refuses anything but IT_Simple (1), said no: on 1.8.2 walking over ammo picked nothing up (#135).
    class TInteractionType
    {
        DefineUnrealEnum(TInteractionType, FortniteGame)
        DefineUEnumValue(IT_Simple)
    };

    // What an interaction asks an IFortInteractInterface about (0x20 bytes in 1.1 and 1.2, 0x28 from 1.7.2).
    struct FInteractionType
    {
        DefineUnrealStruct(FInteractionType, FortniteGame)

    public:
        DefineUProperty(uint8_t, InteractionType)
        DefineUProperty(FWeakObjectPtr, RequestingPawn)
        DefineUProperty(FWeakObjectPtr, InteractComponent)
        DefineUProperty(FVector, InteractPoint)
        // From 9.30 at the latest: whose interaction it is when it has no pawn (or none of its own).
        DefineUProperty(FWeakObjectPtr, RequestingPlayerController)
        static bool HasRequestingPlayerController() { return Member_RequestingPlayerController.IsAvailable(); }
        static ptrdiff_t RequestingPlayerControllerOffset() { return Member_RequestingPlayerController.GetOffsetChecked(); }

        static ptrdiff_t RequestingPawnOffset() { return Member_RequestingPawn.GetOffsetChecked(); }
        static ptrdiff_t InteractComponentOffset() { return Member_InteractComponent.GetOffsetChecked(); }
    };
}

void AFortPickup::CombineItemEntries(TStructArray<FFortItemEntry>& Entries, AFortInventory* Inventory)
{
    // UFortLootPackage::PickLootDrops (as the game's) only merges items that can't take more than one stack (resources,
    // ammo), so every roll of an ingredient such as planks stays its own entry. Core merges them before spawning, so a
    // drop is one pickup per stack; pickups that land near each other merge afterwards too (ConfigureDataForCombine). Weapons and
    // other single items keep a stack size of 1 and stay apart.
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        FFortItemEntry& Entry = Entries[Index];
        const UFortItemDefinition* Definition = Entry.ItemDefinition;
        const int32_t MaxStackSize = Definition && Inventory ? FMath::Max(Inventory->GetMaxStackSize(Definition), 1) : GetPickupMaxStackSize(Entry);
        for (int32_t Other = Index + 1; Other < Entries.Num() && Entry.Count < MaxStackSize; ++Other)
        {
            FFortItemEntry& Candidate = Entries[Other];
            if (static_cast<UFortItemDefinition*>(Candidate.ItemDefinition) != Definition || Candidate.Level != Entry.Level)
            {
                continue;
            }
            const int32_t Moved = FMath::Min<int32_t>(Candidate.Count, MaxStackSize - Entry.Count);
            Entry.Count = Entry.Count + Moved;
            Candidate.Count = Candidate.Count - Moved;
            if (Candidate.Count <= 0)
            {
                Entries.RemoveAt(Other--);
            }
        }
    }
}

uint32_t AFortPickup::GetPickupSourceTypeFlags() const
{
    if (Member_PickupSourceTypeFlags.IsAvailable())
    {
        return PickupSourceTypeFlags;
    }
    return HasByteSourceTypeFlags() ? Reflection::AccessMember<uint8_t>(this, Member_PickupSourceTypeFlagsByte) : 0;
}

AFortPickup* AFortPickup::CreatePickup(UWorld* World, const FFortItemEntry& ItemEntry, const FVector* SpawnLocation, const FRotator* SpawnRotation, AFortPlayerController* OptionalOwner, UClass* OverrideClass,
    int32_t InPickupSourceTypeFlags, uint8_t InPickupSpawnSource, bool bOnlyRelevantToOwner, AActor* InSpawnOwner)
{
    if (!Natives::AFortPickup_CreatePickup && !Finder::ResolvePickupLive())
    {
        return nullptr;
    }
    if (Natives::AFortPickup_CreateFromData)
    {
        // 4.1 on. bRandomRotation stays off: Core's callers set it themselves when they want it.
        FFortCreatePickupData PickupData;
        PickupData.World = World;
        PickupData.ItemEntry = &ItemEntry;
        PickupData.SpawnLocation = SpawnLocation;
        PickupData.SpawnRotation = SpawnRotation;
        PickupData.PlayerController = OptionalOwner;
        PickupData.OverrideClass = OverrideClass;
        PickupData.SpawnOwner = InSpawnOwner;
        PickupData.bOnlyRelevantToOwner = bOnlyRelevantToOwner;
        // Other, the build's (15 on 4.1, 0 by 6.00, where 15 is Player | Destruction | Container | AI), unless the caller
        // says where the pickup came from.
        if (InPickupSourceTypeFlags >= 0)
        {
            PickupData.PickupSourceTypeFlags = static_cast<uint32_t>(InPickupSourceTypeFlags);
        }
        else if (const uint8_t Other = EFortPickupSourceTypeFlag::GetOther(); Other != Reflection::InvalidEnumValue)
        {
            PickupData.PickupSourceTypeFlags = Other;
        }
        PickupData.PickupSpawnSource = InPickupSpawnSource;
        if (Natives::bCreatePickupDataHoldsItemEntry)
        {
            // World +0x0, the entry (copied, as the build's callers do) +0x8, then the tail after it: SpawnLocation +0x0,
            // SpawnRotation +0xC, PlayerController +0x18, OverrideClass +0x20, SpawnOwner +0x28, PickupSourceTypeFlags
            // +0x30, PickupSpawnSource +0x31, bRandomRotation (bit 0) and bOnlyRelevantToOwner (bit 1) +0x32.
            const UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
            const int32_t EntrySize = EntryStruct->GetStructureSize();
            const int32_t TailOffset = Natives::CreatePickupDataTailOffset;
            if (TailOffset < 8 + EntrySize)
            {
                return nullptr;
            }
            TArray<uint8_t> Data;
            Data.AddZeroed(TailOffset + 0x38);
            uint8_t* const Base = Data.GetData();
            uint8_t* const Tail = Base + TailOffset;
            EntryStruct->InitializeStruct(Base + 8);
            EntryStruct->CopyScriptStruct(Base + 8, &ItemEntry);
            *reinterpret_cast<UWorld**>(Base) = World;
            *reinterpret_cast<FVector*>(Tail) = SpawnLocation ? *SpawnLocation : FVector(0.0f, 0.0f, 0.0f);
            *reinterpret_cast<FRotator*>(Tail + 0xC) = SpawnRotation ? *SpawnRotation : FRotator(0.0f, 0.0f, 0.0f);
            *reinterpret_cast<AFortPlayerController**>(Tail + 0x18) = OptionalOwner;
            *reinterpret_cast<UClass**>(Tail + 0x20) = OverrideClass;
            Tail[0x30] = static_cast<uint8_t>(PickupData.PickupSourceTypeFlags);
            Tail[0x31] = PickupData.PickupSpawnSource;
            *reinterpret_cast<AActor**>(Tail + 0x28) = PickupData.SpawnOwner;
            Tail[0x32] = (PickupData.bRandomRotation ? 1 : 0) | (bOnlyRelevantToOwner ? 2 : 0);
            using FCreateFromDataWithEntry = AFortPickup* (*)(const uint8_t* PickupData);
            AFortPickup* const Pickup = reinterpret_cast<FCreateFromDataWithEntry>(Natives::AFortPickup_CreateFromData)(Base);
            EntryStruct->DestroyStruct(Base + 8);
            return Pickup;
        }
        if (HasByteSourceTypeFlags())
        {
            FFortCreatePickupDataByteFlags ByteData;
            ByteData.World = PickupData.World;
            ByteData.ItemEntry = PickupData.ItemEntry;
            ByteData.SpawnLocation = PickupData.SpawnLocation;
            ByteData.SpawnRotation = PickupData.SpawnRotation;
            ByteData.PlayerController = PickupData.PlayerController;
            ByteData.OverrideClass = PickupData.OverrideClass;
            ByteData.SpawnOwner = PickupData.SpawnOwner;
            ByteData.PickupSourceTypeFlags = static_cast<uint8_t>(PickupData.PickupSourceTypeFlags);
            ByteData.PickupSpawnSource = PickupData.PickupSpawnSource;
            ByteData.bRandomRotation = PickupData.bRandomRotation;
            ByteData.bOnlyRelevantToOwner = PickupData.bOnlyRelevantToOwner;
            using FCreateFromDataByteFlags = AFortPickup* (*)(const FFortCreatePickupDataByteFlags& PickupData);
            return reinterpret_cast<FCreateFromDataByteFlags>(Natives::AFortPickup_CreateFromData)(ByteData);
        }
        return Natives::AFortPickup_CreateFromData(PickupData);
    }
    return Natives::AFortPickup_CreatePickup(World, ItemEntry, SpawnLocation, SpawnRotation, OptionalOwner, OverrideClass, 0, 0, 0);
}

void AFortPickup::TossPickup(const FVector& FinalLocation, AFortPawn* ItemOwner, int32_t OverrideMaxStackCount, bool bToss, uint8_t InPickupSourceTypeFlags)
{
    // 1.8 added bToss (execTossPickup, 0xB47C70, reads four parameters and passes the last to 0x698240). Without it the
    // toss (0x67D9E0, AFortPickup slot 0x678) starts the pickup at FinalLocation instead of where it is, so its launch
    // covers no distance: every pickup Core tossed on 1.8 appeared on its spot instead of flying there (#108). Core's
    // tosses left the parameter at zero, as it is a parameter 1.1 to 1.7.2 don't have.
    //
    // What clients see of a toss from 4.5 on (#384): the pickup has bClientUseInterpolationOnly (AFortPickup's and
    // AFortPickupAthena's constructors, 5.40 0xF8B830 and 0x14BC220), so SetupPickupMesh (0xFA7CA0) turns a client's
    // simulation off and interpolates the pickup effect toward the replicated positions instead
    // (PostNetReceiveLocationAndRotation 0xFA32A0 -> MoveInterpolationTarget). TickInterpolation (0x2444210) keeps the
    // effect InterpLocationTime (0.1s) behind, so a pickup falling at the speed SetupForMovementCompToss caps it to (its
    // launch speed, about 500 to 650) is drawn 50 to 65 units above where it is. The server's bounces (Bounciness 0.6
    // under Battle Royale's gravity of 2800: 5 to 20 units, measured on 5.40) are smaller than that, so the effect lands
    // without turning back up. That is the game's own toss and the client's own smoothing, not something Core changes.
    //
    // 6.22 adds InPickupSourceTypeFlags (execTossPickup, CL-4543176 0x15C92E0, reads five parameters; the toss 0x106B630
    // ors the last into PickupSourceTypeFlags +0x4A0 after its slot 0xD6 toss).
    static const bool bHasToss = StaticFunction_TossPickup()->FindPropertyByName(FName(L"bToss", FNAME_Find)) != nullptr;
    static const bool bHasSourceTypeFlags = StaticFunction_TossPickup()->FindPropertyByName(FName(L"InPickupSourceTypeFlags", FNAME_Find)) != nullptr;
    Reflection::FParams Params(StaticFunction_TossPickup());
    Params.Set(L"FinalLocation", FinalLocation);
    Params.Set(L"ItemOwner", ItemOwner);
    Params.Set(L"OverrideMaxStackCount", OverrideMaxStackCount);
    if (bHasToss)
    {
        Params.Set(L"bToss", bToss);
    }
    if (bHasSourceTypeFlags)
    {
        Params.Set(L"InPickupSourceTypeFlags", InPickupSourceTypeFlags);
    }
    Params.Call(this);
#if WITH_SERVER_CODE
    // Core's tosses merge into a pickup of the same stack near where they land (ConfigureDataForCombine), as 21.40's server sets
    // a toss to (SetCombinePickupsWhenTossCompletes). A pickup placed rather than tossed (bToss false, as K2_SpawnPickupInWorld
    // passes it for 7.00+ Creative's Item Spawner, #485) stays its own: the spawner keeps the pickup it spawned
    // (SpawnedPickups) until its OnPickup, so merging it into a drop nearby would leave the spawner waiting on it.
    if (Role == ROLE_Authority)
    {
        SetCombinePickupsWhenTossCompletes(bToss);
        BindServerMovementCallbacks(this);
    }
#endif
}

void AFortPickup::TossFromContainer(const FVector& FinalLocation, const FVector& LaunchVelocity)
{
    // A toss (1.7.2 0x6622F0, run by 0x680570 on the server) launches the pickup's projectile movement at 45 degrees with
    // a horizontal speed of the distance over the fly time, and clients play it from the replicated movement (the
    // pickup's PostNetReceiveVelocity, 0x67BAD0, feeds the projectile). A container's loot leaves at the container's own
    // toss velocity instead and lands where its bounces take it, and bTossedFromContainer tells clients
    // (OnRep_TossedFromContainer, 0x67A830: the pickup effect's OnTossed and the touch collision).
    TossPickup(FinalLocation, nullptr, 0);
    UProjectileMovementComponent* Movement = MovementComponent;
    if (Movement && Role == ROLE_Authority)
    {
        Movement->Velocity = LaunchVelocity;
        Movement->MaxSpeed = LaunchVelocity.Size();
    }
    if (Member_bTossedFromContainer.IsAvailable())
    {
        bTossedFromContainer = true;
    }
}

void AFortPickup::TossOntoFloor(const FVector& FloorLocation, AFortPawn* ItemOwner, float LaunchUpSpeed)
{
    // A toss doesn't reach the location it is given (#89). 0x680570 launches at 45 degrees with a horizontal speed of the
    // distance over the fly time (about 1.4s) and drops the gravity its solver (0x2A7160) works out for that flight, so the
    // pickup falls under the world's (2800 in Battle Royale): from a body's height, aimed 1.5 to 2.5m out, it came down
    // 10 to 35 out, and the items lay in a pile. The launch is replaced with one solved for the movement's own gravity: up
    // Rise over the higher of the start and the landing, down onto the floor with the pickup's collision resting on it
    // (its root is 80 above it), with the horizontal speed spread over the flight and the hops that follow (each bounce
    // keeps Bounciness of the vertical speed and 1 - Friction of the horizontal: 0.6 and 0.5). Measured on a 1.7.2 server,
    // pickups come to rest within 10 of their spot, after about a second. One aimed past a ledge still lands on the upper
    // floor, short of it. Given a LaunchUpSpeed, it rises as far as that speed takes it instead of Rise.
    constexpr float DefaultRise = 70.0f;
    TossPickup(FloorLocation, ItemOwner, 0);
    UProjectileMovementComponent* Movement = MovementComponent;
    const float Gravity = Movement && Role == ROLE_Authority ? -Movement->GetGravityZ() : 0.0f;
    if (Gravity <= 0.0f)
    {
        return;
    }

    const FVector Start = GetTransform().GetLocation();
    FVector Origin;
    FVector Extent;
    GetActorBounds(true, Origin, Extent);
    const float RestHeight = FMath::Max(Start.Z - (Origin.Z - Extent.Z), 0.0f);
    const FVector Target(FloorLocation.X, FloorLocation.Y, FloorLocation.Z + RestHeight);
    const float Rise = LaunchUpSpeed > 0.0f ? LaunchUpSpeed * LaunchUpSpeed / (2.0f * Gravity) : DefaultRise;
    const float Apex = FMath::Max(Start.Z, Target.Z) + Rise;
    const float UpSpeed = FMath::Sqrt(2.0f * Gravity * (Apex - Start.Z));
    const float FallSpeed = FMath::Sqrt(2.0f * Gravity * (Apex - Target.Z));
    const float Restitution = FMath::Clamp(Movement->Bounciness * (1.0f - Movement->Friction), 0.0f, 0.9f);
    const float HopTime = 2.0f * FallSpeed / Gravity * Restitution / (1.0f - Restitution);
    const float FlyTime = (UpSpeed + FallSpeed) / Gravity;
    const float Distance = FMath::Sqrt(FMath::Square(Target.X - Start.X) + FMath::Square(Target.Y - Start.Y));
    const float Speed = Distance / (FlyTime + HopTime);
    const FVector Direction = Distance > 1.0f ? FVector((Target.X - Start.X) / Distance, (Target.Y - Start.Y) / Distance, 0.0f) : FVector(0.0f, 0.0f, 0.0f);
    const FVector LaunchVelocity(Direction.X * Speed, Direction.Y * Speed, UpSpeed);
    Movement->Velocity = LaunchVelocity;
    Movement->MaxSpeed = LaunchVelocity.Size();
}

void AFortPickup::SetPickupTarget(AFortPawn* PickupTarget, float InFlyTime, const FVector InStartDirection, bool bPlayPickupSound)
{
    if (!Natives::AFortPickup_SetPickupTarget && !Finder::ResolvePickupGiveLive())
    {
        return;
    }
    // Virtual from 10.00, as every caller in 21.40 calls it: AFortPickupCreative's override (10.40 0x12552F0, 12.50
    // 0x19C74C0, 21.40 0x149125B40; intact) asks its cost component whether the pawn can pay before Super and charges
    // the pawn once the pickup is on its way.
    const int32_t Index = Natives::AFortPickup_SetPickupTargetIndex;
    const auto Function = Index >= 0 ? reinterpret_cast<decltype(Natives::AFortPickup_SetPickupTarget)>((*reinterpret_cast<void***>(this))[Index]) : Natives::AFortPickup_SetPickupTarget;
    // The clients refuse a pickup that flies into another (1.7.2 0x6783E0), but one can ask for it before it hears of the
    // combine, and SetPickupTarget looks at bPickedUp alone (21.40 0x14A2AE040): the pickup goes to the pawn, out of the
    // combine, whose end would otherwise give its count to the other pickup and destroy it on its way.
    bool bWasCombining = false;
    TakeCombine(this, bWasCombining);
    if (bWasCombining)
    {
        FFortPickupLocationData& LocationData = PickupLocationData;
        LocationData.CombineTarget = nullptr;
    }
    Function(this, PickupTarget, InFlyTime, InStartDirection, bPlayPickupSound);
    // Refused (AFortPickupCreative's cost): back to where it lay.
    if (bWasCombining && !bPickedUp)
    {
        CancelCombine(this);
    }
}

bool AFortPickup::CanInteract(AFortPlayerPawn* RequestingPawn)
{
    return RequestingPawn && AskCanInteract(this, RequestingPawn, nullptr, RequestingPawn);
}

bool AFortPickup::CanInteractFromVehicle(AFortPlayerPawn* Vehicle, AFortPlayerController* Driver)
{
    if (!Vehicle || !Driver)
    {
        return false;
    }
    // 11.01's CanInteract (0x1855FD0) refuses a pawn that IsDrivingVehicle (slot 0x1F6, which a character vehicle answers
    // with true), but it also takes an interaction that has only the RequestingPlayerController: the inventory owner
    // (0x17490F0) and the owner's id (0x1863370) come from it, and what it asks the pawn is behind a null check.
    if (FInteractionType::HasRequestingPlayerController() && Finder::PickupCanInteractAllowsNoPawn())
    {
        return AskCanInteract(this, nullptr, Driver, Vehicle);
    }
    // Core's, where that null check wasn't found (11.10's 0x187D910 is compiled differently, 10.x's wasn't read): the same
    // questions asked here, without the team and cost AFortPickupCreative's own override asks about.
    const FFortItemEntry& Entry = PrimaryPickupItemEntry;
    AFortInventory* Inventory = static_cast<AFortInventory*>(Driver->WorldInventory);
    const AFortPlayerState* DriverState = Cast<AFortPlayerState>(static_cast<APlayerState*>(Driver->PlayerState));
    const bool bDriversToTake = OptionalOwnerID == -1 || (DriverState && OptionalOwnerID == DriverState->WorldPlayerId);
    return !bPickedUp && bDriversToTake && Inventory && Inventory->GetOverflowAmount(Entry, false) < Entry.Count;
}

static bool AskCanInteract(AFortPickup* Pickup, AFortPlayerPawn* RequestingPawn, AFortPlayerController* RequestingController, AFortPlayerPawn* InteractingPawn)
{
    static UClass* InteractInterface = FindObject<UClass>(nullptr, L"/Script/FortniteGame.FortInteractInterface");
    if (!InteractInterface || !Finder::ResolvePickupCanInteractLive(AFortPickup::PickedUpOffset()))
    {
        return false;
    }
    void* Interface = Natives::UObject_GetInterfaceAddress(Pickup, InteractInterface);
    UScriptStruct* InteractionStruct = FInteractionType::StaticStruct();
    const uint8_t Simple = TInteractionType::GetIT_Simple();
    if (!Interface || !InteractionStruct || Simple == Reflection::InvalidEnumValue)
    {
        static bool bReported = false;
        if (!bReported)
        {
            bReported = true;
            UE_LOG(LogFortPickup, Error, TEXT("Pickup: can't ask %s whether it can be picked up (interface %s, FInteractionType %s, IT_Simple %u)"), *Pickup->GetName(), (Interface != nullptr) ? TEXT("true") : TEXT("false"), (InteractionStruct != nullptr) ? TEXT("true") : TEXT("false"), Simple);
        }
        return false;
    }

    // As FInteractionType's constructor builds it for AFortPlayerPawnAthena's overlap (1.8.1 0x5DC180): the type, the
    // pawn, no component and no point. From 1.7.2 an unreflected weak pointer sits between the pawn and the component,
    // and the constructor points it at the pawn too.
    TArray<uint8_t> Storage;
    Storage.AddZeroed(static_cast<int32_t>(InteractionStruct->GetStructureSize()));
    FInteractionType* Interaction = reinterpret_cast<FInteractionType*>(Storage.GetData());
    InteractionStruct->InitializeStruct(Interaction);
    Interaction->InteractionType = Simple;
    Interaction->RequestingPawn = FWeakObjectPtr(RequestingPawn);
    Interaction->InteractComponent = FWeakObjectPtr();
    Interaction->InteractPoint = FVector(0.0f, 0.0f, 0.0f);
    ptrdiff_t SecondPawn = FInteractionType::RequestingPawnOffset() + static_cast<ptrdiff_t>(sizeof(FWeakObjectPtr));
    // Where RequestingPlayerController follows the pawn, the second pointer comes after it (11.01 +0x14). Creative's pickup
    // reads the pawn there (AFortPickupCreative's CanInteract, 11.01 0x134DBD0, asks its team and its cost) and refuses none.
    if (FInteractionType::HasRequestingPlayerController() && FInteractionType::RequestingPlayerControllerOffset() == SecondPawn)
    {
        Interaction->RequestingPlayerController = FWeakObjectPtr(RequestingController);
        SecondPawn += sizeof(FWeakObjectPtr);
    }
    if (FInteractionType::InteractComponentOffset() - SecondPawn == static_cast<ptrdiff_t>(sizeof(FWeakObjectPtr)))
    {
        *reinterpret_cast<FWeakObjectPtr*>(Storage.GetData() + SecondPawn) = FWeakObjectPtr(InteractingPawn);
    }
    const bool bCanInteract = CallVirtual<bool>(Interface, Natives::IFortInteractInterface_CanInteractIndex, static_cast<const void*>(Interaction));
    InteractionStruct->DestroyStruct(Interaction);
    return bCanInteract;
}

bool AFortPickup::CheckForRePickup(AFortPlayerPawn* FortPlayerPawn)
{
    UWorld* const World = AFortPlayerPawn::HasAutoPickupDropRepickupDelay() && HasSpawnedTime() ? GetWorld() : nullptr;
    if (World && World->GetTimeSeconds() - SpawnedTime > static_cast<FScalableFloat&>(FortPlayerPawn->AutoPickupDropRepickupDelay).GetValueAtLevel(0.0f))
    {
        return true;
    }
    AFortPawn* const Dropper = PawnWhoDroppedPickup;
    if (Dropper == FortPlayerPawn)
    {
        return false;
    }
    // A mech and its riders are one.
    const auto GetCharacterVehicle = [](AFortPlayerPawn* Pawn) -> AActor*
    {
        AFortCharacterVehicle* const Vehicle = Pawn ? Cast<AFortCharacterVehicle>(Pawn) : nullptr;
        return Vehicle || !Pawn ? Vehicle : Cast<AFortCharacterVehicle>(Pawn->GetVehicleActor());
    };
    AActor* const DropperVehicle = Dropper && AFortCharacterVehicle::StaticClass() ? GetCharacterVehicle(Cast<AFortPlayerPawn>(Dropper)) : nullptr;
    return !DropperVehicle || GetCharacterVehicle(FortPlayerPawn) != DropperVehicle;
}

bool AFortPickup::IsAllowedToAutoPickUpItemOnServer(const AFortPlayerController* PlayerController)
{
    // 11.10+: the build's own rule is whole (CL-10082788 0x188E420, slot 0xCB): ammo, ingredients, traps and resources; and, while
    // bAthenaAutoPickupStackables is set, a consumable or weapon whose stack is more than one, where the controller has a stack of it
    // that isn't full.
    if (UFortRuntimeOptions::HasAthenaAutoPickupStackables() && Finder::ResolvePickupIsAllowedToAutoPickUpLive(UFortRuntimeOptions::AthenaAutoPickupStackablesOffset()))
    {
        return CallVirtual<bool>(this, Natives::AFortPickup_IsAllowedToAutoPickUpItemOnServerIndex, PlayerController);
    }
    // 1.8.1's overlap (0x42A570) takes ammo, traps and resources: its "bt 0x108002" is EFortItemType 1, 15 and 20, which
    // are Ammo, Trap and WorldResource in 1.8.1 and 1.8.2 (both have Consumable at 6). They are compared by name here.
    const UFortItemDefinition* ItemDefinition = static_cast<FFortItemEntry&>(PrimaryPickupItemEntry).ItemDefinition;
    if (!ItemDefinition)
    {
        return false;
    }
    const EFortItemType ItemType = static_cast<EFortItemType>(ItemDefinition->ItemType);
    if (ItemType == EFortItemType::GetAmmo() || ItemType == EFortItemType::GetTrap() || ItemType == EFortItemType::GetWorldResource())
    {
        return true;
    }

    // 9.40+: the virtual (10.40 0x1703510, AFortPickup slot 0x650; 9.40 inlines it in TurnOnCompCollision, 0x16BBEC0)
    // also allows a consumable while UFortRuntimeOptions::bAutoPickupConsumables is set, and TurnOnCompCollision
    // (10.40 0x170FF50) lets the server's touch capsule overlap only for what it allows. The server half that took a
    // consumable is stripped; 9.40's rule takes it only onto a stack of it the player has that isn't full (21.40's
    // virtual is given the controller for that).
    if (ItemType != EFortItemType::GetConsumable() || !UFortRuntimeOptions::HasAutoPickupConsumables())
    {
        return false;
    }
    const UFortRuntimeOptions* RuntimeOptions = UFortRuntimeOptions::Get();
    AFortInventory* Inventory = PlayerController ? static_cast<AFortInventory*>(PlayerController->WorldInventory) : nullptr;
    if (!RuntimeOptions || !RuntimeOptions->bAutoPickupConsumables || !Inventory)
    {
        return false;
    }
    const int32_t MaxStackSize = Inventory->GetMaxStackSize(ItemDefinition);
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry* Entry = Instances[Index] ? &static_cast<FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == ItemDefinition && Entry->Count < MaxStackSize)
        {
            return true;
        }
    }
    return false;
}

void AFortPickup::SetOptionalOwner(const AFortPlayerController* PlayerController, bool bPickupOnlyRelevantToOwner)
{
    const AFortPlayerState* const PlayerState = PlayerController ? Cast<AFortPlayerState>(static_cast<APlayerState*>(PlayerController->PlayerState)) : nullptr;
    const int32_t WorldPlayerId = PlayerState ? static_cast<int32_t>(PlayerState->WorldPlayerId) : -1;
    if (Role != ROLE_Authority)
    {
        return;
    }
    OptionalOwnerID = WorldPlayerId;
    if (WorldPlayerId != -1 && !AFortGameModeAthena::GetCurrent(this))
    {
        bOnlyRelevantToOwner = bPickupOnlyRelevantToOwner;
    }
}

void AFortPickup::SetOptionalMissionGuid(const FGuid& InMissionGuid)
{
    if (Role == ROLE_Authority)
    {
        OptionalMissionGuid = InMissionGuid;
    }
}

bool FFortPickupLocationData::IsCombineAvailable()
{
    return Member_CombineTarget.IsAvailable() && Member_LootInitialPosition.IsAvailable() && Member_FlyTime.IsAvailable() && Member_TossState.IsAvailable();
}

bool FFortPickupLocationData::CanRestAt()
{
    static const bool bCanRestAt = Member_FinalTossRestLocation.IsAvailable() && EFortPickupTossState::GetAtRest() != Reflection::InvalidEnumValue;
    return bCanRestAt;
}

void AFortPickup::OnRep_PickupLocationData()
{
    Reflection::FParams Params(StaticFunction_OnRep_PickupLocationData());
    Params.Call(this);
}

void AFortPickup::SetCombinePickupsWhenTossCompletes(const bool CombinePickupsWhenTossCompletes)
{
    if (Member_bCombinePickupsWhenTossCompletes.IsAvailable())
    {
        bCombinePickupsWhenTossCompletes = CombinePickupsWhenTossCompletes;
    }
}

static void BindServerMovementCallbacks(AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    if (Pickup->Role != ROLE_Authority)
    {
        return;
    }
    // 4.0's PostInitializeComponents binds the server's stop callback as the pickup spawns; that function is intact and
    // Core doesn't hook it, so Core binds the callbacks the build doesn't as it tosses the pickup, before the toss can end.
    UProjectileMovementComponent* Movement = Pickup->MovementComponent;
    if (bBindServerStopCallback && Movement)
    {
        FMulticastScriptDelegate& StopDelegate = Movement->OnProjectileStop;
        StopDelegate.AddUniqueDynamic(Pickup, OnServerStopCallbackFunction->GetFName());
    }
    else if (!OnServerStopCallbackFunction)
    {
        // Nothing can tell Core the toss ended (WatchTossedPickups says why).
        TossedPickups.Add(TWeakObjectPtr<AFortPickup>(Pickup));
        if (!bWatchTossedPickupsQueued)
        {
            bWatchTossedPickupsQueued = GameThread::Enqueue(&WatchTossedPickups);
        }
    }
    if (OnServerBounceCallbackFunction && Movement)
    {
        FMulticastScriptDelegate& BounceDelegate = Movement->OnProjectileBounce;
        BounceDelegate.AddUniqueDynamic(Pickup, OnServerBounceCallbackFunction->GetFName());
    }
#endif
}

void AFortPickup::OnServerStopCallback(const FHitResult& Hit)
{
    // 4.0 on, the build's own (4.1 0xD87880, 4.5 0xDC2DB0, 5.40 0xFA2520), all of it a client build keeps: on the server,
    // with a movement component, bServerStoppedSimulation goes on, and its OnRep stops a client's simulation of the toss.
    if (OnServerStopCallbackIndex >= 0)
    {
        CallVirtual<void>(this, OnServerStopCallbackIndex, &Hit);
    }
#if WITH_SERVER_CODE
    // The rest is server code: a toss that combines when it completes merges into a pickup near where it came to rest.
    // Before 4.0 Core binds this to its own tosses alone, and each of those combines.
    if (Role == ROLE_Authority && (!Member_bCombinePickupsWhenTossCompletes.IsAvailable() || bCombinePickupsWhenTossCompletes))
    {
        ConfigureDataForCombine(0);
    }
    if (UAthenaAIServiceLoot* const LootService = Role == ROLE_Authority ? UAthenaAIServiceLoot::GetCurrent(GetWorld()) : nullptr)
    {
        LootService->RegisterPickupLoot(*this);
    }
    else if (Role == ROLE_Authority && Natives::UFortServerBotManagerAthena_LastNewPickupLootTimeOffset > 0)
    {
        UFortServerBotManagerAthena::OnPickupTossEnded(this);
    }
#endif
}

void AFortPickup::OnServerBounceCallback(const FHitResult& Hit, const FVector& ImpactVelocity)
{
#if WITH_SERVER_CODE
    // 4.5 to 5.40 have no OnServerBounceCallback (21.40's, bound to the movement's OnProjectileBounce on the server), and
    // nothing in a client build bumps ServerImpactSoundFlash: the bump is server code. The pickup's NotifyHit decides on
    // the landed sound (4.5 0xDC1410, 5.40 0xFA0A60): a hit the pickup moved itself into, a second after the last sound,
    // and on 5.40 one whose Z force passes LandSoundZForceThreshold; where it plays the sound it sets
    // LastLandedSoundPlayTime to the world's time. The server's own NotifyHit runs for the hit as the move that made it
    // ends, before the movement's HandleImpact broadcasts the bounce, so a bounce whose hit played the sound finds
    // LastLandedSoundPlayTime at this moment's time, and clients that don't simulate the pickup play it from the flash.
    UWorld* World = GetWorld();
    if (Role != ROLE_Authority || !World || LastLandedSoundPlayTime != World->GetTimeSeconds())
    {
        return;
    }
    ServerImpactSoundFlash = static_cast<uint8_t>(ServerImpactSoundFlash + 1);
#endif
}

bool AFortPickup::ConfigureDataForCombine(int32_t OverrideMaxStackCount)
{
#if WITH_SERVER_CODE
    // Pickups of the same item that come to rest near each other merge into one (pickup combining did nothing). The client
    // half is in every build: PickupLocationData's CombineTarget sends OnRep_PickupLocationData (1.7.2 0x67A7A0; 1.2
    // 0x1405EA760, 1.8 0x690DD0) to its combine branch (0x681C30), which stops the toss (0x662120) and sets a timer for
    // FlyTime, and the pickup's tick (0x6832A0 -> 0x684B10) moves it from LootInitialPosition into the target over
    // FlyTime; while it has a target it can't be picked up (0x6783E0). The server half is server code a client build
    // doesn't have: the timer is bound to the shared empty function, and nothing sets a CombineTarget. It starts as the
    // toss completes (OnServerStopCallback): the pickup flies into the nearest resting pickup of the same stack within
    // CombineRadius with room for it (FindExistingPickupNear), and when FlyTime is up the target takes what fits of its
    // count (ReachedCombineTarget). What doesn't fit stays in the pickup, which goes back to where it landed (CancelCombine). A
    // landed pickup stays one of the resting ones, so two pickups are compared when the later of them comes to rest,
    // wherever the earlier one landed.
    static const bool bCombineAvailable = []()
    {
        const bool bAvailable = AFortPickup::HasPickupLocationData() && AFortPickup::HasPickedUp() && AFortPickup::StaticFunction_OnRep_PickupLocationData()
            && FFortPickupLocationData::IsCombineAvailable() && EFortPickupTossState::GetInProgress() != Reflection::InvalidEnumValue;
        if (!bAvailable)
        {
            UE_LOG(LogFortPickup, Error, TEXT("Pickup: this build doesn't reflect what pickup combining uses (PickupLocationData's CombineTarget, LootInitialPosition, FlyTime, TossState), pickups won't combine"));
        }
        return bAvailable;
    }();
    if (!bCombineAvailable || !CanCombine(this))
    {
        return false;
    }

    // One of the resting pickups from now on, in the cell it lies in.
    const UFortItemDefinition* Definition = static_cast<FFortItemEntry&>(PrimaryPickupItemEntry).ItemDefinition;
    const FVector Location = GetPickupLocation(this);
    RestingPickupCells.FindOrAdd(CombineCell(Definition, Location, 0, 0)).AddUnique(TWeakObjectPtr<AFortPickup>(this));

    // A pickup that others fly into stays.
    if (GetIncomingCount(this) > 0)
    {
        return false;
    }
    AFortPickup* const Target = FindExistingPickupNear(Location, static_cast<uint32_t>(FMath::Max(OverrideMaxStackCount, 0)));
    UWorld* World = Target ? GetWorld() : nullptr;
    if (!World)
    {
        return false;
    }
    FFortPickupLocationData& LocationData = PickupLocationData;
    LocationData.CombineTarget = Target;
    LocationData.LootInitialPosition = GetTransform().GetLocation();
    LocationData.FlyTime = CombineFlyTime;
    OnRep_PickupLocationData();
    ForceNetUpdate();

    // The combine branch's timer for FlyTime runs here too, but it is bound to server code a client build doesn't have
    // (the shared empty function): Core's calls ReachedCombineTarget. The serial tells a combine from a later one of
    // the same pickup.
    static uint64_t LastSerial = 0;
    const uint64_t Serial = ++LastSerial;
    FPickupCombine Combine{ this, Target, static_cast<FFortItemEntry&>(PrimaryPickupItemEntry).Count, {}, Serial };
    World->GetTimerManager().SetTimer(Combine.TimerHandle, FTimerDelegate::CreateLambda([Serial]()
    {
        FPickupCombine* const Ended = PickupCombines.FindByPredicate([Serial](const FPickupCombine& InFlight) { return InFlight.Serial == Serial; });
        if (!Ended)
        {
            return;
        }
        // This call has nothing left to clear.
        Ended->TimerHandle = {};
        if (AFortPickup* Combining = Ended->Pickup.Get())
        {
            Combining->ReachedCombineTarget();
        }
        else
        {
            PickupCombines.RemoveAll([Serial](const FPickupCombine& InFlight) { return InFlight.Serial == Serial; });
        }
    }), CombineFlyTime, false);
    PickupCombines.Add(Combine);

    // A pawn starting to pick the target up sends this one back at once (HandleCombineTargetPickupAttempted): the
    // pickup's tick moves it toward the target as it is now (5.0 CL-4204761 0xF55420: VInterpTo from LootInitialPosition
    // to the CombineTarget's root, then SetActorLocation), on the server and on each client, so it would follow the
    // target to the pawn (#344: light bullets from a chest flying into floor ammo the player then walked over ended up at
    // the player).
    if (HandleCombineTargetPickupAttemptedFunction)
    {
        FMulticastScriptDelegate& TargetPickupAttempted = Target->OnPickupAttempted;
        TargetPickupAttempted.AddUniqueDynamic(this, HandleCombineTargetPickupAttemptedFunction->GetFName());
    }
    return true;
#else
    return false;
#endif
}

bool AFortPickup::SupportsPickupCombine()
{
    const int32_t Index = Natives::AFortPickup_SupportsPickupCombineIndex;
    if (Index >= 0)
    {
        return CallVirtual<bool>(this, Index);
    }
    return !FFortItemEntry::HasItemVariant() || static_cast<const FFortItemEntry&>(PrimaryPickupItemEntry).PickupVariantIndex == INDEX_NONE;
}

// The pickup CancelCombine leaves out of the search below: a pawn is picking it up, but its bPickedUp isn't set yet.
static const AFortPickup* PickupBeingTaken = nullptr;

AFortPickup* AFortPickup::FindExistingPickupNear(const FVector& Location, uint32_t OverrideMaxStackCount) const
{
    const FFortItemEntry& Entry = PrimaryPickupItemEntry;
    const UFortItemDefinition* Definition = Entry.ItemDefinition;
    const int32_t MaxStackSize = OverrideMaxStackCount > 0 ? static_cast<int32_t>(OverrideMaxStackCount) : GetPickupMaxStackSize(Entry);
    AFortPickup* Nearest = nullptr;
    float NearestDistanceSquared = CombineRadius * CombineRadius;
    // The closest pickup of the item it passed over, and why, for the line below when a pawn's drop merges with none
    // (loot lying a little apart from loot of the same item is common, and stays quiet).
    AFortPickup* Missed = nullptr;
    float MissedDistanceSquared = 4.0f * CombineRadius * CombineRadius;
    const wchar_t* MissedReason = nullptr;
    for (int32_t OffsetX = -1; OffsetX <= 1; ++OffsetX)
    {
        for (int32_t OffsetY = -1; OffsetY <= 1; ++OffsetY)
        {
            const uint64_t CellKey = CombineCell(Definition, Location, OffsetX, OffsetY);
            TArray<TWeakObjectPtr<AFortPickup>>* Cell = RestingPickupCells.Find(CellKey);
            if (!Cell)
            {
                continue;
            }
            Cell->RemoveAll([](const TWeakObjectPtr<AFortPickup>& Resting)
            {
                AFortPickup* Pickup = Resting.Get();
                return !Pickup || !CanCombine(Pickup);
            });
            for (const TWeakObjectPtr<AFortPickup>& Resting : *Cell)
            {
                AFortPickup* Other = Resting.Get();
                if (Other == this || Other == PickupBeingTaken)
                {
                    continue;
                }
                const FVector OtherLocation = GetPickupLocation(Other);
                const float DistanceSquared = FMath::Square(OtherLocation.X - Location.X) + FMath::Square(OtherLocation.Y - Location.Y) + FMath::Square(OtherLocation.Z - Location.Z);
                const int32_t OtherCount = static_cast<FFortItemEntry&>(Other->PrimaryPickupItemEntry).Count + GetIncomingCount(Other);
                const wchar_t* Reason = DistanceSquared > CombineRadius * CombineRadius ? L"out of reach"
                    : OtherCount >= MaxStackSize ? L"full"
                    : !IsSameStack(this, Other) ? L"another item, level, durability, owner or mission"
                    : nullptr;
                if (!Reason && DistanceSquared <= NearestDistanceSquared)
                {
                    Nearest = Other;
                    NearestDistanceSquared = DistanceSquared;
                }
                else if (Reason && DistanceSquared < MissedDistanceSquared)
                {
                    Missed = Other;
                    MissedDistanceSquared = DistanceSquared;
                    MissedReason = Reason;
                }
            }
            if (Cell->Num() == 0)
            {
                RestingPickupCells.Remove(CellKey);
            }
        }
    }
    if (!Nearest && Missed && static_cast<AFortPawn*>(PawnWhoDroppedPickup))
    {
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %d %s came to rest %.0f from %s and stays apart (%s)"), static_cast<int32_t>(Entry.Count), Definition ? *Definition->GetName() : TEXT("None"), std::sqrt(MissedDistanceSquared), *Missed->GetName(), MissedReason);
    }
    return Nearest;
}

static AFortPickup* TakeCombine(AFortPickup* Pickup, bool& bOutFound)
{
    bOutFound = false;
    const int32_t FoundIndex = PickupCombines.IndexOfByPredicate([Pickup](const FPickupCombine& Combine) { return Combine.Pickup.Get(true) == Pickup; });
    if (FoundIndex < 0)
    {
        return nullptr;
    }
    const FPickupCombine* Found = &PickupCombines[FoundIndex];
    bOutFound = true;
    AFortPickup* Target = Found->Target.Get();
    FTimerHandle TimerHandle = Found->TimerHandle;
    PickupCombines.RemoveAt(FoundIndex);
    // An early end clears the timer (InRate 0).
    UWorld* World = TimerHandle.IsValid() ? Pickup->GetWorld() : nullptr;
    if (World)
    {
        World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate(), 0.0f, false);
    }
    if (Target && HandleCombineTargetPickupAttemptedFunction)
    {
        FMulticastScriptDelegate& TargetPickupAttempted = Target->OnPickupAttempted;
        TargetPickupAttempted.RemoveDynamic(Pickup, HandleCombineTargetPickupAttemptedFunction->GetFName());
    }
    return Target;
}

void AFortPickup::ReachedCombineTarget()
{
#if WITH_SERVER_CODE
    bool bFound = false;
    AFortPickup* Target = TakeCombine(this, bFound);
    if (!bFound)
    {
        return;
    }
    FFortItemEntry& Entry = PrimaryPickupItemEntry;
    const UFortItemDefinition* Definition = Entry.ItemDefinition;
    const int32_t Count = Entry.Count;
    // A target picked up where its OnPickupAttempted couldn't send this one back, or one that is gone.
    if (!Target || Target->bPickedUp)
    {
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %d %s was flying into %s, which %s, so it goes back"), Count, Definition ? *Definition->GetName() : TEXT("None"),
            Target ? *Target->GetName() : TEXT("a pickup"), Target ? L"was picked up" : L"is gone");
        CancelCombine(this);
        return;
    }

    int32_t Moved = 0;
    if (Target->Role == ROLE_Authority && !static_cast<FFortPickupLocationData&>(Target->PickupLocationData).CombineTarget && IsSameStack(this, Target))
    {
        FFortItemEntry& TargetEntry = Target->PrimaryPickupItemEntry;
        Moved = FMath::Clamp(GetPickupMaxStackSize(TargetEntry) - static_cast<int32_t>(TargetEntry.Count), 0, Count);
        if (Moved > 0)
        {
            TargetEntry.Count = TargetEntry.Count + Moved;
            Target->ForceNetUpdate();
        }
    }
    if (Moved >= Count)
    {
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %d %s combined into %s (%d now)"), Count, Definition ? *Definition->GetName() : TEXT("None"), *Target->GetName(), static_cast<int32_t>(static_cast<FFortItemEntry&>(Target->PrimaryPickupItemEntry).Count));
        K2_DestroyActor();
        return;
    }

    Entry.Count = Count - Moved;
    UE_LOG(LogFortPickup, Log, TEXT("Pickup: %d of %d %s combined into %s, the rest goes back"), Moved, Count, Definition ? *Definition->GetName() : TEXT("None"), *Target->GetName());
    CancelCombine(this);
#endif
}

static void CancelCombine(AFortPickup* Pickup, const AFortPickup* Except)
{
    // Off the combines in flight, if it still is: its timer cleared, its target's OnPickupAttempted no longer bound.
    bool bFound = false;
    TakeCombine(Pickup, bFound);

    // With no target, OnRep_PickupLocationData takes the toss branch (AFortPickup::SetupForMovementCompToss, 4.5 0xDC75B0,
    // 5.0 0xF533F0). A toss still InProgress there is launched again, from where the pickup is, at a velocity solved from
    // LootInitialPosition to LootFinalPosition: a pickup that had followed its target to a player was thrown out from the
    // player (#344). A toss AtRest stops the movement and puts the pickup on FinalTossRestLocation, on the server and on
    // each client. Core's combine starts once the pickup lies still (its movement's OnProjectileStop), well before the 5s
    // after which its tick sets AtRest, so it was still InProgress. The pickup now goes back AtRest to where it lay when the
    // combine started (ConfigureDataForCombine's LootInitialPosition).
    FFortPickupLocationData& LocationData = Pickup->PickupLocationData;
    const FVector RestLocation = LocationData.LootInitialPosition;
    LocationData.CombineTarget = nullptr;
    const bool bReturnAtRest = FFortPickupLocationData::CanRestAt();
    if (bReturnAtRest)
    {
        LocationData.TossState = EFortPickupTossState::GetAtRest();
        LocationData.FinalTossRestLocation = RestLocation;
    }
    Pickup->OnRep_PickupLocationData();
    if (!bReturnAtRest)
    {
        Pickup->SetActorLocation(RestLocation, false, true);
    }
    Pickup->ForceNetUpdate();
    // At rest again where it lay: it may merge into another.
    PickupBeingTaken = Except;
    Pickup->ConfigureDataForCombine(0);
    PickupBeingTaken = nullptr;
}

void AFortPickup::HandleCombineTargetPickupAttempted(AFortPickup* AttemptedPickup)
{
#if WITH_SERVER_CODE
    // SetPickupTarget broadcasts it before it sets bPickedUp, so the target is left out of the pickup's next search.
    const AFortPickup* CombineTarget = static_cast<FFortPickupLocationData&>(PickupLocationData).CombineTarget;
    if (Role != ROLE_Authority || !AttemptedPickup || CombineTarget != AttemptedPickup)
    {
        if (AttemptedPickup && HandleCombineTargetPickupAttemptedFunction)
        {
            FMulticastScriptDelegate& TargetPickupAttempted = AttemptedPickup->OnPickupAttempted;
            TargetPickupAttempted.RemoveDynamic(this, HandleCombineTargetPickupAttemptedFunction->GetFName());
        }
        return;
    }
    const FFortItemEntry& Entry = PrimaryPickupItemEntry;
    const UFortItemDefinition* Definition = Entry.ItemDefinition;
    UE_LOG(LogFortPickup, Log, TEXT("Pickup: %d %s was flying into %s, which is being picked up, so it goes back"), static_cast<int32_t>(Entry.Count), Definition ? *Definition->GetName() : TEXT("None"),
        *AttemptedPickup->GetName());
    CancelCombine(this, AttemptedPickup);
#endif
}

static void WatchTossedPickups()
{
#if WITH_SERVER_CODE
    // The fallback where nothing tells Core a toss ended: before 4.0 the build has no OnServerStopCallback (4.0's
    // PostInitializeComponents binds it to the movement's OnProjectileStop on the server), and here Core couldn't add its
    // own (no UClass::FuncMap, logged at boot); from 4.0 the build's couldn't be taken over. Core's tossed pickups are
    // looked at each frame until their toss is over: the projectile stops simulating when it comes to rest
    // (StopSimulating clears its UpdatedComponent), or the pickup's tick sets AtRest 5s after it stopped moving (1.7.2
    // 0x684A70 -> 0x662120).
    bWatchTossedPickupsQueued = false;
    TArray<AFortPickup*> Landed;
    TossedPickups.RemoveAll([&Landed](const TWeakObjectPtr<AFortPickup>& Tossed)
    {
        AFortPickup* Pickup = Tossed.Get();
        if (Pickup && !Pickup->bPickedUp && !IsTossOver(Pickup))
        {
            return false;
        }
        if (Pickup)
        {
            Landed.Add(Pickup);
        }
        return true;
    });
    for (AFortPickup* Pickup : Landed)
    {
        Pickup->ConfigureDataForCombine(0);
    }
    if (TossedPickups.Num() > 0 && !bWatchTossedPickupsQueued)
    {
        bWatchTossedPickupsQueued = GameThread::Enqueue(&WatchTossedPickups);
    }
#endif
}

void AFortPickup::GivePickupToOwner(IFortInventoryOwnerInterface* InventoryOwner)
{
#if WITH_SERVER_CODE
    UObject* OwnerObject = InventoryOwner ? InventoryOwner->_getUObject() : nullptr;
    if (Role != ROLE_Authority || !OwnerObject)
    {
        return;
    }
    // The owner hears of the pickup before and after its items go to it: 8.50's player controller passes it on to the game
    // state's mutators (Endgame's captures a stone, AFortAthenaMutator_Ashton's override of
    // FortGameStateAthena_OnPickupPreGivenToPlayer, 0x10630C0). Found only on builds with the Endgame mutator.
    const bool bTellOwner = IFortInventoryOwnerInterface::HasOnPickupGiven() && Cast<AFortPlayerController>(OwnerObject);
    if (bTellOwner)
    {
        InventoryOwner->OnPickupPreGiven(this);
    }
    // A Battle Royale container's weapons come loaded (#85), and Core's ABuildingContainer::SpawnLoot loads them. Creative's
    // placed chests (ABuildingCustomizableSpawnContainer, 6.01 on) keep their own intact SpawnLoot override (8.51
    // 0x10FF350, 9.00 0x1188DB0): each of its SpawnItems becomes a new FFortItemEntry (8.51 0x144B200, LoadedAmmo 0) in a
    // pickup marked Container, so each weapon came out of the chest empty (#665). It is loaded when it is given, as
    // Battle Royale's are. 4.1's Other (15) has the Container bit too; Save the World's containers are left as they are.
    const uint32_t Container = HasPickupSourceTypeFlags() ? static_cast<uint32_t>(EFortPickupSourceTypeFlag::GetContainer()) : 0;
    const uint32_t SourceTypeFlags = Container ? GetPickupSourceTypeFlags() : 0;
    if ((SourceTypeFlags & Container) && SourceTypeFlags != static_cast<uint32_t>(EFortPickupSourceTypeFlag::GetOther()) && AFortGameModeAthena::GetCurrent(this))
    {
        for (FFortItemEntry* Entry : GetPickupEntries(this))
        {
            if (Entry->LoadedAmmo <= 0)
            {
                Entry->LoadFullClip();
            }
        }
    }
    if (AFortAIPawn* AIPawn = Cast<AFortAIPawn>(OwnerObject))
    {
        GivePickupToAI(this, AIPawn, InventoryOwner);
    }
    else if (AFortPlayerController* PlayerController = Cast<AFortPlayerController>(OwnerObject))
    {
        GivePickupToPlayer(PlayerController);
    }
    else if (AFortAthenaAIBotController* Bot = FCoreAthenaBotManager::HasNativePlayerBots() ? Cast<AFortAthenaAIBotController>(OwnerObject) : nullptr)
    {
        GivePickupToBot(this, Bot);
    }
    OnPickupGivenTo(InventoryOwner);
    if (bTellOwner)
    {
        InventoryOwner->OnPickupPostGiven(this);
    }
    BroadcastOnPickup(this);
#endif
}

void AFortPickup::GivePickupTo(IFortInventoryOwnerInterface* InventoryOwner, bool bDestroyPickup)
{
#if WITH_SERVER_CODE
    if (Role != ROLE_Authority || !InventoryOwner || !InventoryOwner->_getUObject())
    {
        return;
    }
    // Best guess for the share's place: its caller is stripped, and nothing left of the pickup's arrival (10.40 0x16F7D10)
    // or of this function asks for it. Here both riders of a B.R.U.T.E. get theirs as the pickup reaches it.
    AFortPawn* const PickupTarget = FFortPickupLocationData::HasPickupTarget() ? static_cast<AFortPawn*>(static_cast<FFortPickupLocationData&>(PickupLocationData).PickupTarget) : nullptr;
    AFortCharacterVehicle_Ostrich* const Vehicle = Cast<AFortCharacterVehicle_Ostrich>(PickupTarget);
    if (!Vehicle || !Vehicle->AttemptSharePickupWithAllSeats(this))
    {
        GivePickupToOwner(InventoryOwner);
    }

    // Each picked-up item flew in further round to the side than the last (#99). A pickup flying to a pawn adds an entry
    // to the pawn's PickupDirectionData when its path is built (0x681660 -> 0x779E30), at the last entry's angle plus 40,
    // and the entries are then spread evenly over plus and minus half their range, at most 90 (0x7AED90); the path comes
    // into the loot socket along the pawn's down vector rolled by its entry's angle (0x7CC3B0). The entry only goes when
    // the pickup is destroyed (AFortPickup's Destroyed, 0x6635A0 -> 0x6621E0 -> 0x7A7EC0), on the server and on each
    // client. Neither SetPickupTarget (0x67FDD0) nor the arrival (FinishedTargetSpline, 0x6685D0, which takes it off the
    // pawn's IncomingPickups and removes its effect before calling this) destroys it, and Core's give never did, so every
    // pickup stayed on the list and the next came in 20 degrees further round, up to 90. Pickups taken together still
    // fan out, as they do natively.
    if (bDestroyPickup)
    {
        K2_DestroyActor();
    }
#endif
}

int32_t AFortPickup::GiveIncomingPickups(AFortPawn* Pawn, AFortPlayerController* PlayerController)
{
    int32_t Given = 0;
#if WITH_SERVER_CODE
    const int32_t GiveIndex = Natives::AFortPickup_GivePickupToIndex;
    const ptrdiff_t InterfaceOffset = Natives::AFortPlayerController_InventoryOwnerInterface;
    if (!Pawn || !PlayerController || !AFortPawn::HasIncomingPickups() || GiveIndex < 0 || InterfaceOffset <= 0)
    {
        return 0;
    }
    IFortInventoryOwnerInterface* const InventoryOwner = reinterpret_cast<IFortInventoryOwnerInterface*>(reinterpret_cast<uint8_t*>(PlayerController) + InterfaceOffset);
    // A copy: what a give spawns or destroys can change the pawn's list.
    const TArray<AFortPickup*> Incoming = Pawn->IncomingPickups;
    for (AFortPickup* const Pickup : Incoming)
    {
        if (Pickup && !Pickup->IsPendingKill())
        {
            // The virtual, as the arrival calls it: a subclass may have its own (Creative's). It destroys the pickup, and
            // the arrival's timer with it.
            CallVirtual<void>(Pickup, GiveIndex, InventoryOwner, true);
            ++Given;
        }
    }
#endif
    return Given;
}

void AFortPickup::GivePickupToPlayer(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    TArray<FFortItemEntry*> Entries = GetPickupEntries(this);
    AFortPawn* Pawn = PlayerController->MyFortPawn;
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    int32_t SwappedSlot = -1;
    const UFortItemDefinition* DroppedDefinition = nullptr;
    // The item the client asked to give up for this pickup (ServerHandlePickupWithSwap), where the build keeps it.
    FGuid RequestedSwap = FFortPickupLocationData::HasPickupGuid() ? static_cast<FFortPickupLocationData&>(PickupLocationData).PickupGuid : FGuid();
    bool bHoldSwap = false;
    if (!AFortPlayerController::HasQuickBars())
    {
        // 7.40 (CL-5046157) gives every pickup its own PickupGuid: AFortPickup's constructor (0x1199BB0) calls
        // FGuid::NewGuid (0x19710D0) for it, and it keys the pawn's PickupDirectionData (0x1380A90). Only
        // ServerHandlePickupWithSwap puts an item's guid there, so a guid that names none of the player's items is the
        // pickup's own, and a plain interact took nothing in its place: a full backpack tossed every pickup back down (#548).
        AFortInventory* Inventory = PlayerController->WorldInventory;
        if (RequestedSwap.IsValid() && (!Inventory || !Inventory->FindWorldItem(RequestedSwap)))
        {
            RequestedSwap = FGuid();
        }
        // 8.50 sends the hold to swap as ServerHandlePickupWithRequestedSwap, naming the held item.
        bHoldSwap = AFortPlayerPawn::ConsumeRequestedSwap(this) && RequestedSwap.IsValid();
        // Without a named item, the one given up is the one in the player's hands, the pawn's current weapon's item (the
        // quickbars are the client's alone, so the server has no focused slot). A plain interact gives it up only when
        // the pickup has no room. 7.40's hold to swap (7.30 to 8.00 declare it): holding interact sends
        // ServerSetShouldSwapPickup(true) (8.00 CL-5203069 0xDDA9C0), and releasing it false (0xDC6690); its
        // _Implementation is intact (0xDC97D0: it sets AFortPlayerControllerAthena::bTryPickupSwap), but nothing in the
        // exe reads the flag: the server's pickup handling that did is stripped with ServerHandlePickup. Held, the item
        // goes even when the backpack has room.
        const AFortWeapon* HeldWeapon = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
        if (!RequestedSwap.IsValid() && HeldWeapon)
        {
            RequestedSwap = HeldWeapon->ItemEntryGuid;
            AFortPlayerControllerAthena* AthenaController = AFortPlayerControllerAthena::HasTryPickupSwap() ? Cast<AFortPlayerControllerAthena>(reinterpret_cast<UObject*>(PlayerController)) : nullptr;
            bHoldSwap = AthenaController && AthenaController->bTryPickupSwap;
        }
    }
    bool bRequestedSwapDone = false;
    UFortWorldItem* SwappedInItem = nullptr;
    // An item cache (4.0) isn't an item the player carries: the world manager keeps it for the end of the mission, when
    // EndPrimaryMission's EarnedItemCaches has the MCP give its card pack (AFortWorldManager::AddEarnedItemCache).
    UWorld* World = GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    AFortWorldManager* WorldManager = GameState && AFortWorldManager::HasEarnedItemCaches() ? static_cast<AFortWorldManager*>(GameState->WorldManager) : nullptr;
    // A pack (UFortBackpackItemDefinition: the mission reward gift UFortMissionLibrary::GiveMissionRewardsToPlayerAsPickups
    // fills) is only what its MultiItemPickupEntries come in: they are given, the pack is not an item the player keeps.
    // Core's guess, as Epic's give (AFortPickup::GivePickupTo, 21.40 0x14A29CA80) is cut from every build. The client lets
    // the owner take such a pack whatever their inventory holds (12.60 AFortPickup::CanInteract 0x7FF6179C7EC0: an owned
    // BackpackPickup is always interactable), so what doesn't fit goes back down below.
    const FFortItemEntry& PrimaryEntry = PrimaryPickupItemEntry;
    const bool bPack = MultiItemPickupEntries.Num() > 0 && Cast<UFortBackpackItemDefinition>(static_cast<UFortItemDefinition*>(PrimaryEntry.ItemDefinition));
    if (bPack)
    {
        const UFortItemDefinition* PackDefinition = PrimaryEntry.ItemDefinition;
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %s opens %s, its %d items are given"), *PlayerController->GetName(), *PackDefinition->GetName(), static_cast<int32_t>(MultiItemPickupEntries.Num()));
    }
    for (FFortItemEntry* Entry : Entries)
    {
        if (bPack && Entry == &PrimaryEntry)
        {
            continue;
        }
        if (UFortItemCacheItemDefinition* ItemCache = WorldManager ? Cast<UFortItemCacheItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr)
        {
            int32_t Earned = 0;
            while (Earned < Entry->Count && WorldManager->AddEarnedItemCache(PlayerController, ItemCache))
            {
                ++Earned;
            }
            if (Earned > 0)
            {
                UFortItemCollectedParams::SendItemCollected(PlayerController, ItemCache, Earned);
                continue;
            }
        }

        int32_t EntrySwappedSlot = -1;
        bool bEntrySwapped = false;
        int32_t SingletonSlot = -1;
        if (DropSingletonItemForSwap(PlayerController, *Entry, DroppedDefinition, SingletonSlot))
        {
            // The held one is gone; the pickup has room, so it is given into the slot the held one left.
            SwappedSlot = EntrySwappedSlot = SingletonSlot;
        }
        else if (DropItemOfSameActionForSwap(PlayerController, *Entry, DroppedDefinition))
        {
            bRequestedSwapDone = true;
        }
        else if (!AFortPlayerController::HasQuickBars())
        {
            // 7.40: the client's named item, once (DropRequestedItemForSwap).
            bEntrySwapped = !bRequestedSwapDone && DropRequestedItemForSwap(PlayerController, *Entry, RequestedSwap, DroppedDefinition, bHoldSwap);
            bRequestedSwapDone = bRequestedSwapDone || bEntrySwapped;
        }
        else if (SwappedSlot < 0)
        {
            SwappedSlot = EntrySwappedSlot = DropFocusedItemForSwap(PlayerController, *Entry, DroppedDefinition);
        }
        UFortWorldItem* GivenItem = nullptr;
        const int32_t Given = GiveItemEntry(PlayerController, *Entry, EntrySwappedSlot, &GivenItem);
        if (bEntrySwapped)
        {
            SwappedInItem = GivenItem;
        }
        if (Given > 0)
        {
            UFortItemCollectedParams::SendItemCollected(PlayerController, Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)), Given, CountsForCollectionQuest(*Entry));
        }
        // An empty item (CanBePickupWithCount) that found no slot goes back down like any other leftover.
        const UFortWorldItemDefinition* const EntryDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition));
        const bool bEmptyLeft = Entry->Count == 0 && !GivenItem && EntryDefinition && EntryDefinition->CanBePickupWithCount(0);
        if ((Given >= Entry->Count && !bEmptyLeft) || !Pawn)
        {
            continue;
        }

        TArray<uint8_t> EntryStorage;
        EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
        FFortItemEntry* Leftover = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
        EntryStruct->InitializeStruct(Leftover);
        EntryStruct->CopyScriptStruct(Leftover, Entry);
        Leftover->Count = Entry->Count - Given;
        // A leftover lands at the player's feet: said, so a pickup that "appears" at a player can be told apart (#344).
        const UFortItemDefinition* LeftoverDefinition = Entry->ItemDefinition;
        UE_LOG(LogFortPickup, Log, TEXT("Pickup: %d of %s's %d %s went into the inventory, the other %d go back down at the pawn"), Given, *PlayerController->GetName(), static_cast<int32_t>(Entry->Count),
            LeftoverDefinition ? *LeftoverDefinition->GetName() : TEXT("None"), static_cast<int32_t>(Leftover->Count));

        const FVector Location = Pawn->GetTransform().GetLocation();
        const bool bTracked = UFortPickupInstigatorRegistryComponent::GetTrackedIndex(*Leftover) != INDEX_NONE;
        if (AFortPickup* Pickup = bTracked ? PlayerController->SpawnDropPickup(*Leftover, &Location, nullptr) : CreatePickup(GetWorld(), *Leftover, &Location, nullptr, OptionalOwnerID != -1 ? PlayerController : nullptr))
        {
            Pickup->SetOptionalMissionGuid(OptionalMissionGuid);
            Pickup->TossPickup(Location, Pawn, 0);
        }
        EntryStruct->DestroyStruct(Leftover);
    }

    // 7.40: the client's own quickbar moves its focus off the dropped item's slot (to the next one) when the drop
    // replicates, and the new item lands in that emptied slot unfocused: the player held the next slot's item, where
    // Fortnite keeps the slot and puts the new item in the player's hands (#548). The server has the client equip it as
    // it does an item that bForceFocusWhenAdded (UFortWorldItemDefinition's item-added handling, 0x11E21E0:
    // ClientEquipItem(the item's guid, true)); the client keeps the guid until the inventory brings it the item.
    if (SwappedInItem && AFortPlayerController::FindStaticFunction_ClientEquipItem())
    {
        PlayerController->ClientEquipItem(static_cast<FFortItemEntry&>(SwappedInItem->ItemEntry).ItemGuid, true);
    }

    // The new weapon, in the emptied slot (PutInSwappedSlot), goes into the player's hands; the slot kept the focus. If
    // it went elsewhere, the focus moves on as the drop would have moved it.
    AFortQuickBars* Bars = PlayerController->QuickBars;
    if (SwappedSlot >= 0 && Bars)
    {
        const EFortQuickBars Primary = EFortQuickBars::GetPrimary();
        if (const TArray<FGuid>& SwappedItems = Bars->GetSlot(Primary, SwappedSlot).Items; SwappedItems.Num() > 0)
        {
            Bars->ServerActivateSlotInternal(Primary, SwappedSlot, 0.0f, false);
            // The client's own quickbar (3.5) leaves the emptied slot for the next one: the activation's execute can be
            // dropped there, and the server's quickbar can't keep the slot focused for it (#269).
            if (!Bars->IsReplicatedToOwner())
            {
                Bars->SetSwappedInItem(SwappedItems[0], DroppedDefinition);
            }
        }
        else
        {
            UE_LOG(LogFortPickup, Warning, TEXT("Battle Royale: %s's quickbar slot %d is empty after the swap"), *PlayerController->GetName(), SwappedSlot);
            Bars->ActivateReplacementSlot();
        }
        FQuickBar& PrimaryQuickBar = Bars->GetQuickBar(Primary);
        UE_LOG(LogFortPickup, Log, TEXT("Battle Royale: after %s's swap, quickbar slot %d is focused (previously %d)"), *PlayerController->GetName(), static_cast<int32_t>(PrimaryQuickBar.CurrentFocusedSlot), static_cast<int32_t>(PrimaryQuickBar.PreviousFocusedSlot));
    }
#endif
}

void AFortPickup::OnPickupGivenTo(IFortInventoryOwnerInterface* InventoryOwner)
{
#if WITH_SERVER_CODE
    const int32_t Index = Natives::AFortPickup_OnPickupGivenToIndex;
    const uintptr_t Override = Index >= 0 ? reinterpret_cast<uintptr_t>((*reinterpret_cast<void***>(this))[Index]) : 0;
    if (!Override || Finder::IsStubFunction(Override))
    {
        if (AFortGameModePickup_Wax* const Coins = Cast<AFortGameModePickup_Wax>(reinterpret_cast<UObject*>(this)))
        {
            Coins->OnPickupGivenTo(InventoryOwner);
        }
        return;
    }
    UObject* OwnerObject = InventoryOwner->_getUObject();
    UE_LOG(LogFortPickup, Log, TEXT("Pickup: %s went to %s, its class's OnPickupGivenTo (+0x%llX) is told"), *GetName(), OwnerObject ? *OwnerObject->GetName() : TEXT("None"),
        Override - Finder::ImageBase());
    CallVirtual<void>(this, Index, InventoryOwner);
#endif
}

static void BroadcastOnPickup(AFortPickup* Pickup)
{
#if WITH_SERVER_CODE
    if (!AFortPickup::HasOnPickup() || !FFortPickupLocationData::HasPickupTarget())
    {
        return;
    }
    const FMulticastScriptDelegate& Delegate = Pickup->OnPickup;
    static const UFunction* const Signature = AFortPickup::StaticClass()->FindDelegateSignature(L"OnPickup");
    if (!Delegate.IsBound() || !Signature)
    {
        return;
    }
    // FPickupOnPickup (7.20, as 21.40 has it): the pickup, the pawn, the item's UFortWorldItemDefinition and an FVector,
    // in that order. Another shape is left alone.
    const UProperty* Parameters[4] = {};
    int32_t Count = 0;
    for (const UProperty* Field = Signature->GetChildProperties(); Field; Field = Field->Next)
    {
        if (Count < 4)
        {
            Parameters[Count] = reinterpret_cast<const UProperty*>(Field);
        }
        ++Count;
    }
    const auto IsObject = [](const UProperty* Property) { return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UObjectProperty) && Property->ElementSize == sizeof(void*); };
    if (Count != 4 || !IsObject(Parameters[0]) || !IsObject(Parameters[1]) || !IsObject(Parameters[2]) || !Parameters[3]->GetClass()->HasAnyCastFlag(CASTCLASS_UStructProperty)
        || Parameters[3]->ElementSize != static_cast<int32_t>(sizeof(FVector)))
    {
        return;
    }
    const FFortPickupLocationData& LocationData = Pickup->PickupLocationData;
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Pickup->PrimaryPickupItemEntry).ItemDefinition));
    const FVector Location = LocationData.LootFinalPosition;
    TArray<uint64_t> Storage;
    Storage.AddZeroed(static_cast<int32_t>((FMath::Max<size_t>(Signature->ParmsSize, static_cast<size_t>(Signature->GetStructureSize())) + 7) / 8));
    uint8_t* Parms = reinterpret_cast<uint8_t*>(Storage.GetData());
    *reinterpret_cast<AFortPickup**>(Parms + Parameters[0]->GetOffset_ForInternal()) = Pickup;
    *reinterpret_cast<AFortPawn**>(Parms + Parameters[1]->GetOffset_ForInternal()) = static_cast<AFortPawn*>(LocationData.PickupTarget);
    *reinterpret_cast<UFortWorldItemDefinition**>(Parms + Parameters[2]->GetOffset_ForInternal()) = ItemDefinition;
    *reinterpret_cast<FVector*>(Parms + Parameters[3]->GetOffset_ForInternal()) = Location;
    Delegate.ProcessMulticastDelegate(Parms);
#endif
}

static void GivePickupToBot(AFortPickup* Pickup, AFortAthenaAIBotController* Bot)
{
#if WITH_SERVER_CODE
    // Epic's player bot (11.00+) keeps its items in its controller's Inventory (its IFortInventoryOwnerInterface's
    // GetWorldInventory, CL-9562734 0x109BA70) and picks its weapons from SlotItems. What doesn't fit, and a weapon its
    // slots have no room for and isn't better than theirs, lands at its feet.
    AFortInventory* const Inventory = Bot->Inventory;
    AFortPawn* const BotPawn = Cast<AFortPawn>(reinterpret_cast<UObject*>(static_cast<APawn*>(Bot->Pawn)));
    if (!Inventory || !BotPawn)
    {
        return;
    }
    const FVector Location = BotPawn->GetTransform().GetLocation();
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    UFortWeaponItemDefinition* NewWeapon = nullptr;
    UFortWorldItem* NewWeaponItem = nullptr;
    FString Described;
    for (FFortItemEntry* Entry : GetPickupEntries(Pickup))
    {
        TArray<UFortWorldItem*> NewItems;
        const int32_t Given = Inventory->AddWorldItemCopy(nullptr, *Entry, Entry->Count, -1, &NewItems);
        if (Given < Entry->Count)
        {
            EntryStruct->InitializeStruct(DropEntry);
            EntryStruct->CopyScriptStruct(DropEntry, Entry);
            DropEntry->Count = Entry->Count - Given;
            if (AFortPickup* Dropped = AFortPickup::CreatePickup(Pickup->GetWorld(), *DropEntry, &Location))
            {
                Dropped->TossPickup(Location, BotPawn, 0);
            }
            EntryStruct->DestroyStruct(DropEntry);
        }
        for (UFortWorldItem* Item : NewItems)
        {
            if (!Bot->SwapForBetterItem(Item) || AFortAthenaMutator_Daybreak::IsLevelExitVehiclePart(Entry->ItemDefinition))
            {
                continue;
            }
            UFortWeaponItemDefinition* Definition = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(Item->ItemEntry).ItemDefinition));
            if (!NewWeaponItem && Definition && Cast<UFortWeaponRangedItemDefinition>(reinterpret_cast<UObject*>(Definition)))
            {
                NewWeapon = Definition;
                NewWeaponItem = Item;
            }
        }
        const UFortItemDefinition* Definition = Entry->ItemDefinition;
        Described += FString::Printf(TEXT("%s%d %s"), Described.IsEmpty() ? TEXT("") : TEXT(", "), Given, Definition ? *reinterpret_cast<const UObject*>(Definition)->GetName() : TEXT("None"));
    }
    Bot->UpdateSlotItems();

    // A bot holding its pickaxe takes the first gun it picks up in hand. Best guess: the build's own pick from SlotItems
    // (CL-9562734 0x1093C90) runs from the evaluators' attack and loot steps, so until then it ran about with the pickaxe.
    AFortWeapon* const Held = BotPawn->CurrentWeapon;
    const bool bHoldsMelee = !Held || !Cast<UFortWeaponRangedItemDefinition>(reinterpret_cast<UObject*>(static_cast<UFortWeaponItemDefinition*>(Held->WeaponData)));
    // A hero's fists or claws stay in hand.
    const bool bHoldsPower = Held && Bot->IsPower(Inventory->FindWorldItem(Held->ItemEntryGuid));
    AFortWeapon* const Equipped = NewWeapon && bHoldsMelee && !bHoldsPower ? BotPawn->EquipWeaponDefinition(NewWeapon, static_cast<FFortItemEntry&>(NewWeaponItem->ItemEntry).ItemGuid) : nullptr;
    static int32_t Logged = 0;
    if (Logged < 8)
    {
        ++Logged;
        UE_LOG(LogFortPickup, Log, TEXT("Phoebe: %s picks up %s (%s)%s"), *Bot->GetName(), *Described, *Pickup->GetName(),
            Equipped ? *FString::Printf(TEXT(", and takes %s in hand"), *reinterpret_cast<UObject*>(NewWeapon)->GetName()) : TEXT(""));
    }
#endif
}

static void GivePickupToAI(AFortPickup* Pickup, AFortAIPawn* AIPawn, IFortInventoryOwnerInterface* InventoryOwner)
{
#if WITH_SERVER_CODE
    AFortInventory* Inventory = Natives::IFortInventoryOwnerInterface_GetWorldInventoryIndex >= 0 ? InventoryOwner->GetWorldInventory() : nullptr;
    if (!Inventory)
    {
        return;
    }

    AFortWeapon* OldWeapon = AIPawn->CurrentWeapon;
    const FVector Location = AIPawn->GetTransform().GetLocation();
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(static_cast<int32_t>(EntryStruct->GetStructureSize()));
    FFortItemEntry* DropEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    const auto TossEntry = [&](const FFortItemEntry& Entry, int32_t Count)
    {
        EntryStruct->InitializeStruct(DropEntry);
        EntryStruct->CopyScriptStruct(DropEntry, &Entry);
        DropEntry->Count = Count;
        if (AFortPickup* Dropped = AFortPickup::CreatePickup(Pickup->GetWorld(), *DropEntry, &Location))
        {
            Dropped->SetOptionalMissionGuid(Pickup->OptionalMissionGuid);
            Dropped->TossPickup(Location, AIPawn, 0);
        }
        EntryStruct->DestroyStruct(DropEntry);
    };

    UFortWeaponItemDefinition* WeaponDefinition = nullptr;
    UFortWorldItem* WeaponItem = nullptr;
    for (FFortItemEntry* Entry : GetPickupEntries(Pickup))
    {
        TArray<UFortWorldItem*> NewItems;
        const int32_t Given = Inventory->AddWorldItemCopy(nullptr, *Entry, Entry->Count, -1, &NewItems);
        if (Given < Entry->Count)
        {
            TossEntry(*Entry, Entry->Count - Given);
        }
        UFortWeaponItemDefinition* Definition = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition));
        if (!WeaponItem && Definition && NewItems.Num() > 0)
        {
            WeaponDefinition = Definition;
            WeaponItem = NewItems[0];
        }
    }
    // The Loot Shark swallows a weapon and keeps what it had (13.00's NPC_Pawn_SpicySake_Parent).
    if (!WeaponItem || !AIPawn->UsesDefenderInventoryManagement())
    {
        return;
    }

    const FGuid OldGuid = OldWeapon ? static_cast<FGuid>(OldWeapon->ItemEntryGuid) : FGuid();
    AFortWeapon* NewWeapon = AIPawn->EquipWeaponDefinition(WeaponDefinition, static_cast<FFortItemEntry&>(WeaponItem->ItemEntry).ItemGuid);
    if (!NewWeapon || !OldWeapon || NewWeapon == OldWeapon)
    {
        return;
    }
    AIPawn->RemoveAbilityWeapon(OldWeapon);

    UFortWorldItem* OldItem = OldGuid.IsValid() ? Inventory->FindWorldItem(OldGuid) : nullptr;
    if (!OldItem || OldItem == WeaponItem)
    {
        return;
    }

    FFortItemEntry& OldEntry = OldItem->ItemEntry;
    TossEntry(OldEntry, OldEntry.Count);
    Inventory->RemoveWorldItem(OldItem);
#endif
}

static UCapsuleComponent* GetDefaultCollisionCapsule()
{
    AActor* const Default = static_cast<AActor*>(AFortPickup::StaticClass()->GetDefaultObject());
    return Default ? Cast<UCapsuleComponent>(Default->GetRootComponent()) : nullptr;
}

// The pickup class's default object's root capsule (CollisionCylinder). AFortPickup::CreateFromData (12.30
// 0xFFFF800920528E20) raises a pickup spawned with a SpawnOwner whose point is between the owner's root and that height
// above it to just over it, reading the same default object (12.30 Creative containers' SpawnLoot, 0xFFFF8009200EE570,
// spawns at the container's pivot with itself as SpawnOwner). The size isn't the same in every build: radius 30 and
// half height 80 on 1.7.2 (0x65BA90) and 1.8 (0x677F80), half height 60 on 12.30 (0xFFFF80092051E8F0;
// AFortPickupAthena's constructor keeps it).
float AFortPickup::GetCollisionHalfHeight()
{
    constexpr float FallbackHalfHeight = 80.0f;
    static float HalfHeight = 0.0f;
    if (HalfHeight <= 0.0f)
    {
        UCapsuleComponent* const Capsule = GetDefaultCollisionCapsule();
        HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : 0.0f;
        if (HalfHeight <= 0.0f)
        {
            return FallbackHalfHeight;
        }
    }
    return HalfHeight;
}

// The same default capsule's radius: 30 in AFortPickup's constructor on 1.7.2 (0x65BA90) and 12.30 (0xFFFF80092051E8F0).
float AFortPickup::GetCollisionRadius()
{
    constexpr float FallbackRadius = 30.0f;
    static float Radius = 0.0f;
    if (Radius <= 0.0f)
    {
        UCapsuleComponent* const Capsule = GetDefaultCollisionCapsule();
        Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : 0.0f;
        if (Radius <= 0.0f)
        {
            return FallbackRadius;
        }
    }
    return Radius;
}

float AFortPickup::GetFlyTime() const
{
    // Builds without the two members (7.40 and older at least) keep the 1.5 s Core gave a missing curve.
    const bool bHasDefaultFlyTime = Member_bForceDefaultFlyTime.IsAvailable() && Member_DefaultFlyTime.IsAvailable();
    UFortGameData* GameData = bHasDefaultFlyTime && bForceDefaultFlyTime ? nullptr : UFortAssetManager::Get().GetGameData();
    UCurveVector* SplineCurve = GameData ? GameData->GetPickupSplineCurve() : nullptr;
    if (!SplineCurve)
    {
        return bHasDefaultFlyTime ? DefaultFlyTime : 1.5f;
    }
    float MinTime = 0.0f;
    float MaxTime = 0.0f;
    SplineCurve->GetTimeRange(MinTime, MaxTime);
    const float RandomMax = GameData->PickupSplineRandomMax;
    return (MaxTime - MinTime) * ((FMath::FRand() * (RandomMax - 1.0f)) + 1.0f);
}

ptrdiff_t AFortPickup::PrimaryPickupItemEntryOffset()
{
    return Member_PrimaryPickupItemEntry.GetOffsetChecked();
}

ptrdiff_t AFortPickup::PickedUpOffset()
{
    return Member_bPickedUp.GetOffsetChecked();
}

DEFINE_FUNCTION(AFortPickup::execOnServerStopCallback)
{
    // The hit, the signature's one parameter, by reference: read where ProcessEvent put it (GetDelegateParameter).
    // Neither the build's part nor Core's reads it.
    alignas(16) static const uint8_t NoHit[HitResultStorageSize] = {};
    const void* Hit = GetDelegateParameter(P_STACK, OnServerStopCallbackFunction, 0);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPickup*>(Context)->OnServerStopCallback(*static_cast<const FHitResult*>(Hit ? Hit : NoHit));
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPickup::execOnServerBounceCallback)
{
    // FOnProjectileBounceDelegate's hit and impact velocity, both by reference.
    alignas(16) static const uint8_t NoHit[HitResultStorageSize] = {};
    static const FVector NoVelocity(0.0f, 0.0f, 0.0f);
    const void* Hit = GetDelegateParameter(P_STACK, OnServerBounceCallbackFunction, 0);
    const void* ImpactVelocity = GetDelegateParameter(P_STACK, OnServerBounceCallbackFunction, 1);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPickup*>(Context)->OnServerBounceCallback(*static_cast<const FHitResult*>(Hit ? Hit : NoHit), ImpactVelocity ? *static_cast<const FVector*>(ImpactVelocity) : NoVelocity);
    P_NATIVE_END;
}

DEFINE_FUNCTION(AFortPickup::execHandleCombineTargetPickupAttempted)
{
    // OnPickupAttempted's first parameter, the pickup a pawn is picking up; the pawn (and the item and where it goes,
    // where the build passes them) aren't read.
    P_GET_OBJECT(AFortPickup, Z_Param_Pickup);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortPickup*>(Context)->HandleCombineTargetPickupAttempted(Z_Param_Pickup);
    P_NATIVE_END;
}

void AFortPickup::HookNatives()
{
#if WITH_SERVER_CODE
    UClass* PickupClass = StaticClass();
    const UClass* MovementClass = UProjectileMovementComponent::StaticClass();
    if (!PickupClass || !MovementClass)
    {
        return;
    }

    // A toss's end on the server. From 4.0 the pickup's PostInitializeComponents (4.1 0xD70660, 4.5 0xDAB1E0, 5.40
    // 0xF903B0) binds OnServerStopCallback to its movement's OnProjectileStop where it has authority
    // (AddDynamic(this, &AFortPickup::OnServerStopCallback)), and StopSimulating's broadcast reaches it through the
    // UFunction's exec (5.40 0x14BB4F0), which calls the virtual (5.40 slot 0xC6). Core's exec takes the UFunction's place
    // and calls Core's OnServerStopCallback, which runs the build's virtual first.
    if (UFunction* StopFunction = FindStaticFunction_OnServerStopCallback())
    {
        const int32_t Index = Finder::ImplementationIndex(StopFunction);
        if (Index >= 0 && (Natives::FFrame_Locals >= 0 || Finder::ResolveScriptFrame()))
        {
            OnServerStopCallbackIndex = Index;
            OnServerStopCallbackFunction = StopFunction;
            StopFunction->SetNativeFunc(&execOnServerStopCallback);
            UE_LOG(LogFortPickup, Log, TEXT("Pickup: OnServerStopCallback (slot 0x%X) runs Core's server part after the build's"), Index);
        }
        else
        {
            UE_LOG(LogFortPickup, Error, TEXT("Finder: AFortPickup::OnServerStopCallback's slot not found (exec 0x%llX)"), reinterpret_cast<uintptr_t>(StopFunction->GetNativeFunc()) - Finder::ImageBase());
        }
    }
    // Before 4.0 nothing binds the movement's OnProjectileStop: Core adds OnServerStopCallback, 4.0's name, with the
    // delegate's signature, and binds it to its own tosses (BindServerMovementCallbacks).
    else if (const UFunction* StopSignature = MovementClass->FindDelegateSignature(L"OnProjectileStop"))
    {
        OnServerStopCallbackFunction = PickupClass->AddNativeFunction(L"OnServerStopCallback", &execOnServerStopCallback, StopSignature);
        bBindServerStopCallback = OnServerStopCallbackFunction != nullptr;
    }
    if (!OnServerStopCallbackFunction)
    {
        UE_LOG(LogFortPickup, Warning, TEXT("Pickup: no OnServerStopCallback hears a toss end, so Core's tossed pickups are watched each frame to combine"));
    }

    // 4.5 on: ServerImpactSoundFlash, rung from the movement's bounces (OnServerBounceCallback).
    if (Member_ServerImpactSoundFlash.IsAvailable() && Member_LastLandedSoundPlayTime.IsAvailable())
    {
        if (const UFunction* BounceSignature = MovementClass->FindDelegateSignature(L"OnProjectileBounce"))
        {
            // 13.30 (CL-13884634) has an OnServerBounceCallback (slot 0xD3, 0x259E5D0), bound by PostInitializeComponents
            // (0x258E6F0). It only slows a pickup whose hit started in penetration and doesn't touch the flash, so it stays
            // as it is and Core's is a second binding of the delegate, under a name of its own.
            const wchar_t* const Name = FindStaticFunction_OnServerBounceCallback() ? L"OnServerBounceImpactSound" : L"OnServerBounceCallback";
            OnServerBounceCallbackFunction = PickupClass->AddNativeFunction(Name, &execOnServerBounceCallback, BounceSignature);
        }
        if (!OnServerBounceCallbackFunction)
        {
            UE_LOG(LogFortPickup, Warning, TEXT("Pickup: OnServerBounceCallback can't be added, so clients that don't simulate a pickup hear no landing"));
        }
    }

    // A combine target being picked up sends what flies into it back at once (HandleCombineTargetPickupAttempted). Without
    // OnPickupAttempted it goes back when its fly time is up (ReachedCombineTarget).
    if (const UFunction* AttemptedSignature = PickupClass->FindDelegateSignature(L"OnPickupAttempted"))
    {
        HandleCombineTargetPickupAttemptedFunction = PickupClass->AddNativeFunction(L"HandleCombineTargetPickupAttempted", &execHandleCombineTargetPickupAttempted, AttemptedSignature);
    }
#endif
}

void AFortPickup::HookVTables()
{
    if (Natives::AFortPickup_GivePickupToIndex < 0 && !Finder::ResolvePickupGiveLive())
    {
        return;
    }

    if (FFortItemEntry::HasItemVariant())
    {
        Finder::ResolvePickupCombineLive(PrimaryPickupItemEntryOffset());
    }

    const int32_t GiveIndex = Natives::AFortPickup_GivePickupToIndex;
    TSet<uintptr_t> Overrides;
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable)
        {
            continue;
        }
        if (VTable[GiveIndex] == Natives::AFortPickup_GivePickupToStripped)
        {
            Hooks::SwapVTable(L"AFortPickup::GivePickupTo", VTable, GiveIndex, reinterpret_cast<void*>(&GivePickupToHK));
            continue;
        }
        // A subclass's own override keeps its part and ends in Super::GivePickupTo, the stripped body that only destroys
        // the pickup (#686: 9.00's AFortPickupCreative, which Creative's Item Spawner spawns, gave nothing and never
        // broadcast OnPickup, which the spawner's Minigame_Spawner_Component binds to spawn the next one). That call goes
        // to Core's GivePickupTo instead.
        const uintptr_t Override = reinterpret_cast<uintptr_t>(VTable[GiveIndex]);
        if (Overrides.Contains(Override))
        {
            continue;
        }
        Overrides.Add(Override);
        if (uint8_t* SuperCall = reinterpret_cast<uint8_t*>(Finder::PickupGiveSuperCall(Override)))
        {
            UE_LOG(LogFortPickup, Log, TEXT("Finder: %s's AFortPickup::GivePickupTo override (0x%llX) calls the stripped Super::GivePickupTo at 0x%llX"), *Class->GetName(),
                Override - Finder::ImageBase(), reinterpret_cast<uintptr_t>(SuperCall) - Finder::ImageBase());
            Hooks::RedirectCall(L"AFortPickup::GivePickupTo (Super call)", SuperCall, reinterpret_cast<void*>(&GivePickupToHK));
        }
    }
}

void AFortPickup::HookGivePickupToOwner()
{
    const int32_t Index = Natives::AFortPickup_GivePickupToIndex - 1;
    void** const PickupVTable = *reinterpret_cast<void***>(StaticClass()->GetDefaultObject(false));
    void* const Stripped = PickupVTable[Index];
    if (!Finder::IsStubFunction(reinterpret_cast<uintptr_t>(Stripped)))
    {
        return;
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UObject* const ClassDefault = It->IsChildOf(StaticClass()) ? It->GetDefaultObject(false) : nullptr;
        void** const VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stripped)
        {
            Hooks::SwapVTable(L"AFortPickup::GivePickupToOwner", VTable, Index, reinterpret_cast<void*>(&GivePickupToOwnerHK));
        }
    }
}

void AFortPickup::GivePickupToOwnerHK(AFortPickup* This, IFortInventoryOwnerInterface* InventoryOwner)
{
    This->GivePickupToOwner(InventoryOwner);
}

void AFortPickup::GivePickupToHK(AFortPickup* This, IFortInventoryOwnerInterface* InventoryOwner, bool bDestroyPickup)
{
    // r8 is only an argument where the build's give takes it (9.10+); before that it holds whatever the caller left there.
    This->GivePickupTo(InventoryOwner, Natives::AFortPickup_GivePickupToTakesDestroyPickup ? bDestroyPickup : true);
}
