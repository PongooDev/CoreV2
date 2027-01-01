#pragma once

#include "AI/FortAIEncounterInfo.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "Pawns/FortPawn.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class ABuildingTrapDefender;
class AFortInventory;
class AFortPlayerController;
class AFortPlayerStateZone;
class IFortInventoryOwnerInterface;
class UFortWorldItem;

class AFortAIPawn : public AFortPawn
{
    DefineUnrealClass(AFortAIPawn, FortniteGame)
    // 5.30+.
    DefineUFunction(GiveAmmo)
    // 11.10+.
    DefineUFunction(RegisterAdditionalGameplayModifiers)
    DefineUFunction(SetDisplayName)
    // 13.00+.
    DefineUFunction(DropAllItems)

public:
    // What a mission gave the pawn beside its encounter's SpawnModifierDefinitions, replicated.
    DefineUProperty(TArray<UFortGameplayModifierItemDefinition*>, AdditionalModifierDefinitions)
    // A defender's: the player who placed it (its post's summoner) and the post it stands at.
    DefineUProperty(AFortPlayerStateZone*, PlayerManager)
    DefineUProperty(ABuildingTrapDefender*, DefenderTrap)
    // The encounter that spawned it, and which of that encounter's spawn groups and which of the group's enemies it is.
    DefineUProperty(UFortAIEncounterInfo*, EncounterInfo)
    DefineUProperty(FGuid, SpawnGroupGuid)
    DefineUProperty(int32_t, EnemyIndexInSpawnGroup)
    DefineBitfieldUProperty(bUsesDBNO)
    // 4.0: set once the pawn has dropped its loot.
    DefineBitfieldUProperty(bHasDroppedLoot)
    // 4.0: its loot leaves within this many degrees of straight up, at this speed (AFortAIPawn's: 15 and 950).
    DefineUProperty(float, LootDropConeHalfAngle)
    DefineUProperty(float, LootDropSpeed)
    // 13.00: what the pawn holds falls where it dies (the Loot Shark's starting loot and what it swallowed).
    DefineBitfieldUProperty(bShouldTossInventoryOnDeath)
    // 13.00: false on the wildlife, which keeps every item it grabs instead of swapping weapons as a defender does.
    DefineBitfieldUProperty(bUseDefenderInventoryManagement)
    // Whether BT_Sleep's branch may put it to sleep while it has no goal. True from the constructor (13.00 0x26DD6B0).
    DefineBitfieldUProperty(bCanSleep)
    DefineBitfieldUProperty(bIsSleeping)

    IFortInventoryOwnerInterface* GetInventoryOwner();
    AFortInventory* GetWorldInventory();
    bool RemoveInventoryItem(const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars);

    // The controller of the player who manages this defender (PlayerManager's owner), null once they have left.
    AFortPlayerController* GetPlayerManagerController();
    // A defender leaving its post gives its weapons and ammo back to the player who manages it; with that player gone,
    // they drop where it stands.
    void ReturnInventoryToPlayerManager();
    // Count of Item (one in this pawn's inventory) to that player, or to the ground; returns the player's item it became.
    UFortWorldItem* ReturnItemToPlayerManager(UFortWorldItem* Item, int32_t Count);

    // 4.0 (#289, #290): Save the World's enemy loot drops, which the client exe strips. A pawn the director spawned rolls
    // its loot drop data (UFortAIEncounterInfo::GetAIPawnLootDropData) as it dies: its world item chance drops pickups
    // from its world item tier group (resources, ammo, crafting ingredients and traps), and its account item chance
    // drops one from its account item tier group (a Mini-Boss's item cache). None for a death the director's
    // LootDropDenialQuery matches the damage tags of. Nothing on builds without loot drop rows.
    void DropLoot(const FFortAIPawnLootDropData& LootDropData, const FGameplayTagContainer& DamageTags);

    // Empties the pawn's inventory, onto the ground where it stands with bSpawnPickups. 14.10's NPC_Pawn_Parent rolls its
    // DeathDropLootTierGroupName's loot into its inventory as it dies and calls this (the Gorger, the Gatherer), and a hit
    // Gatherer drops what it carries. The exec's body is stripped (14.10 0x12F5860, 21.40's AFortAIPawn::DropAllItems too).
    void DropAllItems(bool bSpawnPickups);
    DECLARE_FUNCTION(execDropAllItems);
    DECLARE_FUNCTION(execRegisterAdditionalGameplayModifiers);
    DECLARE_FUNCTION(execSetDisplayName);
    // bShouldTossInventoryOnDeath.
    void TossInventoryOnDeath();
    static bool HasCanSleep() { return StaticClass() && Member_bCanSleep.IsAvailable(); }
    bool CanSleep() const { return Member_bCanSleep.IsAvailable() && bCanSleep; }
    bool IsSleeping() const { return Member_bIsSleeping.IsAvailable() && bIsSleeping; }
    static bool HasShouldTossInventoryOnDeath() { return Member_bShouldTossInventoryOnDeath.IsAvailable(); }
    bool UsesDefenderInventoryManagement() const { return !Member_bUseDefenderInventoryManagement.IsAvailable() || bUseDefenderInventoryManagement; }

    // The loot tier group the pawn's world items drop from when it dies, in place of its loot drop data's
    // (AFortAthenaMutator_Encounter::HandleAISpawned). None: its own.
    void SetLootTierGroupOverride(FName TierGroup);
    FName GetLootTierGroupOverride() const;

    // 5.30+ (CoreV2 #493, #503, #504): up to AmmoQuantity rounds go straight into the pawn's current weapon's magazine
    // (the weapon's ModAmmo, up to a full one), and a weapon equipped without an item gets one in the pawn's own
    // inventory, which its fire ability's durability cost looks for. The Creative Gunner (7.10's AITurretPawn_C, 7.20's
    // Sentry, from Trap_Floor_Backup's GA_Trap_Spawn_Backup) arms itself in GA_AITurretPawn_Fire's EquipWeapon: EquipWeaponDefinition,
    // GiveAmmo(30), then CurrentWeapon->Reload(), and whenever a burst leaves the magazine empty it calls GiveAmmo(30)
    // and plays its reload cue, with no Reload of its own. The client builds strip the body: the exec steps the int and
    // calls nullsub_2 (6.31 0x14EDA70, 7.00 0x14BF390, 7.10 0x150AB80), so the Gunner never had ammo, reloaded forever
    // and never fired.
    void GiveAmmo(int32_t AmmoQuantity);
    DECLARE_FUNCTION(execGiveAmmo);

    // Best guesses from what surrounds them (11.20 CL-10297577, execs 0x1F5FD60 and 0x1FB2B60 call the shared empty function;
    // Mission_Starlight's bosses and mini-bosses call them as they spawn). The modifiers go on at once, from the pawn itself,
    // as the pawn gives itself its SpawnModifierDefinitions when its ability system is ready (0x1B6E0F0).
    void RegisterAdditionalGameplayModifiers(const TArray<UFortGameplayModifierItemDefinition*>& ModifierDefinitions);
    void SetDisplayName(const FText& Name);

    // The missions' own defenders and survivors (13.00's Mission_FarmsteadFort, Mission_SurvivorPinnedDown and
    // BP_SurvivorAnchor; a 7.40 server's log has the refusals below) are armed with EquipWeaponDefinition and an empty
    // guid, so their weapon has no item. Its fire ability has a durability cost: UFortGameplayAbility::CheckCost (7.20
    // 0xACCEA0, 7.40 0xB0314E) looks the weapon's ItemEntryGuid up in the pawn's inventory and refuses the shot without
    // it ("has a durability cost but the owner doesnt have the item!"). This gives the weapon an item there, the game's
    // own, and the weapon its guid.
    void GiveItemForWeapon(AFortWeapon* Weapon);
    // A best guess at where: the equip has no stripped call on the way (7.40 0x1389DB0, 21.40 the same). It puts the guid
    // on the weapon, makes it the CurrentWeapon, then broadcasts OnWeaponEquippedDelegate, which each AI pawn binds as it
    // spawns. Save the World's worlds only: Battle Royale's AI pawns are left as they are.
    static void BindWeaponEquipped(UWorld* World);

    static void HookNatives();
    static void HookVTables();

private:
    void HandleItemlessWeaponEquipped();
    DECLARE_FUNCTION(execHandleItemlessWeaponEquipped);
    static inline UFunction* HandleItemlessWeaponEquippedFunction = nullptr;
    static inline FWeakObjectPtr WeaponEquippedWorld;
    // AFortPawn's native, where there is no delegate to bind.
    DECLARE_FUNCTION(execEquipWeaponDefinition);
    static inline FNativeFuncPtr EquipWeaponDefinitionOG = nullptr;

    // The pawn's death handler (4.0 0xEEBAC0, AFortAIPawn's slot 0x123): after a death that isn't a knock-down, the pawn
    // drops its loot.
    static void HandleDeathHK(AFortAIPawn* This, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, const void* HitInfo, void* Arg5, void* Arg6);
    static inline void (*HandleDeathOG)(AFortAIPawn* This, float Damage, const FGameplayTagContainer& DamageTags, const FVector& Momentum, const void* HitInfo, void* Arg5, void* Arg6) = nullptr;
    static void HookDeathVTables();

    // Stripped to returning Damage, so nothing an AI pawn was told not to take (bIsInvulnerable, bCanBeDamaged) counted:
    // Mission_SurvivorLostItem's survivor, which the mission makes invulnerable as it spawns it, died to the husks (#1300).
    float ModifyIncomingDamage(float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser);
    static float ModifyIncomingDamageHK(AFortAIPawn* This, float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser);
    // AFortPawn's.
    static inline float (*ModifyIncomingDamageSuper)(AFortPawn* This, float Damage, const FGameplayTagContainer& InTags, const FGameplayEffectContextHandle& EffectContext, AController* EventInstigator, AActor* DamageCauser) = nullptr;
    static void HookModifyIncomingDamageVTables();

    // At the empty function's calls in the execs, which other classes' natives may share.
    static void RegisterAdditionalGameplayModifiersCall(UObject* This, const TArray<UFortGameplayModifierItemDefinition*>* ModifierDefinitions);
    static void SetDisplayNameCall(UObject* This, const FText* Name);

    static bool RemoveInventoryItemHK(void* InventoryOwner, const FGuid& ItemGuid, int32_t Count, bool bForceRemoveFromQuickBars);

    static inline ptrdiff_t InventoryOwnerInterfaceOffset = -1;
};
