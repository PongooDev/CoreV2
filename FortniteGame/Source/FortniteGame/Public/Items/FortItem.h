#pragma once

#include "Engine/NetSerialization.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "StructArray.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"

class AFortInventory;
class AFortPlayerController;
class EFortInventoryFilter;
class UFortItemDefinition;

class EFortItemEntryState
{
    DefineUnrealEnum(EFortItemEntryState, FortniteGame)
    DefineUEnumValue(NoneState)
    DefineUEnumValue(NewItemCount)
    DefineUEnumValue(ShouldShowItemToast)
    DefineUEnumValue(DurabilityInitialized)
    DefineUEnumValue(DoNotShowSpawnParticles)
    DefineUEnumValue(FromRecoveredBackpack)
    DefineUEnumValue(FromGift)
    DefineUEnumValue(PendingUpgradeCriteriaProgress)
    DefineUEnumValue(OwnerBuildingHandle)
    DefineUEnumValue(FromDroppedPickup)
    DefineUEnumValue(CraftAndSlotTarget)
    // 4.0+: the entry's GenericAttributeValues hold its gadget's tracked attributes.
    DefineUEnumValue(GenericAttributeValueSet)
    // 9.10+: the tracked index of a Creative device's item (UFortPickupInstigatorRegistryComponent).
    DefineUEnumValue(PickupInstigatorHandle)
    // 9.40+: a Creative quickbar slot's item holds something.
    DefineUEnumValue(CreativeUserPrefabHasContent)
};

struct FFortItemEntryStateValue
{
    DefineUnrealStruct(FFortItemEntryStateValue, FortniteGame)

public:
    DefineUProperty(int32_t, IntValue)
    DefineUProperty(FName, NameValue)
    DefineUProperty(EFortItemEntryState, StateType)
};

struct FFortItemEntry : public FFastArraySerializerItem
{
    DefineUnrealStruct(FFortItemEntry, FortniteGame)

public:
    static void Construct(FFortItemEntry* This, const UFortItemDefinition* InItemDefinition, int32_t InCount, int32_t InLevel);
    static ptrdiff_t DurabilityOffset();

    int32_t GetIntValue(EFortItemEntryState StateType) const;
    // False without such a state, which GetIntValue's 0 can't tell.
    bool FindIntValue(EFortItemEntryState StateType, int32_t& OutIntValue) const;
    void SetStateValue(EFortItemEntryState StateType, int32_t IntValue);
    bool RemoveStateValue(EFortItemEntryState StateType);
    bool ShouldShowItemToast() const;
    void SetNewItemCount(int32_t NewItemCount, bool bShouldShowItemToast);
    void AddNewItemCount(int32_t Count, bool bShouldShowItemToast);
    // Loads a ranged weapon's full magazine (Battle Royale's loot), and a consumable weapon's whose charges are a separate
    // ammo item (6.21's Balloons), and the reserve of a weapon that carries its own (13.20's Flare Gun). False when nothing
    // changed.
    bool LoadFullClip();

    // The entry's perks (alterations): AlterationDefinitions, their template ids ("Alteration:AID_Ele_Fire_T01"), which
    // is what the MCP saves (SaveGame, "alterationDefinitions"), and AlterationInstances, the definitions they name
    // (Transient). UFortWorldItem::PopulateFromMcpItem (4.2 0xD6D930) fills the instances from the template ids when the
    // backpack loads (0xD40A00); every other entry the server makes has to be given both. The world item's
    // GetActiveAlterations reads the instances: AFortWeapon takes its AppliedAlterations from them (0x1073C60) and a
    // placed trap its own (ABuildingTrap::SpawnedFromItem, 0xAFC240). False when the build has neither member as these
    // types (template id strings from 3.0 at the latest).
    static bool HasAlterations();
    bool SetAlterations(const TArray<FString>& TemplateIds, const TArray<UObject*>& Definitions);
    // Source's perks into this entry, as a copy of the entry carries them.
    void CopyAlterationsFrom(const FFortItemEntry& Source);

    DefineUProperty(int32_t, Count)
    DefineUProperty(UFortItemDefinition*, ItemDefinition)
    DefineUProperty(float, Durability)
    DefineUProperty(int32_t, Level)
    DefineUProperty(int32_t, LoadedAmmo)
    // 13.20+: the reserve a weapon carries itself (UFortWeaponItemDefinition::bUsesPhantomReserveAmmo).
    DefineUProperty(int32_t, PhantomReserveAmmo)
    static bool HasPhantomReserveAmmo() { return Member_PhantomReserveAmmo.IsAvailable(); }
    // 13.20+: the item's look (UFortItemDefToItemVariantDataMapping: its mapping, then the mapping's variant); -1 without one.
    DefineUProperty(int32_t, ItemVariantDataMappingIndex)
    DefineUProperty(int32_t, PickupVariantIndex)
    static bool HasItemVariant() { return Member_ItemVariantDataMappingIndex.IsAvailable() && Member_PickupVariantIndex.IsAvailable(); }
    DefineUProperty(FGuid, ItemGuid)
    // Whose the item is to a mode that keeps track of it (15.30's bounty pucks); the weapon takes it as it is equipped.
    DefineOptionalUProperty(FGuid, TrackerGuid)
    static bool HasTrackerGuid() { return Member_TrackerGuid.IsAvailable(); }
    DefineBitfieldUProperty(inventory_overflow_date)
    DefineUProperty(bool, bIsDirty)
    // True from the entry's constructors on (16.10 CL-15913292 0x484CEA4, 0x2817880): nobody has collected the item yet.
    DefineOptionalUProperty(bool, bUpdateStatsOnCollection)
    static bool HasUpdateStatsOnCollection() { return Member_bUpdateStatsOnCollection.IsAvailable(); }
    DefineUProperty(FWeakObjectPtr, ParentInventory)
    DefineUStructArrayProperty(FFortItemEntryStateValue, StateValues)
    // 4.0+ (Transient): a gadget item's tracked attributes (UFortGadgetItemDefinition::TrackedAttributes), in their order,
    // kept with the item while nobody holds it (a pickup carries its entry), so the next holder gets them back.
    DefineUProperty(TArray<float>, GenericAttributeValues)
    static bool HasGenericAttributeValues() { return Member_GenericAttributeValues.IsAvailable(); }

private:
    DefineUProperty(TArray<FString>, AlterationDefinitions)
    DefineUProperty(TArray<UObject*>, AlterationInstances)
};

class UFortItem : public UObject
{
    DefineUnrealClass(UFortItem, FortniteGame)
    DefineUFunction(GetItemDefinitionBP)
    DefineUFunction(GetLevel)
    DefineUFunction(HasDurability)
    DefineUFunction(GetNormalizedDurability)
    DefineUFunction(GetFilterCategory)
    DefineUFunction(GetActiveAlterations)
    DefineUFunction(GetOwningController)

public:
    UFortItemDefinition* GetItemDefinitionBP() const;
    int32_t GetLevel() const;
    // A profile item's controller (12.21: the item's weak pointer, vtbl +0x498); null without one or the function.
    AFortPlayerController* GetOwningController() const;
    // The item's perks that work (4.2 0xD31D00): its alteration slots whose MinRequiredLevel the item's level (or
    // PretendLevel, from 0) reaches and whose MinHostItemRarity its rarity does. Empty without the function.
    TArray<UObject*> GetActiveAlterations(int32_t PretendLevel = -1) const;
    bool HasDurability() const;
    float GetNormalizedDurability() const;
    EFortInventoryFilter GetFilterCategory() const;
};

// An item of an MCP profile.
class UFortPersistableItem : public UFortItem
{
    DefineUnrealClass(UFortPersistableItem, FortniteGame)

public:
    DefineUProperty(FString, TemplateId)
};

class UFortAccountItem : public UFortPersistableItem
{
    DefineUnrealClass(UFortAccountItem, FortniteGame)
    DefineUFunction(IsFavorite)

public:
    // The profile's favorite attribute, with a change the client hasn't sent yet (12.21 vtbl +0x4E8). False without the function.
    bool IsFavorite() const;
};

class UFortWorldItem : public UFortItem
{
    DefineUnrealClass(UFortWorldItem, FortniteGame)

public:
    DefineUProperty(AFortInventory*, OwnerInventory)
    DefineUStructProperty(FFortItemEntry, ItemEntry)
    DefineBitfieldUProperty(bNeedsPersistentUpdate)
    DefineBitfieldUProperty(bIsTemporaryItem)
    DefineUFunction(SetOwningControllerForTemporaryItem)

    void SetOwningControllerForTemporaryItem(AFortPlayerController* InController);
    // bResetRegenCooldown: the recharge timer of an item with a BaseRegenCooldown starts, or takes the new count's time
    // (11.01 0x1869D50's third parameter; the recharge itself passes true). Without it a running timer goes on as it is.
    bool SetNumInStack(int32_t NewCount, bool bResetRegenCooldown = true);
    // How many the item recharges up to: its stack size with the owner's ItemRegenMaxStack (Rucksack, Phased and Confused).
    // Its definition's MaxStackSize where the slot isn't known.
    int32_t GetMaxStackRegen();
    bool SetLoadedAmmo(int32_t NewLoadedAmmo);
    bool SetPhantomReserveAmmo(int32_t InCount);
    bool SetDurability(float NewDurability);
    // Whether the item is past the backpack's size (its entry's inventory_overflow_date).
    bool SetInInventoryOverflow(bool bInInventoryOverflow);
    // Whether the item can be dropped now (the build's own virtual, named as 21.40's): its definition's
    // bCanBeDropped, and what the game state's mutators say of its owner (Creative's "Allow Item Drop"). The flag alone
    // where the slot isn't known.
    bool CanBeDropped() const;

    static ptrdiff_t ItemEntryOffset();
    static void HookVTables();

private:
    static bool SetLoadedAmmoHK(UFortWorldItem* This, int32_t NewLoadedAmmo);
    static bool SetPhantomReserveAmmoHK(UFortWorldItem* This, int32_t InCount);
    static bool SetDurabilityHK(UFortWorldItem* This, float NewDurability);
};
