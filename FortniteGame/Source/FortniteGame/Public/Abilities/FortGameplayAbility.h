#pragma once

#include "Abilities/GameplayAbility.h"
#include "StructArray.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

#include <cstdint>

class AFortPawn;
class AFortWeapon;
class UFortItemDefinition;
class UFortWeaponItemDefinition;
class UFortWorldItem;
class UTexture2D;

// Which actors a trap's trigger or an ability's target selection keeps (1.8.2 0x2ACB30 tests one actor). A pawn is a
// friend when it is on the requester's team (AFortGameState's check, 1.7.2 0x583360, 1.8.2 0x5C5A50: the two
// FortTeamActorInterface teams are equal; a trap's is ABuildingActor::Team) and an enemy otherwise.
struct FFortTargetFilter
{
    DefineUnrealStruct(FFortTargetFilter, FortniteGame)

public:
    // Bool bytes up to 7.10, uint8 :1 bits from 7.20 (CL-4727874, FFortTargetFilter 0x48 -> 0x40): read by reflection.
    DefineBitfieldUProperty(bExcludePawnFriends)
    DefineBitfieldUProperty(bExcludePawnEnemies)
};

struct FFortAbilityTargetSelection
{
    DefineUnrealStruct(FFortAbilityTargetSelection, FortniteGame)

public:
    DefineUStructProperty(FFortTargetFilter, TargetFilter)
};

struct FFortAbilityTargetSelectionList
{
    DefineUnrealStruct(FFortAbilityTargetSelectionList, FortniteGame)

public:
    DefineUStructArrayProperty(FFortAbilityTargetSelection, List)
};

struct FFortGameplayEffectContainer
{
    DefineUnrealStruct(FFortGameplayEffectContainer, FortniteGame)

public:
    DefineUProperty(FGameplayTag, ApplicationTag)
    DefineUStructProperty(FFortAbilityTargetSelectionList, TargetSelection)
    DefineUProperty(TArray<UClass*>, TargetGameplayEffectClasses)
    // The build has both members with those types: an array of hard class pointers (a UClassProperty, not a soft one).
    static bool HasEffectClasses();
};

// An effect container made ready for its targets (1.11: its TargetSelection, a spec of each effect in
// TargetGameplayEffectSpecs and OwnerGameplayEffectSpecs, its cues): what a projectile applies where it hits and where it
// explodes (AFortProjectileBase's EffectContainerSpecToApplyOnHit and EffectContainerSpecToApplyOnExplode).
struct FFortGameplayEffectContainerSpec
{
    DefineUnrealStruct(FFortGameplayEffectContainerSpec, FortniteGame)
};

class EFortAbilityCostSource
{
    DefineUnrealEnum(EFortAbilityCostSource, FortniteGame)
    DefineUEnumValue(Item)
};

// One thing an ability spends when it commits: an item's count for an Item cost (GA_Generic_BotTurret: one
// AmmoDataBotTurret), else stamina, durability or the weapon's ammo.
struct FFortAbilityCost
{
    DefineUnrealStruct(FFortAbilityCost, FortniteGame)

public:
    DefineUProperty(EFortAbilityCostSource, CostSource)
    DefineUProperty(UFortItemDefinition*, ItemDefinition)
};

class EFortGameplayAbilityActivation
{
    DefineUnrealEnum(EFortGameplayAbilityActivation, FortniteGame)
    DefineUEnumValue(Passive)
};

class UFortGameplayAbility : public UGameplayAbility
{
    DefineUnrealClass(UFortGameplayAbility, FortniteGame)
    DefineUFunction(EquipAbilityWeapon)
    DefineUFunction(EquipVehicleWeapon)
    DefineUFunction(GetActivatingPawn)
    DefineUFunction(BP_GetGameplayEffectContainer)

public:
    DefineUProperty(UTexture2D*, SmallPreviewImageOverride)
    DefineUProperty(EFortGameplayAbilityActivation, ActivationType)
    static bool HasActivationType() { return Member_ActivationType.IsAvailable(); }
    DefineUStructArrayProperty(FFortAbilityCost, AbilityCosts)
    static bool HasAbilityCosts() { return Member_AbilityCosts.IsAvailable(); }
    // The first of a fixed array (EffectContainers[5]); an ability's targets come from the one whose ApplicationTag it
    // asks for (GetGameplayEffectContainer, 1.8.2 0x29B420).
    DefineUStructProperty(FFortGameplayEffectContainer, EffectContainers)

    // The ApplicationTag of the effect container a thrown explosive's ability gives its projectile's explosion: the first
    // whose tag has Explode in its name, that picks targets and applies a damage effect. NAME_None without one.
    FName FindExplosionDamageTag() const;

    // Lets every target selection in its effect containers keep enemy pawns; how many filters it changed.
    int32_t IncludeEnemyTargets();

    // The effect container with ApplicationTag, copied into OutContainer (an FFortGameplayEffectContainer's storage):
    // 1.11's execBP_GetGameplayEffectContainer (0xA533A0) returns what GetGameplayEffectContainer finds among the
    // EffectContainers, an empty container where none has the tag. It reads nothing but the ability's defaults, so a
    // class default object answers for its blueprint. False where the build has no such function.
    bool BP_GetGameplayEffectContainer(const FGameplayTag& ApplicationTag, void* OutContainer) const;

    AFortPawn* GetActivatingPawn() const;
    void EquipAbilityWeapon(UFortWeaponItemDefinition* WeaponDefinition, int32_t ItemLevel);
    void RemoveAbilityWeapon();
    // 9.10+: gives the ability's pawn another weapon for the vehicle seat it sits in.
    void EquipVehicleWeapon(UFortWeaponItemDefinition* WeaponDefinition, int32_t SeatIndex, int32_t ItemLevel);

    TWeakObjectPtr<UFortWorldItem>& GetAbilityGrantedWeaponItem() const;
    // AbilityGrantedWeapon, the weapon EquipAbilityWeapon equipped; null where the build's EndAbility cleanup doesn't read
    // it (Natives::UFortGameplayAbility_AbilityGrantedWeapon).
    TWeakObjectPtr<AFortWeapon>* GetAbilityGrantedWeapon() const;

    static void HookNatives();
    // After UFortVehicleSeatWeaponComponent::HookVTables and AFortAthenaVehicle::HookVehicleInterfaceVTables.
    static void HookVehicleWeaponNative();

    DECLARE_FUNCTION(execEquipAbilityWeapon);
    DECLARE_FUNCTION(execEquipVehicleWeapon);

private:
    static inline void (*EndAbilityCleanupOG)(UFortGameplayAbility* This) = nullptr;
    static void EndAbilityCleanupCall(UFortGameplayAbility* This);
};
