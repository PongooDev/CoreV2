#pragma once

#include "Containers/Map.h"
#include "GameplayTagContainer.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"
#include "UObject/ScriptInterface.h"
#include "UObject/Stack.h"

class AActor;
class AFortAIDirector;
class AFortAIGoalManager;
class AFortPawn;
class AFortPickup;
class ABuildingGameplayActor;
class AFortPlayerController;
class AFortTeamInfo;
struct FGuid;
struct FRotator;
struct FVector;
class IAbilitySystemInterface;
class UAbilitySystemComponent;
class UClass;
class IFortInventoryOwnerInterface;
class UFortItem;
class UFortWeaponItemDefinition;
class UFortWorldItemDefinition;
class UFortAbilitySet;
struct FFortAbilitySetHandle;
struct FFortItemEntry;

class EFortDayPhase
{
    DefineUnrealEnum(EFortDayPhase, FortniteGame)
    DefineUEnumValue(Morning)
    DefineUEnumValue(Day)
    DefineUEnumValue(Evening)
    DefineUEnumValue(Night)
};

// 13.20's (CL-13777676) single parameter of SpawnItemVariantPickupInWorld: 13.00's fourteen, and RequiredTags.
struct FSpawnItemVariantParams
{
    DefineUnrealStruct(FSpawnItemVariantParams, FortniteGame)

public:
    DefineUProperty(UFortWorldItemDefinition*, WorldItemDefinition)
    DefineUProperty(int32_t, NumberToSpawn)
    DefineUProperty(FVector, Position)
    DefineUProperty(FVector, Direction)
    DefineUProperty(int32_t, OverrideMaxStackCount)
    DefineBitfieldUProperty(bToss)
    DefineBitfieldUProperty(bRandomRotation)
    DefineBitfieldUProperty(bBlockedFromAutoPickup)
    DefineUProperty(int32_t, PickupInstigatorHandle)
    DefineUProperty(uint8_t, SourceType)
    DefineUProperty(uint8_t, Source)
    DefineUProperty(AFortPlayerController*, OptionalOwnerPC)
    DefineBitfieldUProperty(bPickupOnlyRelevantToOwner)
    // What the item came by: a fishing spot passes the rod's tags.
    DefineUProperty(FGameplayTagContainer, RequiredTags)
};

class UFortKismetLibrary : public UObject
{
    DefineUnrealClass(UFortKismetLibrary, FortniteGame)
    DefineUFunction(EquipFortAbilitySet)
    DefineUFunction(IsActorWithinGoldenPOI)
    DefineUFunction(IsActorSubmergedInOcean)
    DefineUFunction(UnequipFortAbilitySet)
    DefineUFunction(GetAIDirector)
    DefineUFunction(GetAIGoalManager)
    DefineUFunction(GiveItemToInventoryOwner)
    DefineUFunction(GetHeldObjectComponentAttachedToPlayer)
    DefineUFunction(AddRegenItemToInventoryOwner)
    DefineUFunction(K2_GiveItemToPlayer)
    DefineUFunction(K2_GiveItemToAllPlayers)
    DefineUFunction(K2_RemoveItemFromPlayer)
    DefineUFunction(K2_RemoveItemFromPlayerByGuid)
    DefineUFunction(K2_RemoveFortItemFromPlayer)
    DefineUFunction(K2_RemoveItemFromAllPlayers)
    DefineUFunction(K2_RemoveItemsFromPlayerByIntStateValue)
    DefineUFunction(K2_SpawnPickupInWorld)
    DefineUFunction(K2_SpawnPickupInWorldWithClass)
    DefineUFunction(K2_SpawnPickupInWorldWithLootTier)
    DefineUFunction(SpawnItemVariantPickupInWorld)
    DefineUFunction(GetSafeZoneLocation)
    DefineUFunction(GetCurrentDayPhase)
    // Whether the match gives XP (the client's HUD asks it too); see PlaylistXPScalar in FortQuestManager.cpp.
    DefineUFunction(IsXPSystemEnabledForWorld)
    DefineUFunction(ApplyGlobalEnvironmentDamageToActor)
    DefineUFunction(PickLootDrops)
    DefineUFunction(PickLootDropsWithNamedWeights)
    DefineUFunction(GetActorTeam)
    DefineUFunction(GetActorTeamInfo)
    DefineUFunction(ChangeTeam)
    DefineUFunction(GetTeamAffiliation)
    DefineUFunction(OnSameTeam)
    DefineUFunction(K2_GiveBuildingResource)
    DefineUFunction(GetUpgradedWeaponItemVerticalToRarity)
    DefineUFunction(UpgradeAllWeaponsVerticalToRarity)
    DefineUFunction(SetExtendedSafeZoneInfo)
    DefineUFunction(TrySmartConsumeResources)
    DefineUFunction(MakeGameplayEffectContainerSpecFromAbilityComponent)
    DefineUFunction(SpawnBuildingGameplayActor)
    DefineUFunction(SpawnProjectile)
    DefineUFunction(CreateTossAmmoPickupForWeaponItemDefinitionAtLocation)
    DefineUFunction(TossPickupFromContainer)
    DefineUFunction(DropInstancedLoot)
    DefineUFunction(DropInstancedLootAtLocation)

public:
    // The game's team of Actor (3.5.1 0xC35E40): its IFortTeamActorInterface's GetTeam, else its Instigator's, else
    // EFortTeam_MAX. A trap's blueprint compares its own Team with the local controller's this way (Trap_Floor_Spikes_C's
    // ChangeToFriendlyMaterial). Reflection::InvalidEnumValue where the build has no GetActorTeam.
    static uint8_t GetActorTeam(const AActor* Actor);
    // The game state's info of Actor's team; null where the build has no GetActorTeamInfo.
    static AFortTeamInfo* GetActorTeamInfo(AActor* Actor);
    // The game's attitude of ActorA towards ActorB (EFortTeamAffiliation: Friendly 0, Neutral 1, Hostile 2; 6.20
    // 0xF651A0 compares each one's GetActorTeam through the game state's team attitudes): Monster is Hostile to the
    // HumanPvP teams. Reflection::InvalidEnumValue where the build has no GetTeamAffiliation.
    static uint8_t GetTeamAffiliation(const AActor* ActorA, const AActor* ActorB);
    // The game state's answer for the two (13.00 0x235D1C0: its slot 0x770). False where the build has no OnSameTeam.
    static bool OnSameTeam(const AActor* ActorA, const AActor* ActorB);
    static void EquipFortAbilitySet(TScriptInterface<IAbilitySystemInterface> AbilitySystemInterfaceActor, UFortAbilitySet* AbilitySet, UObject* OverrideSourceObject, FFortAbilitySetHandle& OutHandle);
    // Takes back what the handle's set gave. Handle itself is left as it is: the function works on a copy.
    static void UnequipFortAbilitySet(const FFortAbilitySetHandle& AbilitySetHandle);
    static AFortAIDirector* GetAIDirector(UObject* WorldContextObject);
    static AFortAIGoalManager* GetAIGoalManager(UObject* WorldContextObject);
    // 9.10 on, native: whether InActor stands in one of the match's Hot Spots (9.41 0x1572C70: the POI grid's tags there have
    // Athena.Location.POI.Golden, which AFortPoiManager::BuildPOIGrid gives the volumes it picks). False without it.
    static bool IsActorWithinGoldenPOI(UObject* WorldContextObject, AActor* InActor);
    static bool HasIsActorSubmergedInOcean() { return StaticClass() && FindStaticFunction_IsActorSubmergedInOcean(); }
    static bool IsActorSubmergedInOcean(const AActor* InActor);

    // Level is the new items' level (the Blueprint functions give level 1); bLoadFullClip gives a ranged weapon a full
    // magazine, the way Battle Royale's loot comes. bDropOverflow (Core's cheats, #188, and an
    // ability's give in Battle Royale): what the backpack has no room for drops at the player's feet, as a pickup's
    // leftover does, instead of going in past the backpack's size.
    // PickupInstigatorHandle from 9.20: a Creative device's tracked item (UFortPickupInstigatorRegistryComponent).
    static void GiveItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, int32_t Level = 1, bool bLoadFullClip = false, bool bDropOverflow = false,
        int32_t PickupInstigatorHandle = -1);
    // NumberToGive more of an item that recharges (a hero ability's charges), up to what it recharges to.
    // bResetRegenCooldown from 8.20: the next charge's time starts again.
    static void AddRegenItemToInventoryOwner(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, const UFortWorldItemDefinition* RegenItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, bool bResetRegenCooldown);
    static void K2_GiveItemToPlayer(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, int32_t Level = 1, bool bLoadFullClip = false, bool bDropOverflow = false);
    static void K2_GiveItemToAllPlayers(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer);
    // bForceRemoval (3.2 added it): an item its definition keeps at 0 (3.3's Remote Explosives detonator) goes too.
    static int32_t K2_RemoveItemFromPlayer(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t AmountToRemove, bool bForceRemoval = false);
    // 5.40 added it: the one stack ItemGuid names, AmountToRemove of it (all of it when negative). Returns how many went.
    static int32_t K2_RemoveItemFromPlayerByGuid(AFortPlayerController* PlayerController, const FGuid& ItemGuid, int32_t AmountToRemove, bool bForceRemoval = false);
    // 7.30 added it: as K2_RemoveItemFromPlayerByGuid, for the stack Item is.
    static int32_t K2_RemoveFortItemFromPlayer(AFortPlayerController* PlayerController, UFortItem* Item, int32_t AmountToRemove, bool bForceRemoval = false);
    static void K2_RemoveItemFromAllPlayers(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t AmountToRemove);
    // 10.30 added it: every stack whose StateType (EFortItemEntryState) state has StateValue. Returns how many items went.
    static int32_t K2_RemoveItemsFromPlayerByIntStateValue(AFortPlayerController* PlayerController, uint8_t StateType, int32_t StateValue, bool bForceRemoval);
    // The building resource item of a resource type (the game data's wood, stone, metal or permanite item), or null.
    static UFortWorldItemDefinition* K2_GetResourceItemDefinition(uint8_t ResourceType);
    // ResourceAmount of a building resource (EFortResourceType) for Controller, as a harvest gives it.
    static void K2_GiveBuildingResource(AFortPlayerController* Controller, uint8_t ResourceType, int32_t ResourceAmount);
    // The weapon of rarity NewRarity (EFortRarity) that ItemToUpgrade becomes on the upgrade bench, itself at that rarity,
    // null if its path has none. Native (14.10 0x25D1EA0). Null where the build has no such function.
    static UFortWorldItemDefinition* GetUpgradedWeaponItemVerticalToRarity(const UFortWorldItemDefinition* ItemToUpgrade, uint8_t NewRarity);
    // Whether a weapon of the player's was upgraded.
    static bool UpgradeAllWeaponsVerticalToRarity(AFortPlayerController* PlayerController, uint8_t NewRarity);
    // From 14.40: whether the player is sent the storm circle after the next (the Storm Scout Sniper Rifle: true as it is taken in
    // hand, false as it goes).
    static void SetExtendedSafeZoneInfo(const AActor* ControllerOrPawn, bool bEnable);
    // bToss from 1.8, bRandomRotation from 3.0, bBlockedFromAutoPickup from 5.30 (their exec reads each only where the
    // build's UFunction has it).
    // PickupInstigatorHandle from 9.10: the IFortPickupInstigator's tracked index in its UFortPickupInstigatorRegistryComponent
    // (INDEX_NONE for none), which the pickup's item entry carries.
    // SourceType (EFortPickupSourceTypeFlag) and Source (EFortPickupSpawnSource) from 9.30: the pickup's
    // FFortCreatePickupData fields. -1 where the build's UFunction has no SourceType (CreatePickup's own default).
    // OptionalOwnerPC and bPickupOnlyRelevantToOwner from 10.00: the pickup's owner and whether only that owner sees it.
    static AFortPickup* K2_SpawnPickupInWorld(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss = true, bool bRandomRotation = false, bool bBlockedFromAutoPickup = false, int32_t PickupInstigatorHandle = -1,
        int32_t SourceType = -1, uint8_t Source = 0, AFortPlayerController* OptionalOwnerPC = nullptr, bool bPickupOnlyRelevantToOwner = false);
    // The game's own calls of the stripped native (6.01 Disco, 6.30 Barrier, 6.31+ ItemDropOnDeath) pass the build's
    // native's parameters: nine to 9.01, ten from 9.10, twelve from 9.30, fourteen from 10.00. Only those the build's
    // UFunction has are read; the rest are stack slots the caller never wrote.
    static AFortPickup* K2_SpawnPickupInWorldCall(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss, bool bRandomRotation, bool bBlockedFromAutoPickup, int32_t PickupInstigatorHandle,
        uint8_t SourceType, uint8_t Source, AFortPlayerController* OptionalOwnerPC, bool bPickupOnlyRelevantToOwner);
    // From 6.00: K2_SpawnPickupInWorld with the pickup's class (null: the game's own pickup class). 9.00's (CL-6337466)
    // Creative Item Spawner (Minigame_Spawner_Component's Spawn) spawns its items through it as FortPickupCreative.
    static AFortPickup* K2_SpawnPickupInWorldWithClass(UObject* WorldContextObject, UFortWorldItemDefinition* ItemDefinition, UClass* PickupClass, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss = true, bool bRandomRotation = false, bool bBlockedFromAutoPickup = false, int32_t PickupInstigatorHandle = -1,
        int32_t SourceType = -1, uint8_t Source = 0, AFortPlayerController* OptionalOwnerPC = nullptr, bool bPickupOnlyRelevantToOwner = false);
    // The loot tier group LootTierName rolled once, every item of it a pickup at Position. The extra loot of a
    // non-participant's death (BP_PlayerPawn_NonParticipant's OnDeathServer with UseDropExtraLootOnDeath: 13.x's Marauders,
    // 14.00's henchmen, bosses and Stark robots): ammunition of their gun's kind and a consumable. 12.x's and 13.x's henchmen
    // are BP_MangPlayerPawn_Parent, which drops its ammunition with K2_SpawnPickupInWorld. Stripped: the execs of 12.61
    // (0x2963DE0), 13.00 (0x2DD56E0), 13.20 (0x2E795A0), 13.40 (0x2F8EAC0) and 14.00 (0x300A0D0) call the empty-TArray stub.
    static TArray<AFortPickup*> K2_SpawnPickupInWorldWithLootTier(UObject* WorldContextObject, FName LootTierName, const FVector& Position, int32_t OverrideMaxStackCount, bool bToss, uint8_t SourceType, uint8_t Source);
    // New on 13.00 (CL-13649278), with K2_SpawnPickupInWorld's fourteen parameters (ItemDefinition named
    // WorldItemDefinition); 13.20 on takes them as one FSpawnItemVariantParams. 13.00's fishing spots
    // (BGA_Athena_FlopperSpawn_Parent) spawn their catch with it. Its exec ends in the shared return-0 stub.
    static AFortPickup* SpawnItemVariantPickupInWorld(UObject* WorldContextObject, UFortWorldItemDefinition* WorldItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount, bool bToss,
        bool bRandomRotation, bool bBlockedFromAutoPickup, int32_t PickupInstigatorHandle, uint8_t SourceType, uint8_t Source, AFortPlayerController* OptionalOwnerPC, bool bPickupOnlyRelevantToOwner,
        const FGameplayTagContainer& RequiredTags = FGameplayTagContainer());
    // The build's own.
    static EFortDayPhase GetCurrentDayPhase(UObject* WorldContextObject);
    // From 11.00 (Chapter 2): the ammo pickup that comes with a looted weapon, tossed from Location. The build's own
    // (11.00 CL-9603448 exec 0x1FEE480, body 0x173B870 -> 0x17D91B0): the weapon's AmmoData when it is a
    // UFortAmmoItemDefinition, as many as UGameDataBR's FortWeaponPickupSpawnAmmoData gives for the ammo's tag, the
    // weapon's tags and SourceTags (the container's: a supply drop's, a rare chest's, a vending machine's multiplier).
    // Chapter 2's loot tiers drop no ammo category beside a weapon any more; this is where its ammo comes from. Returns
    // the pickup it spawned (seen through the world's OnActorSpawned), else null; null where the build has no such function.
    // Whether the build has it (11.00+), looked up once.
    static bool HasCreateTossAmmoPickup();
    // Whether a container's weapon pickup gets its ammo pickup now: the build has the function above and its console
    // variable Athena.bAmmoDroppedFromContainersForWeaponPickup ("containers (treasure chests, supply drops, etc) drop
    // ammo as pickups when a weapon pickup is made") is on. Default 1 (11.20 CL-10297577: the bool at
    // RVA 0x6404F20, registered at RVA 0x1755D0, read nowhere else); its only reader, the server's container loot, is compiled out, so
    // Core's callers ask it, read each time so a hotfix's [ConsoleVariables] counts. Core's name.
    static bool ShouldTossAmmoForWeaponPickup();
    static AFortPickup* CreateTossAmmoPickupForWeaponItemDefinitionAtLocation(UObject* WorldContextObject, const UFortWeaponItemDefinition* WeaponItemDefinition, const FGameplayTagContainer& SourceTags, const FVector& Location, uint8_t SourceTypeFlag, uint8_t SpawnSource);
    // A container's toss of its Step-th of NumSteps pickups, the build's own (12.30 CL-12624643 exec 0xffff800920e46150,
    // body 0xffff8009203FB720): the items fan out in columns across LootTossConeHalfAngle (one column per 18 degrees,
    // alternating sides of LootTossDirection turned with the container) and rows whose speed runs from 0.7 to 1.0 of
    // LootTossSpeed; the pickup's toss (0xffff80092053F9C0) sets its movement's velocity, bTossedFromContainer and
    // bForceHidePickupMinimapIndicator, and leaves bCombinePickupsWhenTossCompletes off. In 12.21 and 12.30; not in 9.30
    // and older (the builds between aren't on hand). Whether the build has it, looked up once.
    static bool HasTossPickupFromContainer();
    static void TossPickupFromContainer(UObject* WorldContextObject, AActor* Container, AFortPickup* Pickup, int32_t NumSteps, int32_t Step, float LootTossConeHalfAngle, const FRotator& LootTossDirection, float LootTossSpeed, bool bForceHidePickupMinimapIndicator);
    // Instanced loot (Save the World): LootTierGroup rolled for each of RelevantPlayers, dropped as pickups only that
    // player sees and may take (the pickup's OptionalOwnerID). DropInstancedLoot drops from PawnContext's location;
    // DropInstancedLootAtLocation from DropLocation, with SourceTypeFlag (EFortPickupSourceTypeFlag). 12.21 (CL-12353830)
    // strips both: their execs (0x...5FF28620, 0x...5FF28800) end in the shared empty-TArray stub (0x...5DDDC700).
    static TArray<AFortPickup*> DropInstancedLoot(AFortPawn* PawnContext, FName LootTierGroup, const TArray<AFortPlayerController*>& RelevantPlayers, bool bAllowCombining);
    static TArray<AFortPickup*> DropInstancedLootAtLocation(UObject* WorldContextObject, FName LootTierGroup, const TArray<AFortPlayerController*>& RelevantPlayers, bool bAllowCombining, const FVector& DropLocation, uint8_t SourceTypeFlag);
    static bool PickLootDrops(TStructArray<FFortItemEntry>& OutLootToDrop, FName TierGroupName, int32_t WorldLevel, int32_t ForcedLootTier);
    // The game's own GetSafeZoneLocation (6.30 0xFA82D0, in the build): the Battle Royale game mode's SafeZoneLocations
    // entry for SafeZoneIndex, the centre the storm's circle of that phase closes on. False outside Battle Royale, before
    // the storm has picked them, for an index it hasn't, and on builds without the function.
    static bool GetSafeZoneLocation(UObject* WorldContextObject, int32_t SafeZoneIndex, FVector& OutLocation);
    // The game's environment damage on DamageTargetActor (13.00 exec 0x2DC7650 -> 0x233D0C0 -> 0x1A13760), from the game state's
    // GlobalEnvironmentAbilityActor (the game state has no ability system of its own): EnvironmentDamageGE with
    // "EnvironmentDamage" set by the caller, EnvironmentDamageTemplateGE when null. False where the build has no such function.
    static bool ApplyGlobalEnvironmentDamageToActor(AActor* DamageTargetActor, float EnvironmentDamage, UClass* EnvironmentDamageGE);
    // 5.0 (UE 4.21) added WorldContextObject as the first parameter; its exec passes it to the native first.
    static bool PickLootDrops(UObject* WorldContextObject, TStructArray<FFortItemEntry>& OutLootToDrop, FName TierGroupName, int32_t WorldLevel, int32_t ForcedLootTier);
    // 7.x: PickLootDrops whose package rows NamedWeightsMap reweighs by their NamedWeightMult (7.10's exec, 0x15E0530,
    // passes rcx = WorldContextObject, rdx = OutLootToDrop, r8 = TierGroupName, r9d = WorldLevel, then NamedWeightsMap and
    // ForcedLootTier on the stack).
    static bool PickLootDropsWithNamedWeights(UObject* WorldContextObject, TStructArray<FFortItemEntry>& OutLootToDrop, FName TierGroupName, int32_t WorldLevel, const TMap<FName, float>& NamedWeightsMap, int32_t ForcedLootTier);
    static bool PickLootTierKeyAndLootTierFromTierGroup(FName& OutLootTierKey, int32_t& OutLootTier, FName TierGroupName, int32_t WorldLevel, int32_t ForcedLootTier, const FGameplayTagContainer& ContextTags);
    // EffectContainer (an FFortGameplayEffectContainer) made into OutSpec (an FFortGameplayEffectContainerSpec's storage)
    // for AbilityComp at GameplayEffectLevel, as an ability makes its own (1.11 0x6346C0 hands it to the container's
    // 0x2BE8F0): its target selection and cues, and a spec of each of its effects in a context of the ability system's.
    // False where the build has no such function.
    static bool MakeGameplayEffectContainerSpecFromAbilityComponent(const void* EffectContainer, UAbilitySystemComponent* AbilityComp, int32_t GameplayEffectLevel, void* OutSpec);
    // An actor of BGAClass on its Instigator's team (intact). Server only: null unless Instigator has authority.
    static ABuildingGameplayActor* SpawnBuildingGameplayActor(UClass* BGAClass, const FTransform& Transform, AActor* Instigator);
    // A projectile of ProjectileClass for RequestedBy, from SpawnLocation along SpawnDirection (1.11 0x63E6A0, which
    // AFortWeaponRanged::SpawnProjectile, 0x9C20A0, calls for a player's shot with the weapon as RequestedBy). Server
    // only: it spawns nothing unless RequestedBy has authority. The projectile's owner is RequestedBy and its Instigator
    // RequestedBy's; it keeps the two specs (FFortGameplayEffectContainerSpec, either may be null for none) to apply where
    // it hits and where it explodes. bUseDefaultPhysics: the projectile's own speed, else InitialSpeed. Null where the
    // build has no such function or nothing spawned.
    static AActor* SpawnProjectile(UClass* ProjectileClass, AActor* RequestedBy, const FVector& SpawnLocation, const FRotator& SpawnRotation, const FRotator& SpawnDirection,
        const void* EffectContainerSpecToApplyOnHit, const void* EffectContainerSpecToApplyOnExplode, bool bUseDefaultPhysics, AActor* HomingTarget, float InitialSpeed,
        float GravityScale, float ChargePercent);

    DECLARE_FUNCTION(execGetAIDirector);
    DECLARE_FUNCTION(execChangeTeam);
    DECLARE_FUNCTION(execGetAIGoalManager);
    DECLARE_FUNCTION(execGiveItemToInventoryOwner);
    DECLARE_FUNCTION(execAddRegenItemToInventoryOwner);
    DECLARE_FUNCTION(execK2_GiveItemToPlayer);
    DECLARE_FUNCTION(execK2_GiveItemToAllPlayers);
    DECLARE_FUNCTION(execK2_RemoveItemFromPlayer);
    DECLARE_FUNCTION(execK2_RemoveItemFromPlayerByGuid);
    DECLARE_FUNCTION(execK2_RemoveFortItemFromPlayer);
    DECLARE_FUNCTION(execK2_RemoveItemFromAllPlayers);
    DECLARE_FUNCTION(execK2_SpawnPickupInWorld);
    DECLARE_FUNCTION(execK2_SpawnPickupInWorldWithClass);
    DECLARE_FUNCTION(execK2_RemoveItemsFromPlayerByIntStateValue);
    DECLARE_FUNCTION(execPickLootDrops);
    DECLARE_FUNCTION(execPickLootDropsWithNamedWeights);
    DECLARE_FUNCTION(execK2_SpawnPickupInWorldWithLootTier);
    DECLARE_FUNCTION(execSpawnItemVariantPickupInWorld);
    DECLARE_FUNCTION(execK2_GiveBuildingResource);
    DECLARE_FUNCTION(execUpgradeAllWeaponsVerticalToRarity);
    DECLARE_FUNCTION(execSetExtendedSafeZoneInfo);
    DECLARE_FUNCTION(execDropInstancedLoot);
    DECLARE_FUNCTION(execDropInstancedLootAtLocation);

    static void HookNatives();
    // The pickup spawn natives and the mutators' calls to them, once, before the first map's actors begin play
    // (UWorld::ListenHK); HookNatives calls it too, for the worlds that don't listen through it.
    static void HookSpawnPickupNatives();
    // 9.20 on: ChangeTeam below, where the build's own is stripped.
    static void HookChangeTeam();

    // Moves a player (their controller or pawn) to NewTeam without a death: 9.30's Tag, whose mutator
    // (AFortAthenaMutator_Tag, CL-9380822 0x1336D80, 0x132AF90) makes its two teams with it, and Blueprints.
    static void ChangeTeam(AActor* PlayerToSwitch, AActor* Instigator, uint8_t NewTeam, const FGameplayTagContainer& ChangeTeamTags);

private:
    static bool HasForceRemoval();
    // 8.20 (CL-5625478) added GiveItemToInventoryOwner's ItemLevel.
    static bool HasItemLevel();
    // The folded native's callers (ABuildingItemCollectorActor's deposit): 3.2's native takes bForceRemoval, older ones
    // leave the register unset.
    static int32_t K2_RemoveItemFromPlayerHK(AFortPlayerController* PlayerController, UFortWorldItemDefinition* ItemDefinition, int32_t AmountToRemove, bool bForceRemoval);
    // The stripped native's callers (6.00's AFortPlayerControllerGameplay::StartGhostMode): the game's four parameters,
    // and from 8.20 ItemLevel (its StartGhostMode, 0x15B4F40, passes -1); older callers leave that stack slot unset.
    static void GiveItemToInventoryOwnerHK(TScriptInterface<IFortInventoryOwnerInterface> InventoryOwner, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToGive, bool bNotifyPlayer, int32_t ItemLevel);
};
