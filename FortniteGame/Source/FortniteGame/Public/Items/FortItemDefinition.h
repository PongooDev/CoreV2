#pragma once

#include "AttributeSet.h"
#include "Containers/ScriptMap.h"
#include "Containers/UnrealString.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"

class AFortPlayerController;
struct FFortItemEntry;
class IFortInventoryOwnerInterface;
class UCustomCharacterPart;
class UFortAbilitySet;
class UFortItem;
class UFortWorldItem;
class UGameplayAbility;

class EFortInventoryFilter
{
    DefineUnrealEnum(EFortInventoryFilter, FortniteGame)
    DefineUEnumValue(WeaponMelee)
    DefineUEnumValue(WeaponRanged)
    DefineUEnumValue(Ammo)
    DefineUEnumValue(Traps)
    DefineUEnumValue(Consumables)
    DefineUEnumValue(Ingredients)
    DefineUEnumValue(Gadget)
    DefineUEnumValue(Decorations)
    DefineUEnumValue(Badges)
    DefineUEnumValue(Heroes)
    DefineUEnumValue(LeadSurvivors)
    DefineUEnumValue(Survivors)
    DefineUEnumValue(Defenders)
    DefineUEnumValue(Resources)
    DefineUEnumValue(ConversionControl)
    DefineUEnumValue(Invisible)
    DefineUEnumValue(Max_None)
};

class EFortItemType
{
    DefineUnrealEnum(EFortItemType, FortniteGame)
    DefineUEnumValue(WorldItem)
    DefineUEnumValue(Ammo)
    DefineUEnumValue(Badge)
    DefineUEnumValue(BackpackPickup)
    DefineUEnumValue(BuildingPiece)
    DefineUEnumValue(CharacterPart)
    DefineUEnumValue(Consumable) // 1.8.1 and later; resolves to Reflection::InvalidEnumValue before that
    DefineUEnumValue(Deco)
    DefineUEnumValue(EditTool)
    DefineUEnumValue(Ingredient)
    DefineUEnumValue(Food)
    DefineUEnumValue(Gadget)
    DefineUEnumValue(AthenaGadget) // Battle Royale's gadgets; Reflection::InvalidEnumValue on builds without it
    DefineUEnumValue(HomebaseGadget)
    DefineUEnumValue(HeroAbility)
    DefineUEnumValue(MissionItem)
    DefineUEnumValue(Trap)
    DefineUEnumValue(Weapon)
    DefineUEnumValue(WeaponMelee)
    DefineUEnumValue(WeaponRanged)
    DefineUEnumValue(WeaponHarvest)
    DefineUEnumValue(WorldResource)
    DefineUEnumValue(AccountItem)
    DefineUEnumValue(AccountResource)
    DefineUEnumValue(CollectedResource)
    DefineUEnumValue(Alteration)
    DefineUEnumValue(CardPack)
    DefineUEnumValue(CharacterCosmetic)
    DefineUEnumValue(Currency)
    DefineUEnumValue(Hero)
    DefineUEnumValue(Schematic)
    DefineUEnumValue(Worker)
    DefineUEnumValue(Token)
    DefineUEnumValue(DailyRewardScheduleToken)
    DefineUEnumValue(CodeToken)
    DefineUEnumValue(Buff)
    DefineUEnumValue(BuffCredit)
    DefineUEnumValue(Quest)
    DefineUEnumValue(GameplayModifier)
    DefineUEnumValue(Outpost)
    DefineUEnumValue(HomebaseNode)
    DefineUEnumValue(Defender)
    DefineUEnumValue(ConversionControl)
    DefineUEnumValue(DeployableBaseCloudSave)
    DefineUEnumValue(ConsumableAccountItem)
    DefineUEnumValue(Quota)
    DefineUEnumValue(Expedition)
    DefineUEnumValue(HomebaseBannerIcon)
    DefineUEnumValue(HomebaseBannerColor)
    DefineUEnumValue(SpecialItem)
    DefineUEnumValue(Emote)
    DefineUEnumValue(Stack)
    DefineUEnumValue(CollectionBookPage)
    DefineUEnumValue(Profile)
    DefineUEnumValue(Max_None)
};

class UFortItemDefinition : public UObject
{
    DefineUnrealClass(UFortItemDefinition, FortniteGame)

public:
    DefineUProperty(EFortItemType, ItemType)
    DefineUProperty(int32_t, MaxStackSize)
    // Up to 21.x or so; a text without data where the build has none.
    DefineOptionalUProperty(FText, DisplayName)
    // 12.10 (CL-11883027) makes MaxStackSize an FScalableFloat, whose Value comes first. Read it through here, not
    // MaxStackSize (21.40: the virtual GetMaxStackSize(UAbilitySystemComponent*), slot 127, evaluates the float).
    int32_t GetMaxStackSize() const;
    DefineBitfieldUProperty(bAllowMultipleStacks)
    DefineBitfieldUProperty(bInventorySizeLimited)
    DefineUProperty(FGameplayTagContainer, GameplayTags)
    static bool HasGameplayTags() { return Member_GameplayTags.IsAvailable(); }
    DefineBitfieldUProperty(bCalculateRarityFromQualityAndTier)
    DefineUProperty(uint8_t, Quality)
    DefineUProperty(uint8_t, Tier)
    static bool HasTier() { return Member_Tier.IsAvailable(); }
    DefineUProperty(uint8_t, Rarity)
    DefineUProperty(int32_t, MinLevel)
    static bool HasMinLevel() { return Member_MinLevel.IsAvailable(); }
    DefineUFunction(CreateTemporaryItemInstanceBP)
    DefineUFunction(GetPersistentName)

    UFortItem* CreateTemporaryItemInstanceBP(int32_t Count, int32_t Level) const;
    FString GetPersistentName() const;
    uint8_t GetRarity() const;
    // Whether the build reflects what GetRarity reads.
    static bool HasRarity()
    {
        return Member_Rarity.IsAvailable() && (!Member_bCalculateRarityFromQualityAndTier.IsAvailable() || (Member_Quality.IsAvailable() && Member_Tier.IsAvailable()));
    }
};

// What a drop does with an item (from 3.2): DropAsPickup (0, the default), DestroyOnDrop, DropAsPickupDestroyOnEmpty,
// and later DropAsPickupEvenWhenEmpty.
class EWorldItemDropBehavior
{
    DefineUnrealEnum(EWorldItemDropBehavior, FortniteGame)
    DefineUEnumValue(DestroyOnDrop)
    DefineUEnumValue(DropAsPickupDestroyOnEmpty)
    DefineUEnumValue(DropAsPickupEvenWhenEmpty)
};

class UFortWorldItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortWorldItemDefinition, FortniteGame)

public:
    // From 3.2. Reads as DropAsPickup where the build doesn't reflect it.
    DefineOptionalUProperty(EWorldItemDropBehavior, DropBehavior)
    // 21.40 has it as a virtual (UFortWorldItemDefinition vtable slot 183); Core reads the member
    // directly. (The 11.20 address cited here before, 0xA220030, lies past 11.20's image: unverified.)
    EWorldItemDropBehavior GetDropBehavior() const { return DropBehavior; }
    // The mesh a pickup of the item shows. A definition with neither has an unseen pickup, unless its class picks one itself.
    DefineOptionalUProperty(TAssetPtr<UObject>, PickupStaticMesh)
    DefineOptionalUProperty(TAssetPtr<UObject>, PickupSkeletalMesh)
    bool HasPickupMesh() const { return PickupStaticMesh.ToStringReference().IsValid() || PickupSkeletalMesh.ToStringReference().IsValid(); }
    // Whether a drop of Count of this item destroys it instead of leaving a pickup (Core's name). The server drops that
    // asked GetDropBehavior are compiled out with the drops themselves (11.20: the getter's direct calls are HUD code);
    // Core's drops ask here. 11.20's data: AGID_SpookyMist, AGID_NightNight,
    // AGID_Ghost, AGID_SmokeBomb and AGID_InvisibilityPowerup (droppable gadgets), their D_ decos, Save the World's
    // ability weapons (LeftyAndRighty, GoinCommando/Constructor) and WID_CrucibleAmbushTutorial are DestroyOnDrop;
    // Athena_C4, Athena_SmokeBomb and Athena_SneakySnowman are DropAsPickupDestroyOnEmpty: an empty stack, as
    // the C4 detonator kept at 0 by bPersistInInventoryWhenFinalStackEmpty, leaves no pickup (AFortPickup::CreateFromData's
    // own test, below).
    bool ShouldDestroyOnDrop(int32_t Count) const
    {
        if (!Member_DropBehavior.IsAvailable())
        {
            return false;
        }
        const uint8_t Behavior = GetDropBehavior();
        return Behavior == EWorldItemDropBehavior::GetDestroyOnDrop() || (Count <= 0 && Behavior == EWorldItemDropBehavior::GetDropAsPickupDestroyOnEmpty());
    }
    // Whether Count of this item can be a pickup (Core's name): an empty one only with DropAsPickupEvenWhenEmpty (the
    // Bottomless Chug Jug between drinks), as the build's own AFortPickup::CreateFromData has it (13.00 0x2499920: Count > 0
    // or GetDropBehavior() == 3).
    bool CanBePickupWithCount(int32_t Count) const
    {
        const uint8_t EvenWhenEmpty = EWorldItemDropBehavior::GetDropAsPickupEvenWhenEmpty();
        return Count > 0 || (Count == 0 && Member_DropBehavior.IsAvailable() && EvenWhenEmpty != Reflection::InvalidEnumValue && GetDropBehavior() == EvenWhenEmpty);
    }
    // From 4.x (the Infinity Gauntlet's SpecialActor.Jim.Pickup): the special actor a pickup of this item is on the map.
    // 8.50's Endgame stones' (SpecialActor.Ashton.Object.P.Pickup) name their stone under the mutator's
    // StoneDataList GameplayTag.
    DefineUProperty(FGameplayTag, SpecialActorPickupTag)
    static bool HasSpecialActorPickupTag() { return Member_SpecialActorPickupTag.IsAvailable(); }
    DefineBitfieldUProperty(bCanBeDropped)
    static ptrdiff_t CanBeDroppedOffset() { return Member_bCanBeDropped.IsAvailable() ? Member_bCanBeDropped.GetOffsetChecked() : -1; }
    DefineBitfieldUProperty(bCanBeDepositedInStorageVault)
    DefineBitfieldUProperty(bPersistInInventoryWhenFinalStackEmpty)
    DefineBitfieldUProperty(bItemHasDurability)
    DefineBitfieldUProperty(bShouldActivateWhenFocused)
    // The primary quick bar's slot the item wants, -1 for any (WID_CreativeTool 1; AGID_AshtonPack_Indigo and the
    // keycards 0, the pickaxe's).
    DefineUProperty(int32_t, PreferredQuickbarSlot)
    bool HasPreferredQuickbarSlot() const { return Member_PreferredQuickbarSlot.IsAvailable() && PreferredQuickbarSlot >= 0; }
    DefineUStructProperty(FDataTableCategoryHandle, LootLevelData)
    // 10.20 (CL-8456527) moves it to UFortResourceItemDefinition: read it with GetAccumulatingStatType.
    DefineOptionalUProperty(uint8_t, AccumulatingStatType)
    static bool HasAccumulatingStatType() { return Member_AccumulatingStatType.IsAvailable(); }
    DefineUFunction(GetMaxDurability)

    const FDataTableCategoryHandle* GetLootLevelData() const { return &LootLevelData; }
    // 3.2 added the flag (3.3's Remote Explosives, Athena_C4, set it): the item's last stack stays at 0 instead of
    // leaving the inventory, as the C4 detonator does while thrown charges are out.
    bool ShouldPersistInInventoryWhenFinalStackEmpty() const { return Member_bPersistInInventoryWhenFinalStackEmpty.IsAvailable() && bPersistInInventoryWhenFinalStackEmpty; }
    // The item wears down (its entries carry a durability); false where the build doesn't reflect the flag.
    bool ItemHasDurability() const { return Member_bItemHasDurability.IsAvailable() && bItemHasDurability; }
    // The item leaves its carrier when they go down (from 5.40: The Getaway's jewel, Athena_Bling_Pack). The server's
    // drop is cut out of the build: AFortPlayerPawnAthena::StartDBNO. False where the build doesn't reflect the flag.
    DefineBitfieldUProperty(bDropOnDBNO)
    static bool HasDropOnDBNO() { return Member_bDropOnDBNO.IsAvailable(); }
    bool ShouldDropOnDBNO() const { return Member_bDropOnDBNO.IsAvailable() && bDropOnDBNO; }
    // The item leaves its carrier when they die, whether or not it can be dropped by hand (21.40: read by the stripped
    // AFortPlayerController::DropItemsOnPawnDestruction; 11.20 has no reader of its bit). 11.20's Save the World data:
    // BluGloWorldItemData, BluGloOnboardingWorldItemData (bCanBeDropped off), the LeftyAndRighty weapons (DestroyOnDrop).
    // Battle Royale's death drop goes by bCanBeDropped instead (AFortPlayerControllerAthena::DropInventoryOnDeath).
    DefineBitfieldUProperty(bDropOnDeath)
    bool ShouldDropOnDeath() const { return Member_bDropOnDeath.IsAvailable() && bDropOnDeath; }
    // The item leaves its carrier when they leave the match (21.40: read by the stripped DropItemsOnPawnDestruction's Logout
    // call in AFortPlayerController::PawnPendingDestroy; 12.21 has no reader of its bit). 12.21's data: the vault keycards,
    // the Infinity Blade, the flag, Tina's boss item, the Smoke Bomb, BluGlo. False where the build doesn't reflect the flag.
    DefineBitfieldUProperty(bDropOnLogout)
    bool ShouldDropOnLogout() const { return Member_bDropOnLogout.IsAvailable() && bDropOnLogout; }
    // A pickup may take the item's place (a swap). The client's overflow bypass (AFortPlayerControllerAthena, 7.40 0xD98CE0,
    // 13.00 0x1DD2380) wants it and bCanBeDropped of the held item; the Infinity Blade and the Creative flag turn it off.
    // True where the build doesn't reflect the flag.
    DefineBitfieldUProperty(bCanBeReplacedByPickup)
    bool CanBeReplacedByPickup() const { return !Member_bCanBeReplacedByPickup.IsAvailable() || bCanBeReplacedByPickup; }
    // The item stays past a full backpack (13.40's data: AGID_SmokeBomb, AGID_Ghost, AGID_AshtonPack_Milo). 13.00 has no
    // reader left.
    DefineBitfieldUProperty(bForceIntoOverflow)
    DefineBitfieldUProperty(bForceStayInOverflow)
    static bool HasForceStayInOverflow() { return Member_bForceIntoOverflow.IsAvailable() && Member_bForceStayInOverflow.IsAvailable(); }
    // Collect quests count the item each time it is picked up, a player's drop too (AFortPickup::CountsForCollectionQuest). 16.10's
    // data: weapons, consumables and meat have it; ammo, crafting parts, bones and materials don't.
    DefineBitfieldUProperty(bAlwaysCountForCollectionQuest)
    static bool HasAlwaysCountForCollectionQuest() { return Member_bAlwaysCountForCollectionQuest.IsAvailable(); }
    // Focusing the item's quickbar slot activates (equips) it. True where the build doesn't reflect the flag.
    bool ShouldActivateWhenFocused() const { return !Member_bShouldActivateWhenFocused.IsAvailable() || bShouldActivateWhenFocused; }

    bool ServerExecute(const UFortItem* Item, AFortPlayerController* Controller);
    float GetMaxDurability(int32_t ItemLevel) const;
    void GetDisassemblyResults(TStructArray<FFortItemEntry>& OutResults, float NormalizedDurability) const;
};

// 12.10 (CL-11883027): a placed vehicle spawner's vehicle (AFortAthenaVehicleSpawner::FortVehicleItemDef), with the
// spawn percents AFortAthenaMapInfo::VehicleClassDetails held up to 12.00.
class UFortVehicleItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortVehicleItemDefinition, FortniteGame)

public:
    DefineUStructProperty(FScalableFloat, VehicleMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, VehicleMaxSpawnPercent)
    DefineUProperty(TAssetSubclassOf<UClass>, VehicleActorClass)
    DefineUStructProperty(FScalableFloat, MinPercentWithGas)
    DefineUStructProperty(FScalableFloat, MaxPercentWithGas)
    DefineUStructProperty(FScalableFloat, MinPercentInoperable)
    DefineUStructProperty(FScalableFloat, MaxPercentInoperable)
    static bool HasPercentWithGas() { return StaticClass() && Member_MinPercentWithGas.IsAvailable() && Member_MaxPercentWithGas.IsAvailable() && Member_VehicleActorClass.IsAvailable(); }
    static bool HasPercentInoperable() { return StaticClass() && Member_MinPercentInoperable.IsAvailable() && Member_MaxPercentInoperable.IsAvailable() && Member_VehicleActorClass.IsAvailable(); }
    static bool HasSpawnPercents() { return StaticClass() && Member_VehicleMinSpawnPercent.IsAvailable() && Member_VehicleMaxSpawnPercent.IsAvailable() && Member_VehicleActorClass.IsAvailable(); }
};

class UFortNeverPersistItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortNeverPersistItemDefinition, FortniteGame)

public:
    DefineBitfieldUProperty(bAccumulateOnPlayerState)

    void OnItemCountAdded(IFortInventoryOwnerInterface* InventoryOwner, int32_t Count, bool bUnused);
    void OnItemCountRemoved(IFortInventoryOwnerInterface* InventoryOwner, int32_t Count);

    static void HookVTables();

private:
    void AccumulateOnPlayerState(IFortInventoryOwnerInterface* InventoryOwner, int32_t Delta);

    static inline void (*OnItemCountAddedOG)(UFortNeverPersistItemDefinition* This, IFortInventoryOwnerInterface* InventoryOwner, int32_t Count, bool bUnused) = nullptr;
    static inline void (*OnItemCountRemovedOG)(UFortNeverPersistItemDefinition* This, IFortInventoryOwnerInterface* InventoryOwner, int32_t Count) = nullptr;
    static void OnItemCountAddedHK(UFortNeverPersistItemDefinition* This, IFortInventoryOwnerInterface* InventoryOwner, int32_t Count, bool bUnused);
    static void OnItemCountRemovedHK(UFortNeverPersistItemDefinition* This, IFortInventoryOwnerInterface* InventoryOwner, int32_t Count);
};

// A perk of a weapon or trap. Where it isn't a soft pointer the member isn't there for Core.
class UFortAlterationItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortAlterationItemDefinition, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortAbilitySet>, AlterationAbilitySet)
    static bool HasAlterationAbilitySet() { return Member_AlterationAbilitySet.IsAvailable(); }
};

class UFortGadgetItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortGadgetItemDefinition, FortniteGame)

public:
    // Taking the gadget drops everything else its taker carries (4.1's Infinity Gauntlet; #297).
    DefineBitfieldUProperty(bDropAllOnEquip)
    static bool HasDropAllOnEquip() { return Member_bDropAllOnEquip.IsAvailable(); }
    static int32_t DropAllOnEquipOffset() { return Member_bDropAllOnEquip.GetOffsetChecked(); }
    static uint8_t DropAllOnEquipMask() { return Member_bDropAllOnEquip.GetFieldMask(); }
    // From 6.00 (ApplyGadgetData pushes them on the taker's pawn): the gadget's priority over other overrides, the anim
    // Blueprint its taker's pawn plays while it is held (6.21's AGID_Butterfly: Fortnite_Butterfly_Ghost_AnimBlueprint)
    // and the footstep bank. Only their offsets are read (Finder::GadgetOverrideCalls).
    DefineUProperty(int32_t, GadgetPriority)
    DefineUProperty(TAssetPtr<UClass>, AnimBPOverride)
    DefineUProperty(TAssetPtr<UObject>, FootstepBankOverride)
    static bool HasOverrides() { return Member_GadgetPriority.IsAvailable() && Member_AnimBPOverride.IsAvailable() && Member_FootstepBankOverride.IsAvailable(); }
    static ptrdiff_t GadgetPriorityOffset() { return Member_GadgetPriority.GetOffsetChecked(); }
    static ptrdiff_t AnimBPOverrideOffset() { return Member_AnimBPOverride.GetOffsetChecked(); }
    static ptrdiff_t FootstepBankOverrideOffset() { return Member_FootstepBankOverride.GetOffsetChecked(); }
    // The ability set ApplyGadgetItemAbilitySet (9.00 0x17D5490) gives the holder, recorded by the item's guid in the
    // controller's AppliedInGameModifierAbilitySetHandles (9.00's Athena_Glider_Item_BigTeamMode: AS_Athena_Glider_Item,
    // whose only grant is GE_Athena_GliderPackEquipped). Only its path is read.
    DefineUProperty(TAssetPtr<UFortAbilitySet>, AbilitySet)
    static bool HasAbilitySet() { return Member_AbilitySet.IsAvailable(); }
    // From 4.0: the attributes of the gadget's AttributeSet that its item keeps (7.20's Athena_Glider_Item: the
    // FortGliderPackSet's CurrentCharges), and whether the item goes when one of them is used up (the constructor sets
    // it, 7.20 0x1115F70). AFortPlayerControllerZone::ApplyGadgetItemAttributeSet restores them from the item's entry
    // (FFortItemEntry::GenericAttributeValues) and binds their changes (FortPlayerControllerZone.cpp).
    DefineUProperty(TArray<FGameplayAttribute>, TrackedAttributes)
    DefineBitfieldUProperty(bDestroyGadgetWhenTrackedAttributesIsZero)
    static bool HasTrackedAttributes() { return Member_TrackedAttributes.IsAvailable() && Member_bDestroyGadgetWhenTrackedAttributesIsZero.IsAvailable(); }
    static ptrdiff_t TrackedAttributesOffset() { return Member_TrackedAttributes.GetOffsetChecked(); }
    // From 6.30: the gadget's homebase node's primary asset id ("HomebaseNode:skilltree_proximitymine"), whose
    // FHomebaseNodeLevel ability kit carries the gadget's items (Kit_Generic_ProximityMines: 4 AmmoDataProximityMines).
    DefineUProperty(FString, NodeId)
    static bool HasNodeId() { return Member_NodeId.IsAvailable(); }
};

class UFortAbilityKit;

// 6.30 (CL-4573096) on: one level of a homebase node (SkillTree_ProximityMine's level 0 grants Kit_Generic_ProximityMines).
struct FHomebaseNodeLevel
{
    DefineUnrealStruct(FHomebaseNodeLevel, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UFortAbilityKit>, AbilityKit)
};

// 6.30 (CL-4573096) on: a homebase node (primary asset type "HomebaseNode") and what each of its levels grants.
class UFortHomebaseNodeItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortHomebaseNodeItemDefinition, FortniteGame)

public:
    DefineUStructArrayProperty(FHomebaseNodeLevel, LevelData)
    static bool HasLevelData() { return StaticClass() && Member_LevelData.IsAvailable() && FHomebaseNodeLevel::StaticStruct(); }
};

// An item used up as it is used. StaticClass is null on a build without the class.
class UFortConsumableItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortConsumableItemDefinition, FortniteGame)
};

// A building material (WoodItemData, StoneItemData, MetalItemData; GameplayTags Building.Resource.*). StaticClass is
// null on a build without the class.
class UFortResourceItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortResourceItemDefinition, FortniteGame)

public:
    // The EFortReplicatedStat gathering this material adds to (WoodGathered, StoneGathered, MetalGathered): here from
    // 10.20 (CL-8456527), on UFortWorldItemDefinition before.
    DefineOptionalUProperty(uint8_t, AccumulatingStatType)

    // The material's stat on any build; EFortReplicatedStat::None where the item has none.
    static uint8_t GetAccumulatingStatType(const UFortWorldItemDefinition* ResourceItem);
};

// A Save the World item cache (4.0): a world item a Mini-Boss drops (Cache_EvolveTier_VR_Pickup_T01-T04,
// Cache_Schematic_R/VR/SR_Pickup) that the player keeps for the end of the mission, when the MCP gives its
// CardPackReward (a TSoftObjectPtr<UFortCardPackItemDefinition>). StaticClass is null on a build without the class.
class UFortItemCacheItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortItemCacheItemDefinition, FortniteGame)
};

// A Save the World pack that carries other items in its pickup's MultiItemPickupEntries: the mission reward gift
// (UGameDataSTW::MissionRewardPackItemDefinition) and the death backpack (BackpackItemDefinition). StaticClass is null
// on a build without the class.
class UFortBackpackItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortBackpackItemDefinition, FortniteGame)
};

// 16.30 on: an item that turns into another of its items after each use (WMID_Athena_UnstableBow, the Unstable Bow). Its item
// type is its weapons' (WeaponRanged), but it is no weapon definition itself. StaticClass is null on a build without the class.
class UFortWorldMultiItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortWorldMultiItemDefinition, FortniteGame)
    DefineUProperty(TArray<TAssetPtr<UFortWorldItemDefinition>>, ValidItemsToBecome)

public:
    // The first of ValidItemsToBecome, as Epic's (16.30 0x2EDC010). Which one an item is now only its instance knows.
    UFortWorldItemDefinition* GetDefaultActiveItemDefinition() const;
};

// An emote or a dance (an account item): the montage it plays (TSoftObjectPtr<UAnimMontage>).
class UFortMontageItemDefinitionBase : public UFortItemDefinition
{
    DefineUnrealClass(UFortMontageItemDefinitionBase, FortniteGame)

public:
    DefineUProperty(TAssetPtr<UObject>, Animation)

    // -1 where the build has no such property.
    static ptrdiff_t AnimationOffset() { return Member_Animation.IsAvailable() ? Member_Animation.GetOffsetChecked() : -1; }
};

// A Battle Royale emote. Its moving-emote settings (3.2 on; bMoveForwardOnly from 7.00) are what the pawn's replicated
// bMovingEmote, bMovingEmoteForwardOnly and EmoteWalkSpeed take while it plays (FortPlayerControllerEmote.cpp).
class UAthenaDanceItemDefinition : public UFortMontageItemDefinitionBase
{
    DefineUnrealClass(UAthenaDanceItemDefinition, FortniteGame)

public:
    // Bools through 11.50, bits of one byte from 12.00 (CL-11556442: bit 0 and bit 1 at +0x5F0).
    DefineBitfieldUProperty(bMovingEmote)
    DefineBitfieldUProperty(bMoveForwardOnly)
    DefineUProperty(float, WalkForwardSpeed)
    // 5.40 on: the ability the dance plays in place of the cosmetics data's EmoteGameplayAbility (11.00's EID_HiFive and
    // EID_GoatDance: GAB_GroupEmoteRequest, the synced emotes' wait for a partner).
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, CustomDanceAbility)
    static bool HasMovingEmote() { return Member_bMovingEmote.IsAvailable() && Member_WalkForwardSpeed.IsAvailable(); }
    static bool HasMoveForwardOnly() { return Member_bMoveForwardOnly.IsAvailable(); }
    static bool HasCustomDanceAbility() { return Member_CustomDanceAbility.IsAvailable(); }
};

// A spray (4.0, Season 4; an AthenaDanceItemDefinition in the game): the decal the spray ability places. StaticClass is
// null on a build without the class.
class UAthenaSprayItemDefinition : public UFortMontageItemDefinitionBase
{
    DefineUnrealClass(UAthenaSprayItemDefinition, FortniteGame)
};

// A toy (5.0, Season 5: the basketball, golf ball and beach ball; a UAthenaDanceItemDefinition in the game): the ability
// the toy's emote plays (GAB_Toy_BasketballToss and the other GAB_ToyThrow_Base children) and the toy actor it throws.
// StaticClass is null on a build without the class.
class UAthenaToyItemDefinition : public UFortMontageItemDefinitionBase
{
    DefineUnrealClass(UAthenaToyItemDefinition, FortniteGame)

public:
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, ToySpawnAbility)
    static bool HasToySpawnAbility() { return Member_ToySpawnAbility.IsAvailable(); }
};

struct FFortBaseWeaponStats
{
    DefineUnrealStruct(FFortBaseWeaponStats, FortniteGame)
    DefineUProperty(int32_t, ClipSize)
    DefineUProperty(int32_t, InitialClips)
    static bool HasInitialClips() { return Member_InitialClips.IsAvailable(); }
    // The AlterationNamedExclusions row of the perks the weapon never gets ("Blunt_Heavy").
    DefineOptionalUProperty(FName, NamedWeightRow)
};

struct FFortRangedWeaponStats : FFortBaseWeaponStats
{
    DefineUnrealStruct(FFortRangedWeaponStats, FortniteGame)
    // A shot's pellets.
    DefineOptionalUProperty(int32_t, BulletsPerCartridge)
    // After 15.20; before it, Weapon.NumberOfMinHitsForShotguns for every weapon.
    DefineOptionalUProperty(int32_t, MinHitsPerCartridge)
    static bool HasMinHitsPerCartridge() { return Member_MinHitsPerCartridge.IsAvailable(); }
};

// The rows of the game data's perk (alteration) tables, Save the World's (4.2 on; the names and types are 11.31's).
// A slot of a weapon's perk loadout: the level and rarity that unlock it, and the rarities its first perk is between
// (SlotRarityInitRow weighs them, but its rows are cooked out of the client).
struct FAlterationSlot
{
    DefineUnrealStruct(FAlterationSlot, FortniteGame)
    DefineOptionalUProperty(int32_t, UnlockLevel)
    DefineOptionalUProperty(uint8_t, UnlockRarity)
    DefineOptionalUProperty(FName, SlotDefinitionRow)
    DefineOptionalUProperty(uint8_t, SlotInitMin)
    DefineOptionalUProperty(uint8_t, SlotInitMax)
};

struct FAlterationSlotsLoadout
{
    DefineUnrealStruct(FAlterationSlotsLoadout, FortniteGame)
    DefineUStructArrayProperty(FAlterationSlot, AlterationSlots)
    static bool HasAlterationSlots() { return Member_AlterationSlots.IsAvailable(); }
};

struct FAlterationSlotDefinition
{
    DefineUnrealStruct(FAlterationSlotDefinition, FortniteGame)
    DefineOptionalUProperty(FName, InitTierGroup)
};

// A perk by template id ("Alteration:AID_Att_Damage_T01"), and the names other perks and weapons rule it out by.
struct FAlterationWeightData
{
    DefineUnrealStruct(FAlterationWeightData, FortniteGame)
    DefineOptionalUProperty(FString, AID)
    DefineOptionalUProperty(int32_t, InitialRollWeight)
    DefineOptionalUProperty(TArray<FString>, ExclusionNames)
};

struct FAlterationWeightSet
{
    DefineUnrealStruct(FAlterationWeightSet, FortniteGame)
    DefineUStructArrayProperty(FAlterationWeightData, WeightData)
    static bool HasWeightData() { return Member_WeightData.IsAvailable(); }
};

struct FAlterationGroup
{
    DefineUnrealStruct(FAlterationGroup, FortniteGame)
    // TMap<EFortRarity, FAlterationWeightSet>.
    DefineUProperty(FScriptMap, RarityMapping)
    static bool HasRarityMapping() { return Member_RarityMapping.IsAvailable(); }
};

struct FAlterationNamedExclusions
{
    DefineUnrealStruct(FAlterationNamedExclusions, FortniteGame)
    DefineOptionalUProperty(TArray<FString>, ExclusionNames)
};

class UFortWeaponItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortWeaponItemDefinition, FortniteGame)
    DefineUFunction(InitializeAlterationsBasedOnLootLevel)

public:
    DefineUStructProperty(FDataTableRowHandle, WeaponStatHandle)
    DefineUProperty(TAssetPtr<UFortWorldItemDefinition>, AmmoData)
    DefineUProperty(TAssetSubclassOf<UGameplayAbility>, SecondaryFireAbility)
    static bool HasSecondaryFireAbility() { return Member_SecondaryFireAbility.IsAvailable(); }
    // 13.20+: its spare ammo is a count on the item, not ammo items in the inventory (the Flare Gun).
    DefineBitfieldUProperty(bUsesPhantomReserveAmmo)
    // 13.20+: the character parts whoever holds it wears (14.40's Repulsors: the gauntlets).
    DefineUProperty(TArray<UCustomCharacterPart*>, EquippedCharacterParts)
    static bool HasEquippedCharacterParts() { return Member_EquippedCharacterParts.IsAvailable(); }
    // The ability set its holder has while it is equipped.
    DefineUProperty(TAssetPtr<UFortAbilitySet>, EquippedAbilitySet)
    static bool HasEquippedAbilitySet() { return Member_EquippedAbilitySet.IsAvailable(); }
    bool UsesPhantomReserveAmmo() const { return Member_bUsesPhantomReserveAmmo.IsAvailable() && bUsesPhantomReserveAmmo; }

    // The magazine of the weapon's stats row (FFortBaseWeaponStats::ClipSize), 0 without one.
    int32_t GetClipSize() const;

    // The weapon's AlterationSlotsLoadouts row, None for one without perks.
    DefineOptionalUProperty(FName, AlterationSlotsLoadoutRow)
    // Gives a rolled weapon's entry its perks, those its level unlocks.
    static void InitializeAlterationsBasedOnLootLevel(FFortItemEntry& ItemEntry);
    DECLARE_FUNCTION(execInitializeAlterationsBasedOnLootLevel);
    static void HookNatives();

    // The reserve such a weapon starts with: its stats row's InitialClips less the loaded one. 0 for any other weapon.
    int32_t GetInitialPhantomReserveAmmo() const;

private:
    const FFortBaseWeaponStats* GetBaseWeaponStats() const;
};

// A gun's or a launcher's definition.
class UFortWeaponRangedItemDefinition : public UFortWeaponItemDefinition
{
    DefineUnrealClass(UFortWeaponRangedItemDefinition, FortniteGame)
    DefineUFunction(GetProjectileTemplate)

public:
    // The projectile the weapon's shots are (its ProjectileTemplate, loaded: 1.11's execGetProjectileTemplate, 0xB3F780),
    // null for a weapon that traces its shots. A rocket launcher's (WID_Launcher_Rocket_Athena_*) is
    // B_Prj_Ranged_Rocket_Athena, which AFortWeaponRanged::SpawnProjectile spawns for a player's shot (1.11 0x9C20A0).
    // Null where the build has no such function.
    UClass* GetProjectileTemplate() const;
};

class UFortAmmoItemDefinition : public UFortWorldItemDefinition
{
    DefineUnrealClass(UFortAmmoItemDefinition, FortniteGame)

public:
    DefineUProperty(float, RegenCooldown)
    DefineUProperty(bool, bIsConsumed)

    static ptrdiff_t RegenCooldownOffset();

    // Whether firing takes this ammo out of the inventory. A weapon whose AmmoData isn't consumed counts its reserve as
    // infinite (8.50 AFortWeapon slot 0xF4, 0x188F380: 0x7FFFFFFF when slot 0xFD, 0x18883F0, finds !bIsConsumed).
    // True on builds without the member.
    bool IsConsumed() const;

    // The ammo's regen cooldown in seconds: the float up to 6.22, the FScalableFloat's value at level 0 from 6.30
    // (CL-4573096), as 21.40's RegenCooldown still is. Read it through here, not Member_RegenCooldown (CoreV2 #455).
    float GetRegenCooldown() const;
};
