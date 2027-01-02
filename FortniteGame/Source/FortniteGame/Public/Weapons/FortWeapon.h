#pragma once

#include "Abilities/FortAbilitySet.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayAbilitySpec.h"
#include "Misc/Guid.h"
#include "UObject/Stack.h"

class UAnimMontage;
class UFortAlterationItemDefinition;
class UFortWeaponItemDefinition;

// 14.10+.
class EFortWeaponAbilityRemovalPolicy
{
    DefineUnrealEnum(EFortWeaponAbilityRemovalPolicy, FortniteGame)
    DefineUEnumValue(Remove)
    DefineUEnumValue(Persist)
};

class EFortWeaponAbilityRemovalReason
{
    DefineUnrealEnum(EFortWeaponAbilityRemovalReason, FortniteGame)
    DefineUEnumValue(EndPlay)
    DefineUEnumValue(Unequipped)
};

// 14.10+: a melee weapon's own abilities, given as it is equipped.
class UFortAdvancedMeleeComponent : public UActorComponent
{
    DefineUnrealClass(UFortAdvancedMeleeComponent, FortniteGame)

public:
    DefineUProperty(TArray<FGameplayAbilitySpecHandle>, FightListHandles)
    static bool HasFightListHandles() { return Member_FightListHandles.IsAvailable(); }
};

struct FGameplayAbilityTargetDataHandle;
class AFortWeapon : public AActor
{
    DefineUnrealClass(AFortWeapon, FortniteGame)
    DefineUFunction(GetBulletsPerClip)
    DefineUFunction(GetLocalMagazineAmmoCount)
    DefineUFunction(Reload)
    DefineUFunction(TryReloadAmmoFromAbility)

public:
    DefineUProperty(UFortWeaponItemDefinition*, WeaponData)
    // The weapon it looks like: a Save the World player's harvesting tool takes their pickaxe's as it is spawned.
    DefineUProperty(UFortWeaponItemDefinition*, CosmeticOverrideWeaponData)
    static bool HasCosmeticOverrideWeaponData() { return Member_CosmeticOverrideWeaponData.IsAvailable(); }
    DefineUProperty(bool, bIsEquippingWeapon)
    static bool HasIsEquippingWeapon() { return Member_bIsEquippingWeapon.IsAvailable(); }
    DefineUProperty(FGuid, ItemEntryGuid)
    DefineUProperty(int32_t, AmmoCount)
    // The montage the pawn plays as it equips the weapon.
    DefineUProperty(UAnimMontage*, EquipAnimation)
    static bool HasEquipAnimation() { return Member_EquipAnimation.IsAvailable(); }
    static ptrdiff_t EquipAnimationOffset() { return Member_EquipAnimation.GetOffsetChecked(); }
    // 13.20+: the item's PhantomReserveAmmo while the weapon is held.
    DefineUProperty(int32_t, PhantomReserveAmmo)
    static bool HasPhantomReserveAmmo() { return Member_PhantomReserveAmmo.IsAvailable(); }
    // From 3.0 at least: the weapon's ammo changed (5.30 0x13056D0, which every change of the magazine count runs, the
    // server's ModAmmo included, with the magazine and reserve counts), a Blueprint delegate.
    DefineUProperty(FMulticastScriptDelegate, OnLocalAmmoChanged)
    static bool HasOnLocalAmmoChanged() { return Member_OnLocalAmmoChanged.IsAvailable(); }
    // The fire ability the weapon gave its owner's ability system when equipped (its primary fire), and the one running.
    DefineUProperty(FGameplayAbilitySpecHandle, PrimaryAbilitySpecHandle)
    DefineUProperty(UObject*, ActiveAbility)
    static bool HasPrimaryAbilitySpecHandle() { return Member_PrimaryAbilitySpecHandle.IsAvailable(); }
    // The rest of what OnEquip gives the owner's ability system.
    DefineUProperty(FGameplayAbilitySpecHandle, SecondaryAbilitySpecHandle)
    DefineUProperty(FGameplayAbilitySpecHandle, ReloadAbilitySpecHandle)
    DefineUProperty(FGameplayAbilitySpecHandle, ImpactAbilitySpecHandle)
    DefineUProperty(TArray<FGameplayAbilitySpecHandle>, EquippedAbilityHandles)
    DefineUStructArrayProperty(FFortAbilitySetHandle, EquippedAbilitySetHandles)
    // The item's perks, from UFortItem::GetActiveAlterations as the weapon takes its item (15.10 0x2F4A7B0).
    DefineUProperty(TArray<UFortAlterationItemDefinition*>, AppliedAlterations)
    DefineBitfieldUProperty(bInitializedWeaponItem)
    // 14.10+: the first of a fixed array, one for each EFortWeaponAbilityRemovalReason. Nothing in the build reads it.
    DefineUProperty(EFortWeaponAbilityRemovalPolicy, GrantedAbilityRemovalPolicy)
    DefineBitfieldUProperty(bPendingDestroyDueToDurability)
    DefineBitfieldUProperty(bPendingDestroyDueToDurabilityOrStackCount)

    int32_t GetBulletsPerClip() const;
    // The magazine as this machine has it: a client's own count, which its shots take from before the server's AmmoCount
    // comes back (and only replaces it once one of the two is empty). -1 when the build has no such function.
    int32_t GetLocalMagazineAmmoCount() const;
    // How fast its shot flies (a virtual from 11.50, a UFunction from 12.21): AFortWeaponRanged's (11.50
    // 0xFFFF80089B1F2340) is its projectile's AFortProjectileBase::GetDefaultSpeed for a projectile weapon; 0 for a
    // weapon that traces its shots (AFortWeapon's, 0xFFFF8008995D16B0).
    float GetProjectileSpeed(float ChargePercent) const;
    void ModAmmo(int32_t AmmoDelta);
    // One reload's worth of ammo from the reserve into the magazine, by the weapon's reload type; false when nothing moved.
    bool TryReloadAmmo();
    // 12.30+: what an ability calls to reload a weapon that isn't in hand.
    bool TryReloadAmmoFromAbility();
    DECLARE_FUNCTION(execTryReloadAmmoFromAbility);
    static void HookNatives();
    // Takes back what OnEquip gave the owner's ability system (14.10+, see HookAbilityRemoval; 21.40 0x14B333790).
    void RemoveGrantedAbilities(EFortWeaponAbilityRemovalReason Reason);
    // Gives the owner's ability system what the weapon's perks do (empty from 13.40 to 21.40, see
    // HookInitAlterationAbilities).
    void InitAlterationAbilities();
    void DestroyedDueToDurability();
    bool IsPendingDestroyDueToDurability() const;
    void SetPendingDestroyDueToDurability();
    // 7.40's (Natives::AFortWeapon_HandlePendingDestroy): a weapon marked pending destroy has its item replaced on the
    // owner's client-side quickbars and is destroyed. False where it isn't marked or the build has no such function.
    bool HandlePendingDestroy();

    static ptrdiff_t PendingDestroyDueToDurabilityOffset();
    static ptrdiff_t ItemEntryGuidOffset();
    static uint8_t PendingDestroyDueToDurabilityMask();

private:
    static Reflection::FMemberInfo& PendingDestroyDueToDurabilityMember();
    static void HookAbilityRemoval();
    static void HookInitAlterationAbilities();
    // What OnEquip and InitWeapon call after the places the perks were given from, and what the calls run instead.
    static inline bool (*OnEquipAfterAlterations)(AFortWeapon* This) = nullptr;
    static inline void* (*InitWeaponAfterAlterations)(AFortWeapon* This) = nullptr;
    static bool OnEquipInitAlterationAbilities(AFortWeapon* This);
    static void* InitWeaponInitAlterationAbilities(AFortWeapon* This);
    bool ShouldRemoveGrantedAbilities(EFortWeaponAbilityRemovalReason Reason) const;
    // AFortWeapon::ClearMobileProjectileTrajectory (21.40 0x14B2FDDA0), and what its calls in OnUnEquip and EndPlay run instead.
    static inline void (*ClearMobileProjectileTrajectory)(AFortWeapon* This) = nullptr;
    static void OnUnEquipRemoveAbilities(AFortWeapon* This);
    // Core's: the owner's OnWeaponUnEquippedDelegate, which the abilities hear before they go.
    static inline UFunction* HandleOwnerWeaponUnEquippedFunction = nullptr;
    DECLARE_FUNCTION(execHandleOwnerWeaponUnEquipped);
    void HandleOwnerWeaponUnEquipped();
    static void EndPlayRemoveAbilities(AFortWeapon* This);
};

class ABuildingSMActor;

class AFortWeap_EditingTool : public AFortWeapon
{
    DefineUnrealClass(AFortWeap_EditingTool, FortniteGame)
    DefineUFunction(OnRep_EditActor)

public:
    DefineUProperty(ABuildingSMActor*, EditActor)

    void SetEditActor(ABuildingSMActor* NewEditActor);
};

class AFortWeaponRanged : public AFortWeapon
{
    DefineUnrealClass(AFortWeaponRanged, FortniteGame)

public:
    // The fewest pellets a shot that hits a player counts: the build's minimum, no more than the shot has; 1 for any weapon
    // but a shotgun.
    int32_t GetMinHitsPerCartridge() const;
    // Adds what is missing to it to a client's shot, for each player it hits (FortWeaponRanged.cpp). Server only.
    void AttemptShotgunFixupForMinNumberOfHits(FGameplayAbilityTargetDataHandle& ClientData);
};

class AFortWeaponRangedDual : public AFortWeaponRanged
{
    DefineUnrealClass(AFortWeaponRangedDual, FortniteGame)
};
