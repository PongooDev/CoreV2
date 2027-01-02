#include "pch.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Finder.h"
#include "GameplayEffect.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortInventoryOwnerInterface.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Natives.h"
#include "ReflectionParams.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortLoot, Log, All);

UFortItem* UFortItemDefinition::CreateTemporaryItemInstanceBP(int32_t Count, int32_t Level) const
{
    Reflection::FParams Params(StaticFunction_CreateTemporaryItemInstanceBP());
    Params.Set(L"Count", Count);
    Params.Set(L"Level", Level);
    return Params.Call(const_cast<UFortItemDefinition*>(this)) ? Params.Take<UFortItem*>(L"ReturnValue") : nullptr;
}

FString UFortItemDefinition::GetPersistentName() const
{
    Reflection::FParams Params(StaticFunction_GetPersistentName(), true);
    return Params.Call(const_cast<UFortItemDefinition*>(this)) ? Params.Take<FString>(L"ReturnValue") : FString();
}

uint8_t UFortItemDefinition::GetRarity() const
{
    // 8.40 (CL-6005771) dropped Quality and bCalculateRarityFromQualityAndTier: Rarity is the item's rarity.
    if (!Member_bCalculateRarityFromQualityAndTier.IsAvailable() || !Member_Quality.IsAvailable() || !bCalculateRarityFromQualityAndTier)
    {
        return Rarity;
    }
    int32_t CalculatedRarity = Quality;
    const int32_t ItemTier = Tier;
    if (ItemTier)
    {
        CalculatedRarity += (ItemTier - 1) / 2;
    }
    return static_cast<uint8_t>(CalculatedRarity <= 9 ? CalculatedRarity : 9);
}

void FFortItemEntry::Construct(FFortItemEntry* This, const UFortItemDefinition* InItemDefinition, int32_t InCount, int32_t InLevel)
{
    if (!Natives::FFortItemEntry_FFortItemEntry && !Finder::ResolvePickupLive())
    {
        StaticStruct()->InitializeStruct(This);
        return;
    }
    Natives::FFortItemEntry_FFortItemEntry(This, InItemDefinition, InCount, InLevel, nullptr);
}

ptrdiff_t FFortItemEntry::DurabilityOffset()
{
    return Member_Durability.GetOffsetChecked();
}

int32_t FFortItemEntry::GetIntValue(EFortItemEntryState StateType) const
{
    int32_t IntValue = 0;
    return FindIntValue(StateType, IntValue) ? IntValue : 0;
}

bool FFortItemEntry::FindIntValue(EFortItemEntryState StateType, int32_t& OutIntValue) const
{
    const TStructArray<FFortItemEntryStateValue>& Values = StateValues;
    for (int32_t Index = 0; Index < Values.Num(); ++Index)
    {
        if (Values[Index].StateType == StateType)
        {
            OutIntValue = Values[Index].IntValue;
            return true;
        }
    }
    return false;
}

void FFortItemEntry::SetStateValue(EFortItemEntryState StateType, int32_t IntValue)
{
    if (StateType == Reflection::InvalidEnumValue || (!Natives::FFortItemEntry_SetStateValue && !Finder::ResolveItemEntryStateLive()))
    {
        return;
    }
    Natives::FFortItemEntry_SetStateValue(this, StateType, IntValue);
}

bool FFortItemEntry::RemoveStateValue(EFortItemEntryState StateType)
{
    if (!Natives::FFortItemEntry_MarkDirty && !Finder::ResolveItemEntryStateLive())
    {
        return false;
    }

    TStructArray<FFortItemEntryStateValue>& Values = StateValues;
    for (int32_t Index = 0; Index < Values.Num(); ++Index)
    {
        if (Values[Index].StateType == StateType)
        {
            Values.RemoveAt(Index);
            Natives::FFortItemEntry_MarkDirty(this);
            return true;
        }
    }
    return false;
}

bool FFortItemEntry::ShouldShowItemToast() const
{
    return GetIntValue(EFortItemEntryState::GetShouldShowItemToast()) != 0;
}

void FFortItemEntry::SetNewItemCount(int32_t NewItemCount, bool bShouldShowItemToast)
{
#if WITH_SERVER_CODE
    SetStateValue(EFortItemEntryState::GetNewItemCount(), NewItemCount);
    if (bShouldShowItemToast)
    {
        SetStateValue(EFortItemEntryState::GetShouldShowItemToast(), 1);
    }
#endif
}

void FFortItemEntry::AddNewItemCount(int32_t Count, bool bShouldShowItemToast)
{
    SetNewItemCount(GetIntValue(EFortItemEntryState::GetNewItemCount()) + Count, bShouldShowItemToast);
}

bool FFortItemEntry::LoadFullClip()
{
    // Every entry starts with an empty magazine (the 1.7.2 constructor, 0x65C010, zeroes LoadedAmmo) and a weapon loads
    // its magazine only from its item's LoadedAmmo (0x90B510, through the item's getter 0x66F050). Nothing native fills
    // it for loot any more, so a Battle Royale weapon came out of a chest empty (#85). Weapons that are their own ammo
    // (Athena_Grenade) fire from their stack instead.
    //
    // 6.21's Balloons (Athena_Balloons) are a ranged weapon definition with ItemType Consumable, and their charges are a
    // magazine too: GA_Athena_Balloons costs 1 from AmmoMagazine, its AmmoData is a separate, invisible
    // UFortAmmoItemDefinition (AthenaAmmoDataBalloons) and it has no reload ability, so the clip of its
    // WeaponStatHandle row is all it gets. The weapon takes that from the item on the server (6.21 0x13FC350: Role ==
    // ROLE_Authority, AmmoCount +0x9F0 = the world item's GetLoadedAmmo, slot 0x338), with no item-type check, so a
    // looted stack with LoadedAmmo 0 had no balloons (#431). A consumable is loaded only when its AmmoData is such a
    // separate ammo item; consumables that are their own ammo (bandages, shields) and every other type are unchanged.
    //
    // 16.30's Unstable Bow is a UFortWorldMultiItemDefinition: the magazine is that of the weapon it is (all four bows: 1).
    UFortItemDefinition* LoadedDefinition = ItemDefinition;
    if (const UFortWorldMultiItemDefinition* const MultiItem = Cast<UFortWorldMultiItemDefinition>(LoadedDefinition))
    {
        LoadedDefinition = MultiItem->GetDefaultActiveItemDefinition();
    }
    UFortWeaponItemDefinition* WeaponDefinition = Cast<UFortWeaponItemDefinition>(LoadedDefinition);
    if (!WeaponDefinition)
    {
        return false;
    }
    const EFortItemType ItemType = static_cast<EFortItemType>(WeaponDefinition->ItemType);
    const EFortItemType Consumable = EFortItemType::GetConsumable();
    const bool bRanged = ItemType == EFortItemType::GetWeaponRanged();
    if (!bRanged && (Consumable == Reflection::InvalidEnumValue || ItemType != Consumable))
    {
        return false;
    }
    const TAssetPtr<UFortWorldItemDefinition>& Ammo = WeaponDefinition->AmmoData;
    UFortWorldItemDefinition* AmmoDefinition = Ammo.LoadSynchronous();
    if (!bRanged && !Cast<UFortAmmoItemDefinition>(AmmoDefinition))
    {
        return false;
    }
    const int32_t ClipSize = AmmoDefinition != WeaponDefinition ? WeaponDefinition->GetClipSize() : 0;
    // 13.20's Flare Gun has a magazine of 1 (13.00's: 6) and fires the rest from its own reserve; nothing sells or drops its
    // ammo. AFortWeapon takes the count from the item when it is equipped (13.20 CL-13777676 0x2B78CF0). What set it first
    // isn't in any build: best guess, with the magazine.
    const int32_t Reserve = HasPhantomReserveAmmo() ? WeaponDefinition->GetInitialPhantomReserveAmmo() : 0;
    const bool bReserveFilled = Reserve > 0 && PhantomReserveAmmo != Reserve;
    if (bReserveFilled)
    {
        PhantomReserveAmmo = Reserve;
        bIsDirty = true;
    }
    if (ClipSize <= 0 || LoadedAmmo == ClipSize)
    {
        return bReserveFilled;
    }
    LoadedAmmo = ClipSize;
    bIsDirty = true;
    if (!bRanged)
    {
        static TArray<const UFortWeaponItemDefinition*> Logged;
        if (!Logged.Contains(WeaponDefinition))
        {
            Logged.Add(WeaponDefinition);
            UE_LOG(LogFortLoot, Log, TEXT("%s (consumable) loads its magazine: %d of %s"), *WeaponDefinition->GetName(), ClipSize, *AmmoDefinition->GetName());
        }
    }
    return true;
}

// Whether a reflected TArray member of FFortItemEntry has elements of property class Kind.
static bool IsArrayOf(const wchar_t* Name, EClassCastFlags Kind)
{
    UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();
    const UProperty* Property = EntryStruct ? EntryStruct->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    const UProperty* Inner = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UArrayProperty) ? static_cast<const UProperty*>(static_cast<const UArrayProperty*>(Property)->Inner) : nullptr;
    return Inner && Inner->GetClass()->HasAnyCastFlag(Kind);
}

bool FFortItemEntry::HasAlterations()
{
    static const bool bHasAlterations = IsArrayOf(L"AlterationDefinitions", CASTCLASS_UStrProperty) && IsArrayOf(L"AlterationInstances", CASTCLASS_UObjectPropertyBase);
    return bHasAlterations;
}

bool FFortItemEntry::SetAlterations(const TArray<FString>& TemplateIds, const TArray<UObject*>& Definitions)
{
    if (!HasAlterations())
    {
        return false;
    }
    AlterationDefinitions = TemplateIds;
    AlterationInstances = Definitions;
    bIsDirty = true;
    return true;
}

void FFortItemEntry::CopyAlterationsFrom(const FFortItemEntry& Source)
{
    if (HasAlterations() && this != &Source)
    {
        SetAlterations(Source.AlterationDefinitions, Source.AlterationInstances);
    }
}

TArray<UObject*> UFortItem::GetActiveAlterations(int32_t PretendLevel) const
{
    UFunction* Function = FindStaticFunction_GetActiveAlterations();
    if (!Function)
    {
        return {};
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"PretendLevel", PretendLevel);
    return Params.Call(const_cast<UFortItem*>(this)) ? Params.Take<TArray<UObject*>>(L"ReturnValue") : TArray<UObject*>();
}

UFortWorldItemDefinition* UFortWorldMultiItemDefinition::GetDefaultActiveItemDefinition() const
{
    if (!Member_ValidItemsToBecome.IsAvailable())
    {
        return nullptr;
    }
    const TArray<TAssetPtr<UFortWorldItemDefinition>>& Items = ValidItemsToBecome;
    return Items.Num() > 0 ? Items[0].LoadSynchronous() : nullptr;
}

const FFortBaseWeaponStats* UFortWeaponItemDefinition::GetBaseWeaponStats() const
{
    const FDataTableRowHandle& StatHandle = WeaponStatHandle;
    UDataTable* StatTable = StatHandle.DataTable;
    return StatTable ? StatTable->FindRow<FFortBaseWeaponStats>(StatHandle.RowName, L"UFortWeaponItemDefinition::GetBaseWeaponStats", false) : nullptr;
}

int32_t UFortWeaponItemDefinition::GetClipSize() const
{
    const FFortBaseWeaponStats* Stats = GetBaseWeaponStats();
    return Stats ? static_cast<int32_t>(Stats->ClipSize) : 0;
}

int32_t UFortWeaponItemDefinition::GetInitialPhantomReserveAmmo() const
{
    const FFortBaseWeaponStats* Stats = UsesPhantomReserveAmmo() && FFortBaseWeaponStats::HasInitialClips() ? GetBaseWeaponStats() : nullptr;
    return Stats ? FMath::Max(static_cast<int32_t>(Stats->InitialClips) - 1, 0) * static_cast<int32_t>(Stats->ClipSize) : 0;
}

UClass* UFortWeaponRangedItemDefinition::GetProjectileTemplate() const
{
    UFunction* Function = FindStaticFunction_GetProjectileTemplate();
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function, true);
    return Params.Call(const_cast<UFortWeaponRangedItemDefinition*>(this)) ? Params.Take<UClass*>(L"ReturnValue") : nullptr;
}

bool UFortWorldItemDefinition::ServerExecute(const UFortItem* Item, AFortPlayerController* Controller)
{
    if (Natives::UFortWorldItemDefinition_ServerExecuteIndex < 0 && !Finder::ResolveWorldItemDefinitionLive())
    {
        return false;
    }

    using FServerExecute = bool (*)(UFortWorldItemDefinition* This, const UFortItem* Item, AFortPlayerController* Controller);
    return reinterpret_cast<FServerExecute>((*reinterpret_cast<void* const* const*>(this))[Natives::UFortWorldItemDefinition_ServerExecuteIndex])(this, Item, Controller);
}

int32_t UFortItemDefinition::GetMaxStackSize() const
{
    if (Member_MaxStackSize.IsAvailable())
    {
        return MaxStackSize;
    }
    static Reflection::FMemberInfo ScalableMaxStackSize{ &UFortItemDefinition::StaticReflectionOwner, TEXT("MaxStackSize"), 0, Reflection::EMemberKind::Struct, &FScalableFloat::StaticReflectionOwner };
    if (!ScalableMaxStackSize.IsAvailable())
    {
        return 1;
    }
    const auto* Bytes = reinterpret_cast<const uint8_t*>(this);
    return static_cast<int32_t>(reinterpret_cast<const FScalableFloat*>(Bytes + ScalableMaxStackSize.GetOffsetChecked())->GetValueAtLevel(0.0f));
}

ptrdiff_t UFortAmmoItemDefinition::RegenCooldownOffset()
{
    // 6.30 (CL-4573096) makes RegenCooldown an FScalableFloat, whose Value comes first: the offset is the same field.
    static Reflection::FMemberInfo ScalableRegenCooldown{ &UFortAmmoItemDefinition::StaticReflectionOwner, TEXT("RegenCooldown"), 0, Reflection::EMemberKind::Struct, &FScalableFloat::StaticReflectionOwner };
    return Member_RegenCooldown.IsAvailable() || !ScalableRegenCooldown.IsAvailable() ? Member_RegenCooldown.GetOffsetChecked() : ScalableRegenCooldown.GetOffsetChecked();
}

float UFortAmmoItemDefinition::GetRegenCooldown() const
{
    // 6.30's float RegenCooldown is gone (a 6.30 Battle Royale server died on "Member FortAmmoItemDefinition::RegenCooldown
    // is not available" as a player's ammo ran out: CoreV2 #455), so its FScalableFloat is read at level 0.
    if (Member_RegenCooldown.IsAvailable())
    {
        return RegenCooldown;
    }
    const auto* Bytes = reinterpret_cast<const uint8_t*>(this);
    return reinterpret_cast<const FScalableFloat*>(Bytes + RegenCooldownOffset())->GetValueAtLevel(0.0f);
}

bool UFortAmmoItemDefinition::IsConsumed() const
{
    if (Member_bIsConsumed.IsAvailable())
    {
        return bIsConsumed;
    }
    // 13.00 (CL-13649278) makes bIsConsumed an FScalableFloat, which the weapon's test reads with FScalableFloat::AsBool at
    // level 0 (13.40 CL-14113327 0x2C77B00, 0x98DE70). Read as a missing bool, AmmoInfinite counted as consumed and a given
    // weapon that runs on it (13.40's gas pump handle, WID_Petrol_Pump) came with an empty magazine.
    static Reflection::FMemberInfo ScalableIsConsumed{ &UFortAmmoItemDefinition::StaticReflectionOwner, TEXT("bIsConsumed"), 0, Reflection::EMemberKind::Struct, &FScalableFloat::StaticReflectionOwner };
    if (!ScalableIsConsumed.IsAvailable())
    {
        return true;
    }
    const auto* Bytes = reinterpret_cast<const uint8_t*>(this);
    return reinterpret_cast<const FScalableFloat*>(Bytes + ScalableIsConsumed.GetOffsetChecked())->GetValueAtLevel(0.0f) > 0.0f;
}

UFortItemDefinition* UFortItem::GetItemDefinitionBP() const
{
    Reflection::FParams Params(StaticFunction_GetItemDefinitionBP());
    return Params.Call(const_cast<UFortItem*>(this)) ? Params.Take<UFortItemDefinition*>(L"ReturnValue") : nullptr;
}

int32_t UFortItem::GetLevel() const
{
    Reflection::FParams Params(StaticFunction_GetLevel());
    return Params.Call(const_cast<UFortItem*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
}

AFortPlayerController* UFortItem::GetOwningController() const
{
    UFunction* const Function = FindStaticFunction_GetOwningController();
    if (!Function)
    {
        return nullptr;
    }
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<UFortItem*>(this)) ? Params.Take<AFortPlayerController*>(L"ReturnValue") : nullptr;
}

bool UFortAccountItem::IsFavorite() const
{
    UFunction* const Function = FindStaticFunction_IsFavorite();
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function);
    return Params.Call(const_cast<UFortAccountItem*>(this)) && Params.Take<bool>(L"ReturnValue");
}

EFortInventoryFilter UFortItem::GetFilterCategory() const
{
    Reflection::FParams Params(StaticFunction_GetFilterCategory());
    return Params.Call(const_cast<UFortItem*>(this)) ? Params.Take<EFortInventoryFilter>(L"ReturnValue") : EFortInventoryFilter{};
}

bool UFortItem::HasDurability() const
{
    Reflection::FParams Params(StaticFunction_HasDurability());
    return Params.Call(const_cast<UFortItem*>(this)) && Params.Take<bool>(L"ReturnValue");
}

float UFortItem::GetNormalizedDurability() const
{
    Reflection::FParams Params(StaticFunction_GetNormalizedDurability());
    return Params.Call(const_cast<UFortItem*>(this)) ? Params.Take<float>(L"ReturnValue") : 1.0f;
}

float UFortWorldItemDefinition::GetMaxDurability(int32_t ItemLevel) const
{
    Reflection::FParams Params(StaticFunction_GetMaxDurability());
    Params.Set(L"ItemLevel", ItemLevel);
    return Params.Call(const_cast<UFortWorldItemDefinition*>(this)) ? Params.Take<float>(L"ReturnValue") : 1.0f;
}

void UFortWorldItemDefinition::GetDisassemblyResults(TStructArray<FFortItemEntry>& OutResults, float NormalizedDurability) const
{
    if (!Natives::UFortWorldItemDefinition_GetDisassemblyResults)
    {
        return;
    }
    if (Natives::bGetDisassemblyResultsTakesDurabilityThird)
    {
        using FGetDisassemblyResults = FScriptArray* (*)(const UFortWorldItemDefinition* This, FScriptArray* OutResults, float NormalizedDurability);
        reinterpret_cast<FGetDisassemblyResults>(Natives::UFortWorldItemDefinition_GetDisassemblyResults)(this, &OutResults, NormalizedDurability);
        return;
    }
    Natives::UFortWorldItemDefinition_GetDisassemblyResults(this, &OutResults, 0, NormalizedDurability, true);
}

void UFortNeverPersistItemDefinition::OnItemCountAdded(IFortInventoryOwnerInterface* InventoryOwner, int32_t Count, bool bUnused)
{
    OnItemCountAddedOG(this, InventoryOwner, Count, bUnused);
    AccumulateOnPlayerState(InventoryOwner, Count);
}

void UFortNeverPersistItemDefinition::OnItemCountRemoved(IFortInventoryOwnerInterface* InventoryOwner, int32_t Count)
{
    OnItemCountRemovedOG(this, InventoryOwner, Count);
    AccumulateOnPlayerState(InventoryOwner, -Count);
}

void UFortNeverPersistItemDefinition::AccumulateOnPlayerState(IFortInventoryOwnerInterface* InventoryOwner, int32_t Delta)
{
#if WITH_SERVER_CODE
    if (!bAccumulateOnPlayerState || !InventoryOwner)
    {
        return;
    }

    AFortPlayerController* PlayerController = Cast<AFortPlayerController>(InventoryOwner->_getUObject());
    AFortPlayerStateZone* PlayerState = PlayerController && PlayerController->Role == ROLE_Authority ? Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerController->PlayerState))) : nullptr;
    if (PlayerState)
    {
        PlayerState->AddAccumulatedItem(this, Delta);
    }
#endif
}

void UFortNeverPersistItemDefinition::HookVTables()
{
    UObject* NeverPersistDefault = StaticClass() ? StaticClass()->GetDefaultObject(false) : nullptr;
    void** NeverPersistVTable = NeverPersistDefault ? *reinterpret_cast<void***>(NeverPersistDefault) : nullptr;
    if (!NeverPersistVTable || !Finder::ResolveNeverPersistItemDefinitionLive())
    {
        return;
    }

    const int32_t AddedIndex = Natives::UFortNeverPersistItemDefinition_OnItemCountAddedIndex;
    const int32_t RemovedIndex = Natives::UFortNeverPersistItemDefinition_OnItemCountRemovedIndex;
    void* const Added = NeverPersistVTable[AddedIndex];
    void* const Removed = NeverPersistVTable[RemovedIndex];
    OnItemCountAddedOG = reinterpret_cast<decltype(OnItemCountAddedOG)>(Added);
    OnItemCountRemovedOG = reinterpret_cast<decltype(OnItemCountRemovedOG)>(Removed);
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[AddedIndex] == Added && VTable[RemovedIndex] == Removed)
        {
            Hooks::SwapVTable(L"UFortNeverPersistItemDefinition::OnItemCountAdded", VTable, AddedIndex, reinterpret_cast<void*>(&OnItemCountAddedHK));
            Hooks::SwapVTable(L"UFortNeverPersistItemDefinition::OnItemCountRemoved", VTable, RemovedIndex, reinterpret_cast<void*>(&OnItemCountRemovedHK));
        }
    }
}

void UFortNeverPersistItemDefinition::OnItemCountAddedHK(UFortNeverPersistItemDefinition* This, IFortInventoryOwnerInterface* InventoryOwner, int32_t Count, bool bUnused)
{
    This->OnItemCountAdded(InventoryOwner, Count, bUnused);
}

void UFortNeverPersistItemDefinition::OnItemCountRemovedHK(UFortNeverPersistItemDefinition* This, IFortInventoryOwnerInterface* InventoryOwner, int32_t Count)
{
    This->OnItemCountRemoved(InventoryOwner, Count);
}

void UFortWorldItem::SetOwningControllerForTemporaryItem(AFortPlayerController* InController)
{
    Reflection::FParams Params(StaticFunction_SetOwningControllerForTemporaryItem());
    Params.Set(L"InController", InController);
    Params.Call(this);
}

bool UFortWorldItem::SetNumInStack(int32_t NewCount, bool bResetRegenCooldown)
{
    if (Natives::UFortWorldItem_SetNumInStackIndex < 0 && !Finder::ResolveWorldItemSetNumInStackLive(UFortAmmoItemDefinition::RegenCooldownOffset(), ItemEntryOffset()))
    {
        return false;
    }

    // A build whose function has no bResetRegenCooldown ignores it.
    using FSetNumInStack = bool (*)(UFortWorldItem* This, int32_t NewCount, bool bResetRegenCooldown);
    return reinterpret_cast<FSetNumInStack>((*reinterpret_cast<void* const* const*>(this))[Natives::UFortWorldItem_SetNumInStackIndex])(this, NewCount, bResetRegenCooldown);
}

int32_t UFortWorldItem::GetMaxStackRegen()
{
    if (Natives::UFortWorldItem_GetMaxStackRegenIndex >= 0)
    {
        return CallVirtual<int32_t>(this, Natives::UFortWorldItem_GetMaxStackRegenIndex);
    }
    if (Natives::UFortWorldItem_GetMaxStackRegen)
    {
        return Natives::UFortWorldItem_GetMaxStackRegen(this);
    }
    const UFortItemDefinition* Definition = static_cast<FFortItemEntry&>(ItemEntry).ItemDefinition;
    return Definition ? Definition->GetMaxStackSize() : 0;
}

bool UFortWorldItem::CanBeDropped() const
{
    UFortWorldItem* const This = const_cast<UFortWorldItem*>(this);
    if (Natives::UFortWorldItem_CanBeDroppedIndex >= 0)
    {
        return CallVirtual<bool>(This, Natives::UFortWorldItem_CanBeDroppedIndex);
    }
    const UFortWorldItemDefinition* const Definition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(static_cast<FFortItemEntry&>(This->ItemEntry).ItemDefinition));
    return Definition && Definition->bCanBeDropped;
}

ptrdiff_t UFortWorldItem::ItemEntryOffset()
{
    return Member_ItemEntry.GetOffsetChecked();
}

bool UFortWorldItem::SetPhantomReserveAmmo(int32_t InCount)
{
#if WITH_SERVER_CODE
    FFortItemEntry& Entry = ItemEntry;
    if (!FFortItemEntry::HasPhantomReserveAmmo() || Entry.PhantomReserveAmmo == InCount)
    {
        return false;
    }

    const FWeakObjectPtr& ParentInventory = Entry.ParentInventory;
    if (AFortInventory* Inventory = Cast<AFortInventory>(ParentInventory.Get()))
    {
        Inventory->UpdateWorldItemPhantomReserveAmmo(this, InCount);
    }
    else
    {
        Entry.PhantomReserveAmmo = InCount;
    }
    return true;
#else
    return false;
#endif
}

bool UFortWorldItem::SetLoadedAmmo(int32_t NewLoadedAmmo)
{
#if WITH_SERVER_CODE
    FFortItemEntry& Entry = ItemEntry;
    if (Entry.LoadedAmmo == NewLoadedAmmo)
    {
        return false;
    }

    const FWeakObjectPtr& ParentInventory = Entry.ParentInventory;
    if (AFortInventory* Inventory = Cast<AFortInventory>(ParentInventory.Get()))
    {
        Inventory->UpdateWorldItemLoadedAmmo(this, NewLoadedAmmo);
    }
    else
    {
        Entry.LoadedAmmo = NewLoadedAmmo;
    }
    return true;
#else
    return false;
#endif
}

bool UFortWorldItem::SetDurability(float NewDurability)
{
#if WITH_SERVER_CODE
    if (!HasDurability())
    {
        return false;
    }

    FFortItemEntry& Entry = ItemEntry;
    if (Entry.Durability != NewDurability)
    {
        Entry.Durability = NewDurability;
        if (OwnerInventory)
        {
            bNeedsPersistentUpdate = true;
        }
        if (Natives::FFortItemEntry_MarkDirty || Finder::ResolveItemEntryStateLive())
        {
            Natives::FFortItemEntry_MarkDirty(&Entry);
        }
    }

    const EFortItemEntryState DurabilityInitialized = EFortItemEntryState::GetDurabilityInitialized();
    if (Entry.GetIntValue(DurabilityInitialized) == 0)
    {
        Entry.SetStateValue(DurabilityInitialized, 1);
    }
    return true;
#else
    return false;
#endif
}

bool UFortWorldItem::SetInInventoryOverflow(bool bInInventoryOverflow)
{
#if WITH_SERVER_CODE
    // A virtual that only returns false in client builds (21.40 0x14A331380); nothing left calls it, so it isn't hooked.
    FFortItemEntry& Entry = ItemEntry;
    if (Entry.inventory_overflow_date == bInInventoryOverflow)
    {
        return false;
    }

    Entry.inventory_overflow_date = bInInventoryOverflow;
    const FWeakObjectPtr& ParentInventory = Entry.ParentInventory;
    if (AFortInventory* const Inventory = Cast<AFortInventory>(ParentInventory.Get()))
    {
        bNeedsPersistentUpdate = true;
        FFortItemList& ItemList = Inventory->Inventory;
        if (FFortItemEntry* const ReplicatedEntry = ItemList.FindReplicatedEntry(Entry.ItemGuid))
        {
            ReplicatedEntry->inventory_overflow_date = bInInventoryOverflow;
            ItemList.MarkItemDirty(*ReplicatedEntry);
        }
        Inventory->HandleInventoryLocalUpdate();
    }
    return true;
#else
    return false;
#endif
}

void UFortWorldItem::HookVTables()
{
    UObject* WorldItemDefault = StaticClass()->GetDefaultObject(false);
    void** WorldItemVTable = WorldItemDefault ? *reinterpret_cast<void***>(WorldItemDefault) : nullptr;
    UObject* PlayerControllerDefault = AFortPlayerController::StaticClass()->GetDefaultObject(false);
    const ptrdiff_t InterfaceOffset = Natives::AFortPlayerController_InventoryOwnerInterface;
    void** InventoryOwnerVTable = PlayerControllerDefault && InterfaceOffset > 0 ? *reinterpret_cast<void***>(reinterpret_cast<uint8_t*>(PlayerControllerDefault) + InterfaceOffset) : nullptr;
    if (!WorldItemVTable || !Finder::ResolveWorldItemLive(InventoryOwnerVTable, FFortItemEntry::HasPhantomReserveAmmo()))
    {
        return;
    }

    const int32_t Index = Natives::UFortWorldItem_SetLoadedAmmoIndex;
    void* const Stripped = WorldItemVTable[Index];
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[Index] == Stripped)
        {
            Hooks::SwapVTable(L"UFortWorldItem::SetLoadedAmmo", VTable, Index, reinterpret_cast<void*>(&SetLoadedAmmoHK));
        }
    }

    // 13.20 (CL-13777676): AFortWeapon::UseSpareAmmo (0x2B91A40) takes what a reload used from the weapon and hands the
    // rest to the item, whose setter is stripped (slot 0xA4, `return false`).
    const int32_t PhantomIndex = Natives::UFortWorldItem_SetPhantomReserveAmmoIndex;
    void* const StrippedPhantom = PhantomIndex >= 0 ? WorldItemVTable[PhantomIndex] : nullptr;
    if (StrippedPhantom && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(StrippedPhantom)))
    {
        for (TObjectIterator<UClass> It; It; ++It)
        {
            UClass* Class = *It;
            UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
            void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
            if (VTable && VTable[PhantomIndex] == StrippedPhantom)
            {
                Hooks::SwapVTable(L"UFortWorldItem::SetPhantomReserveAmmo", VTable, PhantomIndex, reinterpret_cast<void*>(&SetPhantomReserveAmmoHK));
            }
        }
    }

    // 8.00 on, the item's creation doesn't use it (10.40 0x1726830 fills the entry itself), so it isn't looked for.
    if (!AFortPlayerController::ResolveDurability() || Natives::UFortWorldItem_SetDurabilityIndex < 0)
    {
        return;
    }

    const int32_t DurabilityIndex = Natives::UFortWorldItem_SetDurabilityIndex;
    void* const StrippedDurability = WorldItemVTable[DurabilityIndex];
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (VTable && VTable[DurabilityIndex] == StrippedDurability)
        {
            Hooks::SwapVTable(L"UFortWorldItem::SetDurability", VTable, DurabilityIndex, reinterpret_cast<void*>(&SetDurabilityHK));
        }
    }
}

bool UFortWorldItem::SetLoadedAmmoHK(UFortWorldItem* This, int32_t NewLoadedAmmo)
{
    return This->SetLoadedAmmo(NewLoadedAmmo);
}

bool UFortWorldItem::SetPhantomReserveAmmoHK(UFortWorldItem* This, int32_t InCount)
{
    return This->SetPhantomReserveAmmo(InCount);
}

bool UFortWorldItem::SetDurabilityHK(UFortWorldItem* This, float NewDurability)
{
    return This->SetDurability(NewDurability);
}

uint8_t UFortResourceItemDefinition::GetAccumulatingStatType(const UFortWorldItemDefinition* ResourceItem)
{
    if (!ResourceItem)
    {
        return EFortReplicatedStat::GetNone();
    }
    if (UFortWorldItemDefinition::HasAccumulatingStatType())
    {
        return ResourceItem->AccumulatingStatType;
    }
    const UFortResourceItemDefinition* Resource = Cast<UFortResourceItemDefinition>(const_cast<UObject*>(reinterpret_cast<const UObject*>(ResourceItem)));
    return Resource && Member_AccumulatingStatType.IsAvailable() ? static_cast<uint8_t>(Resource->AccumulatingStatType) : EFortReplicatedStat::GetNone();
}
