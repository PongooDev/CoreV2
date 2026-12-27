#pragma once

#include "Building/BuildingActor.h"
#include "Engine/DataTable.h"
#include "GameplayEffect.h"
#include "Items/FortItem.h"
#include "Items/FortSchematicItem.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"

#include <cstdint>

class AFortPawn;
class AFortPickup;
class AFortPlayerController;
class UFortItemDefinition;
class UFortVehicleItemDefinition;
class UFortWeaponItemDefinition;
class UFortWorldItemDefinition;
struct FTransform;

// One of a collector's inputs: the item it takes, how many (InputCount at the collector's StartingGoalLevel, 3.5.1
// 0xA8D970), and what it gives for them. Epic spelled it FColletorUnitInfo up to 6.02 and corrected it in 6.10
// (CL-4480234).
struct FCollectorUnitInfo
{
    DefineRenamedUnrealStruct(FCollectorUnitInfo, FColletorUnitInfo, FortniteGame)

public:
    DefineUProperty(UFortWorldItemDefinition*, InputItem)
    DefineUStructProperty(FScalableFloat, InputCount)
    DefineBitfieldUProperty(bUseDefinedOutputItem)
    DefineUProperty(UFortWorldItemDefinition*, OutputItem)
    // Transient, replicated with ItemCollections: the client's screen shows the first entry's icon (0xAAB680).
    DefineUStructArrayProperty(FFortItemEntry, OutputItemEntry)
    DefineUProperty(FName, OverrideOutputItemLootTierGroupName)
};

// FPrimaryAssetId's layout: the asset's primary type (FPrimaryAssetType, its one FName) and its name.
struct FItemCollectorPrimaryAssetId
{
    FName PrimaryAssetType;
    FName PrimaryAssetName;
};

// A row of a collector's OverrideItemsTable (6.20's Playground: ItemCollectorItems_ChallengeGames_01 to _05,
// _SpikeArena_01 to _03...): an item, by its primary asset id, and how many.
struct FItemCollectorOverrideItemRow
{
    DefineUnrealStruct(FItemCollectorOverrideItemRow, FortniteGame)

public:
    DefineUProperty(FItemCollectorPrimaryAssetId, ItemPrimaryAssetId)
    DefineUProperty(int32_t, Quantity)
};

// A row of the table a collector's ItemCollectorHandle names (6.20's Playground ItemCollectorData): with
// bOverrideLootRules its inputs sell OverrideItemsTable's items instead of a loot roll, with bUseOverrideRarity it has
// OverrideRarity (EFortRarity: Handmade, Common, to Fine, Legendary), and OverrideGoal is its price (GetDepositGoal).
struct FItemCollectorRow
{
    DefineUnrealStruct(FItemCollectorRow, FortniteGame)

public:
    DefineUProperty(UDataTable*, OverrideItemsTable)
    DefineUProperty(uint8_t, OverrideRarity)
    DefineUProperty(int32_t, bOverrideLootRules)
    DefineUProperty(int32_t, bUseOverrideRarity)
};

// A building that takes items for others (from 3.0; ABuildingGameplayActor): Save the World's BluGlo pylons, and from 3.5
// Battle Royale's vending machines (B_Athena_VendingMachine_C: wood, stone and metal, FreeForAll, Loot_AthenaVending).
// Its own code is in the client: BeginPlay picks an input and starts cycling them (3.5.1 0xA84B40, every
// ActiveItemRotationTime), a melee hit cycles at once (0xA98C10), and its IFortInteractInterface::ServerOnAttemptInteract
// (0xAA1F00) takes the input (UFortKismetLibrary::K2_RemoveItemFromPlayer) and checks the goal (CheckDepositGoalReached,
// 0xA866C0), which then waits DespensingDelayTime to give the output. That last step, GrantOutput, is stripped.
class ABuildingItemCollectorActor : public ABuildingActor
{
    DefineUnrealClass(ABuildingItemCollectorActor, FortniteGame)

public:
    DefineUProperty(uint8_t, ItemCollectorBehavior)
    DefineUProperty(FName, DefaultItemLootTierGroupName)
    DefineUStructArrayProperty(FCollectorUnitInfo, ItemCollections)
    DefineUProperty(UFortWorldItemDefinition*, ActiveInputItem)
    DefineUProperty(FVector, LootSpawnLocation)
    DefineUProperty(FRotator, LootTossDirection)
    DefineUProperty(float, LootTossConeHalfAngle)
    DefineUProperty(float, LootTossSpeed)
    DefineUProperty(bool, bTossOnGround)
    // Set on Party Royale's machines (14.00's B_Papaya_VendingMachine), off on B_Athena_VendingMachine: a weapon comes with
    // ammo of its own, and a player who carries that weapon already gets the ammo alone (best guess, see GrantOutput).
    DefineBitfieldUProperty(bSpawnAmmoOnlyWhenCarryingWeapon)
    DefineBitfieldUProperty(bPickupOwnedByLooter)
    bool IsPickupOwnedByLooter() const { return Member_bPickupOwnedByLooter.IsAvailable() && bPickupOwnedByLooter; }
    static bool HasSpawnAmmoOnlyWhenCarryingWeapon() { return Member_bSpawnAmmoOnlyWhenCarryingWeapon.IsAvailable(); }
    // Replicated: the inputs' InputCount level, and a vending machine's rarity (its screen and lights: StartingSeedValue
    // of UpdateCollectorsActiveItem, 0 Common to 4 Legendary). BeginPlay sets it to 0 (0xA84BEA); nothing else does.
    DefineUProperty(int32_t, StartingGoalLevel)
    // From 6.20: the collector's row of an ItemCollectorRow table (Playground's machines: ItemCollectorData).
    DefineUStructProperty(FDataTableRowHandle, ItemCollectorHandle)
    // From 3.0: a placed collector's own items (a Playground shooting gallery's machines), one per input, sold for
    // OverrideGoal when bUseInstanceLootValueOverrides is set (GetDepositGoal, 6.21 0xD5D9D0, reads the goal after the
    // ItemCollectorHandle row's).
    DefineUProperty(bool, bUseInstanceLootValueOverrides)
    DefineUStructArrayProperty(FFortItemQuantityPair, OverrideOutputItems)
    static bool HasInstanceOverrideItems() { return Member_bUseInstanceLootValueOverrides.IsAvailable() && Member_OverrideOutputItems.IsAvailable(); }
    // Broadcast in place of the pickups when a Blueprint binds it, with (InteractingController, InputItem).
    DefineUProperty(FMulticastScriptDelegate, ManualOutputOverride)
    // Epic's spelling. CheckDepositGoalReached gives the output after this time, or at once when it is 0.
    DefineUProperty(float, DespensingDelayTime)
    // From 8.20: broadcast for each pickup the collector gives. B_Athena_VendingMachine binds PickupSpawned_Bind to it,
    // which counts the pickups and, at MaxItemsToSpawn (Default.VendingMachine.MaxItemsToDrop, 1), plays DoVendDeath and
    // destroys the machine.
    DefineUProperty(FMulticastScriptDelegate, PickupSpawned)
    // 12.50+: broadcast with the vehicle the collector spawns for a UFortVehicleItemDefinition output (Party Royale's
    // B_Papaya_VendingMachine_VehicleSpawner binds OnVehicleSpawned: auto destroy and its spawned-count cap).
    DefineUProperty(FMulticastScriptDelegate, VehicleSpawned)
    // 12.50+: sets the unreflected LootSpawnWorldTransformOverride and bUseLootSpawnWorldTransformOverride (12.50
    // 0xFFFF800924B45170: +0x8B0, +0x8E0), the 16-aligned transform right after LootSpawnLocation and the flag after it,
    // as in 21.40. B_Papaya_VendingMachine's BeginPlay sets it to its LootSpawnTransform on the root's world transform.
    DefineUFunction(SetLootSpawnWorldTransformOverride)

    static bool HasOutputItems() { return Member_ItemCollections.IsAvailable() && Member_StartingGoalLevel.IsAvailable() && FCollectorUnitInfo::StaticStruct(); }
    // ItemSelectionHandle (21.40's name, unreflected): the FDelegateHandle that leads the collector's members, 0x20 before
    // ItemCollectorBehavior (6.21 +0x740). -1 without the 6.20+ members.
    static int32_t ItemSelectionHandleOffset() { return Member_ItemCollectorHandle.IsAvailable() && Member_ItemCollectorBehavior.IsAvailable() ? Member_ItemCollectorBehavior.GetOffsetChecked() - 0x20 : -1; }
    // The collector's ItemCollectorHandle row, or null (no handle on this build, or none set).
    const FItemCollectorRow* GetItemCollectorRow() const;

    // 21.40's name (11.00+ a virtual FinishItemSelectionSetup calls), server only: rolls each input's OutputItemEntry from the rarity's loot tier group where the tables
    // have one, else its own (the input's OverrideOutputItemLootTierGroupName, else DefaultItemLootTierGroupName) at the
    // StartingGoalLevel loot tier, so the three inputs of a vending machine sell three items of its rarity. From 6.20 a
    // collector whose ItemCollectorHandle row overrides the loot sells that row's items instead, and one with
    // bUseInstanceLootValueOverrides its own OverrideOutputItems.
    void FillOutRandomLoot();
    // 21.40's name, server only: what the collector gives a player who reached the goal of InputItem's input, as
    // pickups out of its front (LootSpawnLocation, LootTossDirection), or from 12.50 a vehicle for a vehicle item.
    void GrantOutput(AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem);

    // The timer delegate CheckDepositGoalReached sets (its lambda: the collector, the controller and the input, all
    // weak) is left with no GrantOutput call; its instance's Execute and ExecuteIfSafe slots become Core's (11.00+:
    // Execute calls the virtual GrantOutput, whose stripped slot becomes Core's instead). And from
    // 6.20, BeginPlay's call of FinishItemSelectionSetup (the client half the builds keep) goes through
    // FinishItemSelectionSetupHK, for the collectors that begin play after the match's machines were set up.
    static void HookVTables();
    // Save the World: the BluGlo pylons' output (ManualOutputOverride): GrantOutput's slot from 11.00, before it the two
    // branches of CheckDepositGoalReached.
    static void HookCampaignVTables();

private:
    // LootSpawnWorldTransformOverride when bUseLootSpawnWorldTransformOverride is set, else null (12.50+; both
    // unreflected, read after LootSpawnLocation as SetLootSpawnWorldTransformOverride lays them out).
    const FTransform* GetLootSpawnWorldTransformOverride() const;
    // GrantOutput's vehicle branch (12.50+): VehicleItem's VehicleActorClass spawned at SpawnTransform, then
    // VehicleSpawned broadcast with it. Core's name: the server code isn't in any client build.
    bool SpawnVehicleOutput(UFortVehicleItemDefinition* VehicleItem, const FTransform& SpawnTransform);
    // GrantOutput's ammo for a weapon (bSpawnAmmoOnlyWhenCarryingWeapon), null for one without ammo of its own (a
    // grenade, a fishing rod) or none to spawn. 21.40's (0x149591B90), which works Location out itself.
    AFortPickup* SpawnAmmoForWeapon(AFortPlayerController* LootingController, AFortPawn* PlayerPawn, const UFortWeaponItemDefinition* WeaponItemDefinition, const FVector& Location);
    // A collector beginning play once the playlist's tables are applied (a Playground playset's, streamed with its level):
    // the build's FinishItemSelectionSetup, then the server half (AFortAthenaMapInfo::SetUpLateVendingMachine).
    static void FinishItemSelectionSetupHK(ABuildingItemCollectorActor* This);
    // 11.00+: GrantOutput's stripped virtual slot.
    static void GrantOutputHK(ABuildingItemCollectorActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem);
    // Before 11.00: the output timer's stripped Execute and ExecuteIfSafe, and the undelayed output.
    static void HookGrantOutputTimer();
    static inline void (*OnReachedDepositGoalOG)(ABuildingItemCollectorActor*, AFortPlayerController*, UFortWorldItemDefinition*) = nullptr;
    static void OnReachedDepositGoalCall(ABuildingItemCollectorActor* This, AFortPlayerController* PlayerController, UFortWorldItemDefinition* InputItem);
    static void GrantOutputDelegateExecuteHK(void* DelegateInstance);
    static bool GrantOutputDelegateExecuteIfSafeHK(void* DelegateInstance);
};
