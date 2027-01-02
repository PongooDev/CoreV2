#include "pch.h"
#include "Items/FortInventory.h"
#include "Abilities/FortAbilitySet.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Packed.h"
#include "Player/FortControllerComponent_InventoryService.h"
#include "Player/FortControllerComponent_RechargeWeapons.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);

FFortItemEntry* FFortItemList::FindReplicatedEntry(const FGuid& ItemGuid)
{
    TStructArray<FFortItemEntry>& Entries = ReplicatedEntries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (Entries[Index].ItemGuid == ItemGuid)
        {
            return &Entries[Index];
        }
    }
    return nullptr;
}

void AFortInventory::HandleInventoryLocalUpdate()
{
    Reflection::FParams Params(StaticFunction_HandleInventoryLocalUpdate());
    Params.Call(this);
#if WITH_SERVER_CODE
    // From 15.00 a dead player's pawn is only let go once their world inventory has no update left: AFortPawn::OnDeathServer
    // (0x2AE35D0) calls 0x2ACD750, which tries again every tick while bRequiresLocalUpdate is set (up to 14.60 it detached
    // the pawn at once, 0x2AD18C5). Epic's code that clears it is stripped: in the client only 0x2820F10 does, for an AI
    // pawn's inventory. Best guess: it was cleared by the server's caller of this update, whose place Core's changes take.
    // Left set, the pawn stayed possessed until it was destroyed (#1244).
    if (Packed::Changelist() >= 14835335 && Member_bRequiresLocalUpdate.IsAvailable() && Role == ROLE_Authority)
    {
        bRequiresLocalUpdate = false;
    }
    // 15.00+: the bars. Best guess: the item manager's count change (the component's HandleOnItemCountChanged), whose server part is
    // stripped.
    if (UFortControllerComponent_InventoryService* const InventoryService = UFortControllerComponent_InventoryService::GetInventoryServiceComponent(Cast<AFortPlayerController>(GetOwner())))
    {
        InventoryService->OnInventoryUpdated();
    }
#endif
}

bool AFortInventory::HasPendingLocalUpdate(const AFortInventory* Inventory)
{
    return Inventory && Packed::Changelist() >= 14835335 && Member_bRequiresLocalUpdate.IsAvailable() && Inventory->bRequiresLocalUpdate;
}

void AFortInventory::ClearShuttingDown()
{
    if (Member_bIsShuttingDown.IsAvailable())
    {
        bIsShuttingDown = false;
    }
}

int32_t AFortInventory::GetItemQuantity(const UFortItemDefinition* ItemDefinition)
{
    int32_t Quantity = 0;
    for (UFortWorldItem* Item : static_cast<FFortItemList&>(Inventory).ItemInstances)
    {
        const FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == ItemDefinition)
        {
            Quantity += static_cast<int32_t>(Entry->Count);
        }
    }
    return Quantity;
}

UFortWorldItem* AFortInventory::FindWorldItem(const FGuid& ItemGuid)
{
    FFortItemList& ItemList = Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* WorldItem = Instances[Index];
        if (!WorldItem)
        {
            continue;
        }

        FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
        if (ItemEntry.ItemGuid == ItemGuid)
        {
            return WorldItem;
        }
    }
    return nullptr;
}

void AFortInventory::AddWorldItem(UFortWorldItem* WorldItem)
{
#if WITH_SERVER_CODE
    if (!WorldItem)
    {
        return;
    }

    WorldItem->OwnerInventory = this;
    WorldItem->bIsTemporaryItem = false;
    WorldItem->bNeedsPersistentUpdate = true;

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    ItemEntry.ParentInventory = FWeakObjectPtr(this);

    if (!Natives::AFortInventory_InitializeExistingItem && !Finder::ResolveInventoryLive())
    {
        return;
    }
    // 1.11: InitializeExistingItem only adds an item the inventory doesn't have while bAllowMcpItemCreation is set
    // (0x6BA3D4). It is set when the inventory is made (0x69DD76) and UFortMcpProfileWorld::BindToPlayerController
    // clears it once the profile has loaded (0x760B8A), so in Save the World every item the server made after the
    // player joined was dropped: the harvesting tool, the hero's abilities, the homebase gadgets and new pickups never
    // reached the inventory or the quickbar (#177). The server's own callers are stripped; the item is created with it
    // set, and the inventory goes back to how it was.
    uint8_t* const AllowMcpItemCreation = Natives::AFortInventory_bAllowMcpItemCreation >= 0 ? reinterpret_cast<uint8_t*>(this) + Natives::AFortInventory_bAllowMcpItemCreation : nullptr;
    const uint8_t bAllowMcpItemCreation = AllowMcpItemCreation ? *AllowMcpItemCreation : 1;
    if (AllowMcpItemCreation)
    {
        *AllowMcpItemCreation = 1;
    }
    UFortWorldItem* const OuterItemBeingAdded = ItemBeingAdded;
    ItemBeingAdded = WorldItem;
    Natives::AFortInventory_InitializeExistingItem(this, WorldItem);
    if (AllowMcpItemCreation)
    {
        *AllowMcpItemCreation = bAllowMcpItemCreation;
    }
    HandleInventoryLocalUpdate();
    ItemBeingAdded = OuterItemBeingAdded;
    // Best guess: the component's OnItemInstanceAdded, which the update has just called, turned its tick on here (13.00
    // 0x2120CA0 restores the item's start time on the authority and only tells the client).
    if (UFortControllerComponent_RechargeWeapons* const RechargeWeapons = UFortControllerComponent_RechargeWeapons::Get(Cast<AFortPlayerController>(GetOwner())))
    {
        RechargeWeapons->ResumeRecharge(ItemEntry.ItemGuid);
    }
#endif
}

void AFortInventory::UpdateWorldItemCount(UFortWorldItem* WorldItem, int32_t NewCount, bool bResetRegenCooldown)
{
#if WITH_SERVER_CODE
    if (!WorldItem)
    {
        return;
    }

    WorldItem->SetNumInStack(NewCount, bResetRegenCooldown);
    HandleInventoryLocalUpdate();
#endif
}

void AFortInventory::UpdateWorldItemLoadedAmmo(UFortWorldItem* WorldItem, int32_t NewLoadedAmmo)
{
#if WITH_SERVER_CODE
    if (!WorldItem)
    {
        return;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    ItemEntry.LoadedAmmo = NewLoadedAmmo;
    WorldItem->bNeedsPersistentUpdate = true;

    FFortItemList& ItemList = Inventory;
    if (FFortItemEntry* ReplicatedEntry = ItemList.FindReplicatedEntry(ItemEntry.ItemGuid))
    {
        ReplicatedEntry->LoadedAmmo = NewLoadedAmmo;
        ItemList.MarkItemDirty(*ReplicatedEntry);
    }
    HandleInventoryLocalUpdate();
    // A weapon that recharges its clip (16.30) tells its component of the shot from its own code (B_Prj_Hook_Athena calls
    // OnWeaponConsumedAmmo), and that leaves the tick off.
    if (UFortControllerComponent_RechargeWeapons* const RechargeWeapons = UFortControllerComponent_RechargeWeapons::Get(Cast<AFortPlayerController>(GetOwner())))
    {
        RechargeWeapons->ResumeRecharge(ItemEntry.ItemGuid);
    }
#endif
}

void AFortInventory::UpdateWorldItemPhantomReserveAmmo(UFortWorldItem* WorldItem, int32_t InCount)
{
#if WITH_SERVER_CODE
    if (!WorldItem)
    {
        return;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    ItemEntry.PhantomReserveAmmo = InCount;
    WorldItem->bNeedsPersistentUpdate = true;

    FFortItemList& ItemList = Inventory;
    if (FFortItemEntry* ReplicatedEntry = ItemList.FindReplicatedEntry(ItemEntry.ItemGuid))
    {
        ReplicatedEntry->PhantomReserveAmmo = InCount;
        ItemList.MarkItemDirty(*ReplicatedEntry);
    }
    HandleInventoryLocalUpdate();
#endif
}

void AFortInventory::UpdateWorldItemDurability(UFortWorldItem* WorldItem, float NewDurability)
{
#if WITH_SERVER_CODE
    if (!WorldItem)
    {
        return;
    }

    WorldItem->SetDurability(NewDurability);
    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    FFortItemList& ItemList = Inventory;
    FFortItemEntry* const ReplicatedEntry = ItemList.FindReplicatedEntry(ItemEntry.ItemGuid);
    if (ReplicatedEntry && ReplicatedEntry != &ItemEntry && ReplicatedEntry->Durability != NewDurability)
    {
        ReplicatedEntry->Durability = NewDurability;
        ItemList.MarkItemDirty(*ReplicatedEntry);
    }
#endif
}

bool AFortInventory::InitializeLoadedDurability(UFortWorldItem* WorldItem)
{
#if WITH_SERVER_CODE
    // UFortWorldItem::PopulateFromMcpItem (10.40 0x173A4C0) reads the entry from the profile item's attributes and leaves
    // what they don't name at the entry's default (Durability 1.0, 10.40 0x16EE450), so a weapon saved while nothing wore
    // would break within its first shots. The build's own CreateItem (10.40 0x1726830) fills in the maximum the same way
    // when DurabilityInitialized isn't set, but the save drops that state (0x1725D60), so here the value decides: an item
    // worn down to 0 was removed, and AFortPlayerController::ModDurability never leaves one at the default.
    UFortWorldItemDefinition* const ItemDefinition = WorldItem && WorldItem->HasDurability() ? Cast<UFortWorldItemDefinition>(WorldItem->GetItemDefinitionBP()) : nullptr;
    UFortWorldItem* const WorldItemDefault = static_cast<UFortWorldItem*>(UFortWorldItem::StaticClass()->GetDefaultObject(false));
    if (!ItemDefinition || !WorldItemDefault)
    {
        return false;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    FFortItemEntry& DefaultEntry = WorldItemDefault->ItemEntry;
    const float Durability = ItemEntry.Durability;
    if (ItemEntry.GetIntValue(EFortItemEntryState::GetDurabilityInitialized()) != 0)
    {
        return false;
    }
    if (Durability > 0.0f && Durability != DefaultEntry.Durability)
    {
        // Its own: marked, so a copy keeps the wear (AddWorldItemCopy, once it is dropped and picked up again).
        WorldItem->SetDurability(Durability);
        return false;
    }
    const float MaxDurability = ItemDefinition->GetMaxDurability(WorldItem->GetLevel());
    if (MaxDurability <= 0.0f)
    {
        return false;
    }
    UpdateWorldItemDurability(WorldItem, MaxDurability);
    return true;
#else
    return false;
#endif
}

// An item flagged bForceIntoOverflow and bForceStayInOverflow lies past the backpack from the start and stays there: a gadget
// its giver uses, not an item the player picks (the Booster Jets that come with 14.10's Repulsor Gauntlets, AGID_HighTower_
// Tomato_Repulsors_Jump). Without it the jets took one of the player's five slots. No client code reads the two flags (14.10:
// no reader of the bits at 0x341/0x342), so what Epic's server did with them is a best guess from their names. The first
// flag alone (the Marvel mode's powers) stays as it is, past a full backpack only.
// Only from 14.10, the first build with such gadgets, known by UFortAbilitySet's AdditionalItemsToAdd (new there, it names
// them). On 13.x and 14.00 the one size-limited item with both flags is the Endgame mode's AGID_AshtonPack_Milo, not tested.
static bool ForcesStayInOverflow(const UFortWorldItemDefinition* ItemDefinition)
{
    static const bool bHasJumpGadgets = UFortAbilitySet::StaticClass() && UFortAbilitySet::StaticClass()->FindPropertyByName(FName(L"AdditionalItemsToAdd", FNAME_Find));
    return bHasJumpGadgets && ItemDefinition && UFortWorldItemDefinition::HasForceStayInOverflow() && ItemDefinition->bForceIntoOverflow && ItemDefinition->bForceStayInOverflow;
}

static UFortWorldItem* FindOverflowItem(const TArray<UFortWorldItem*>& Items)
{
    UFortWorldItem* const* const Found = Items.FindByPredicate([](UFortWorldItem* Item)
    {
        FFortItemEntry* const Entry = Item ? &static_cast<FFortItemEntry&>(Item->ItemEntry) : nullptr;
        return Entry && Entry->inventory_overflow_date && !ForcesStayInOverflow(Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)));
    });
    return Found ? *Found : nullptr;
}

void AFortInventory::RemoveWorldItem(UFortWorldItem* WorldItem)
{
#if WITH_SERVER_CODE
    if (!WorldItem)
    {
        return;
    }

    FFortItemList& ItemList = Inventory;
    const FGuid ItemGuid = static_cast<FFortItemEntry&>(WorldItem->ItemEntry).ItemGuid;
    TStructArray<FFortItemEntry>& Entries = ItemList.ReplicatedEntries;
    for (int32_t Index = 0; Index < Entries.Num(); ++Index)
    {
        if (Entries[Index].ItemGuid == ItemGuid)
        {
            Entries.RemoveAt(Index);
            break;
        }
    }

    ItemList.MarkArrayDirty();
    HandleInventoryLocalUpdate();

    // Best guess at Epic's site: the removal that makes the room. On the next tick, as what the item was given up for (a
    // swap's pickup, a craft's result) comes first in the same one.
    const AFortPlayerController* const Player = Cast<AFortPlayerController>(GetOwner());
    if (Player && static_cast<AFortInventory*>(Player->WorldInventory) == this && FindOverflowItem(ItemList.ItemInstances))
    {
        const FWeakObjectPtr WeakInventory(this);
        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakInventory]()
        {
            if (AFortInventory* const PlayerInventory = static_cast<AFortInventory*>(WeakInventory.Get()))
            {
                PlayerInventory->SettleBackpackOverflow();
            }
        }));
    }
#endif
}

void AFortInventory::SettleBackpackOverflow()
{
#if WITH_SERVER_CODE
    AFortPlayerController* const Player = Cast<AFortPlayerController>(GetOwner());
    FFortItemList& ItemList = Inventory;
    while (Player && !IsBackpackFull())
    {
        // Out of the overflow the item counts towards the backpack again (UFortWorldItem::IsConsumingBackpackSpace, 21.40
        // 0x14A30D260) and has a quickbar slot (12.21's AFortQuickBars::AddItemInternal 0x1EF6860 hides one in it).
        UFortWorldItem* const Item = FindOverflowItem(ItemList.ItemInstances);
        if (!Item || !Item->SetInInventoryOverflow(false))
        {
            break;
        }
        const FFortItemEntry& Entry = Item->ItemEntry;
        const UFortItemDefinition* const ItemDefinition = Entry.ItemDefinition;
        UE_LOG(LogFort, Log, TEXT("SettleBackpackOverflow: %s's %s has room in the backpack now"), *Player->GetName(), *GetNameSafe(ItemDefinition));
        Player->TryAddToQuickBar(Item);
    }
#endif
}

void AFortInventory::RemoveWorldItemCount(UFortWorldItem* WorldItem, int32_t Count)
{
#if WITH_SERVER_CODE
    if (!WorldItem || Count <= 0)
    {
        return;
    }

    FFortItemEntry& ItemEntry = WorldItem->ItemEntry;
    if (Count >= ItemEntry.Count)
    {
        RemoveWorldItem(WorldItem);
    }
    else
    {
        UpdateWorldItemCount(WorldItem, ItemEntry.Count - Count);
    }
#endif
}

int32_t AFortInventory::AddWorldItemCopy(AFortPlayerController* Owner, const FFortItemEntry& Source, int32_t Count, int32_t MaxNewItems, TArray<UFortWorldItem*>* OutNewItems)
{
#if WITH_SERVER_CODE
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Source.ItemDefinition));
    if (!ItemDefinition || Count <= 0)
    {
        return 0;
    }

    const bool bBackpack = Owner && static_cast<AFortInventory*>(Owner->WorldInventory) == this;
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    TArray<uint8_t> EntryStorage;
    EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
    FFortItemEntry* ItemEntry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
    EntryStruct->InitializeStruct(ItemEntry);
    EntryStruct->CopyScriptStruct(ItemEntry, &Source);
    ItemEntry->Count = Count;
    if (bBackpack)
    {
        ItemEntry->Count = Count - GetOverflowAmount(*ItemEntry, true);
    }

    const int32_t Added = AddItemStacks(*ItemEntry, ItemEntry->Count, MaxNewItems, bBackpack, false,
        [this](UFortWorldItem* Existing, int32_t StackAdded)
        {
            UpdateWorldItemCount(Existing, static_cast<FFortItemEntry&>(Existing->ItemEntry).Count + StackAdded);
        },
        [&](int32_t StackCount, bool) -> UFortWorldItem*
        {
            UFortWorldItem* WorldItem = Cast<UFortWorldItem>(ItemDefinition->CreateTemporaryItemInstanceBP(StackCount, Source.Level));
            if (!WorldItem)
            {
                return nullptr;
            }

            FFortItemEntry& NewEntry = WorldItem->ItemEntry;
            if (Source.GetIntValue(EFortItemEntryState::GetDurabilityInitialized()) != 0)
            {
                WorldItem->SetDurability(Source.Durability);
            }
            NewEntry.LoadedAmmo = Source.LoadedAmmo;
            if (FFortItemEntry::HasPhantomReserveAmmo())
            {
                NewEntry.PhantomReserveAmmo = Source.PhantomReserveAmmo;
            }
            NewEntry.CopyAlterationsFrom(Source);
            // A gadget's charges: ApplyGadgetItemAttributeSet sets them back from the entry as the item is added, so they go in first.
            const EFortItemEntryState AttributesSet = EFortItemEntryState::GetGenericAttributeValueSet();
            if (FFortItemEntry::HasGenericAttributeValues() && AttributesSet != Reflection::InvalidEnumValue && Source.GetIntValue(AttributesSet) != 0)
            {
                NewEntry.GenericAttributeValues = Source.GenericAttributeValues;
                NewEntry.SetStateValue(AttributesSet, 1);
            }
            if (FFortItemEntry::HasItemVariant())
            {
                NewEntry.ItemVariantDataMappingIndex = Source.ItemVariantDataMappingIndex;
                NewEntry.PickupVariantIndex = Source.PickupVariantIndex;
            }
            if (Owner)
            {
                WorldItem->SetOwningControllerForTemporaryItem(Owner);
            }
            AddWorldItem(WorldItem);
            if (OutNewItems)
            {
                OutNewItems->Add(WorldItem);
            }
            return WorldItem;
        });
    EntryStruct->DestroyStruct(ItemEntry);
    return Added;
#else
    return 0;
#endif
}

int32_t AFortInventory::GetMaxStackSize(const UFortItemDefinition* ItemDefinition)
{
    if (!ItemDefinition)
    {
        return 1;
    }
    if (!Natives::AFortInventory_GetMaxStackSize && !Finder::ResolveBackpackLive(AFortPickup::PrimaryPickupItemEntryOffset(), UFortWorldItem::ItemEntryOffset()))
    {
        return FMath::Max(ItemDefinition->GetMaxStackSize(), 1);
    }
    if (Natives::AFortInventory_bControllerLimits)
    {
        // 1.8: GetMaxStackSize(AFortPlayerController*, const UFortItemDefinition*), given the owner the game's own wrappers pass.
        using FGetMaxStackSize = int32_t (*)(AFortPlayerController*, const UFortItemDefinition*);
        return FMath::Max(reinterpret_cast<FGetMaxStackSize>(Natives::AFortInventory_GetMaxStackSize)(Cast<AFortPlayerController>(GetOwner()), ItemDefinition), 1);
    }
    return FMath::Max(Natives::AFortInventory_GetMaxStackSize(this, ItemDefinition), 1);
}

int32_t AFortInventory::GetOverflowAmount(const FFortItemEntry& ItemEntry, bool bForce)
{
#if WITH_SERVER_CODE
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    const int32_t Count = ItemEntry.Count;
    if (!ItemDefinition || Count <= 0 || (!bForce && ItemDefinition->bInventorySizeLimited))
    {
        return 0;
    }
    if (!Natives::AFortInventory_GetOverflowAmount && !Finder::ResolveBackpackLive(AFortPickup::PrimaryPickupItemEntryOffset(), UFortWorldItem::ItemEntryOffset()))
    {
        return 0;
    }

    return FMath::Clamp(Natives::AFortInventory_GetOverflowAmount(this, ItemEntry), 0, Count);
#else
    return 0;
#endif
}

bool AFortInventory::IsBackpackFull()
{
    return GetBackpackSpace() <= 0;
}

int32_t AFortInventory::GetBackpackSpace()
{
    if (Natives::AFortInventory_InventoryInterfaceOffset < 0 && !Finder::ResolveBackpackLive(AFortPickup::PrimaryPickupItemEntryOffset(), UFortWorldItem::ItemEntryOffset()))
    {
        return MaxWorldItemStacks;
    }

    using FGetItems = int32_t (*)(void* This);
    void* Interface = reinterpret_cast<uint8_t*>(this) + Natives::AFortInventory_InventoryInterfaceOffset;
    void* const* VTable = *reinterpret_cast<void* const* const*>(Interface);
    const int32_t NumItems = reinterpret_cast<FGetItems>(VTable[Natives::IFortInventoryInterface_GetNumItemsIndex])(Interface);
    return reinterpret_cast<FGetItems>(VTable[Natives::IFortInventoryInterface_GetMaxItemsIndex])(Interface) - NumItems;
}

bool AFortInventory::CanStackWith(UFortWorldItem* Item, const FFortItemEntry& ItemEntry, float MaxDurability)
{
    if (Natives::AFortInventory_CanStackWith)
    {
        // 1.8: CanStackWith(UFortWorldItem*, const FFortItemEntry&, float MaxDurability), no inventory argument.
        return Natives::AFortInventory_bControllerLimits
            ? reinterpret_cast<bool (*)(UFortWorldItem*, const FFortItemEntry&, float)>(Natives::AFortInventory_CanStackWith)(Item, ItemEntry, MaxDurability)
            : Natives::AFortInventory_CanStackWith(this, Item, ItemEntry, MaxDurability);
    }
    // 4.5's CanStackWith (0xD7A520), which 5.0 inlines into its stack limit (CL-4204761 0xF142B0): the same item as the
    // stack's, a stack that isn't regenerating, and for an item with durability, a stack at the full durability.
    // Without the build's pieces (the overflow checks weren't found, 5.40 #386) the same item is the same definition at
    // the same level, and the regen cooldown can't be read: an item still stacks instead of never going in.
    const FFortItemEntry& StackEntry = static_cast<FFortItemEntry&>(Item->ItemEntry);
    const bool bPieces = Natives::FFortItemEntry_IsSameItem && Natives::UFortWorldItem_BaseRegenCooldown >= 0;
    const bool bSameItem = bPieces ? Natives::FFortItemEntry_IsSameItem(ItemEntry, StackEntry)
        : static_cast<UFortItemDefinition*>(StackEntry.ItemDefinition) == static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition) && StackEntry.Level == ItemEntry.Level;
    const float BaseRegenCooldown = bPieces ? *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Item) + Natives::UFortWorldItem_BaseRegenCooldown) : 0.0f;
    const UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    const bool bHasDurability = ItemDefinition && ItemDefinition->ItemHasDurability();
    return bSameItem && !(BaseRegenCooldown > 0.0f) && (!bHasDurability || MaxDurability == StackEntry.Durability);
}

int32_t AFortInventory::AddItemStacks(const FFortItemEntry& ItemEntry, int32_t Count, int32_t MaxNewItems, bool bBackpack, bool bKeepOverflow,
    TFunctionRef<void(UFortWorldItem* Item, int32_t Added)> TopUp, TFunctionRef<UFortWorldItem*(int32_t StackCount, bool bOverflow)> NewStack)
{
#if WITH_SERVER_CODE
    UFortWorldItemDefinition* ItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(ItemEntry.ItemDefinition));
    if (!ItemDefinition || Count <= 0)
    {
        return 0;
    }
    // The overflow checks are found on the first add. A build whose checks aren't found still gets its items (5.40's
    // starting items, pickaxe and pickups went nowhere, #386): CanStackWith and GetMaxStackSize fall back to the item
    // definition's own rules, GetOverflowAmount and IsBackpackFull to no backpack limit.
    if (!Natives::AFortInventory_CanStackWith)
    {
        Finder::ResolveBackpackLive(AFortPickup::PrimaryPickupItemEntryOffset(), UFortWorldItem::ItemEntryOffset());
    }

    const int32_t MaxStackSize = GetMaxStackSize(ItemDefinition);
    const float MaxDurability = ItemDefinition->GetMaxDurability(ItemEntry.Level);
    int32_t Remaining = Count;
    bool bHasStack = false;
    const auto CanStack = [&](UFortWorldItem* Existing)
    {
        return CanStackWith(Existing, ItemEntry, MaxDurability);
    };

    FFortItemList& ItemList = Inventory;
    TArray<UFortWorldItem*>& Instances = ItemList.ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        UFortWorldItem* Existing = Instances[Index];
        FFortItemEntry* ExistingEntry = Existing ? &static_cast<FFortItemEntry&>(Existing->ItemEntry) : nullptr;
        if (!ExistingEntry || static_cast<UFortItemDefinition*>(ExistingEntry->ItemDefinition) != ItemDefinition || !CanStack(Existing))
        {
            continue;
        }

        bHasStack = true;
        if (Remaining > 0 && ExistingEntry->Count < MaxStackSize)
        {
            const int32_t Added = FMath::Min(Remaining, MaxStackSize - ExistingEntry->Count);
            TopUp(Existing, Added);
            Remaining -= Added;
        }
    }

    const bool bLimited = bBackpack && ItemDefinition->bInventorySizeLimited;
    const bool bForceOverflow = bLimited && ForcesStayInOverflow(ItemDefinition);
    const bool bAllowMultipleStacks = ItemDefinition->bAllowMultipleStacks;
    for (int32_t NewItems = 0; Remaining > 0 && (MaxNewItems < 0 || NewItems < MaxNewItems) && Instances.Num() < MaxWorldItemStacks && (bAllowMultipleStacks || !bHasStack); ++NewItems)
    {
        const bool bOverflow = bForceOverflow || (bLimited && IsBackpackFull());
        if (bOverflow && !bForceOverflow && !bKeepOverflow)
        {
            break;
        }

        const int32_t StackCount = FMath::Min(Remaining, MaxStackSize);
        if (!NewStack(StackCount, bOverflow))
        {
            break;
        }
        bHasStack = true;
        Remaining -= StackCount;
    }
    return Count - Remaining;
#else
    return 0;
#endif
}
