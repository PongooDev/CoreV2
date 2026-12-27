#pragma once

#include "Athena/FortAthenaAircraft.h"
#include "Containers/UnrealString.h"
#include "GameFramework/Actor.h"
#include "GameplayEffect.h"
#include "Math/Box.h"
#include "UObject/AssetPtr.h"

class ABuildingItemCollectorActor;
class AFortAthenaSupplyDrop;
class AVolume;
struct FRotator;
struct FVector;

// One storm circle of a match (AFortAthenaMapInfo::SafeZoneDefinitions, index: the game mode's SafeZonePhase): how long
// it holds before it shrinks, and how long it shrinks for (AthenaGameData's Default.SafeZone.NN.WaitTime and ShrinkTime
// rows, which a playlist's own game data replaces). From 7.40 (CL-5046157) the map info has one of these, SafeZoneDefinition,
// whose curves are read by circle: Count at level 0 is how many circles the match has, and Radius, WaitTime and the rest at
// level N are circle N's (8.40 0xF37510 fills RadiusCached and the other caches for levels 0 to Count - 1).
struct FFortSafeZoneDefinition
{
    DefineUnrealStruct(FFortSafeZoneDefinition, FortniteGame)
    DefineUStructProperty(FScalableFloat, Count)
    DefineUStructProperty(FScalableFloat, Radius)
    DefineUStructProperty(FScalableFloat, WaitTime)
    DefineUStructProperty(FScalableFloat, ShrinkTime)
    static bool IsAvailable() { return StaticStruct() && Member_Radius.IsAvailable() && Member_WaitTime.IsAvailable() && Member_ShrinkTime.IsAvailable(); }
    static bool HasCount() { return IsAvailable() && Member_Count.IsAvailable(); }
};

// One vehicle the map's spawners may spawn (AFortAthenaMapInfo::VehicleClassDetails, from 5.0) and how many of them a
// match keeps (AthenaGameData's Default.<Vehicle>.Min/MaxSpawnPercent rows, which a playlist's own game data replaces).
struct FVehicleClassDetails
{
    DefineUnrealStruct(FVehicleClassDetails, FortniteGame)
    DefineUProperty(TAssetSubclassOf<UClass>, VehicleClass)
private:
    // The class itself where the build holds no soft pointer yet (8 bytes on 5.41, 6.00 and 7.40).
    static inline Reflection::FMemberInfo Member_VehicleClassHard{ &StaticReflectionOwner, TEXT("VehicleClass"), sizeof(UClass*), Reflection::EMemberKind::Value };
public:
    UClass* GetVehicleClass() const { return Member_VehicleClassHard.IsAvailable() ? Reflection::AccessMember<UClass*>(this, Member_VehicleClassHard) : VehicleClass.Get(); }
    DefineUStructProperty(FScalableFloat, VehicleMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, VehicleMaxSpawnPercent)
    static bool IsAvailable() { return StaticStruct() && (Member_VehicleClassHard.IsAvailable() || Member_VehicleClass.IsAvailable()) && Member_VehicleMinSpawnPercent.IsAvailable() && Member_VehicleMaxSpawnPercent.IsAvailable(); }
};

// One kind of placed chest and how many of it a match keeps (AFortAthenaMapInfo::TreasureChestSpawnInfos, which replaces
// TreasureChestClass and its Min/MaxSpawnPercent; 12.21 and 12.30 have it).
struct FFortTreasureChestSpawnInfo
{
    DefineUnrealStruct(FFortTreasureChestSpawnInfo, FortniteGame)
    DefineUProperty(UClass*, TreasureChestClass)
    DefineUStructProperty(FScalableFloat, TreasureChestMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, TreasureChestMaxSpawnPercent)
    static bool IsAvailable() { return StaticStruct() && Member_TreasureChestClass.IsAvailable() && Member_TreasureChestMinSpawnPercent.IsAvailable() && Member_TreasureChestMaxSpawnPercent.IsAvailable(); }
};

// The same for the ammo boxes (AFortAthenaMapInfo::AmmoBoxSpawnInfos).
struct FFortAmmoBoxSpawnInfo
{
    DefineUnrealStruct(FFortAmmoBoxSpawnInfo, FortniteGame)
    DefineUProperty(UClass*, AmmoBoxClass)
    DefineUStructProperty(FScalableFloat, AmmoBoxMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, AmmoBoxMaxSpawnPercent)
    static bool IsAvailable() { return StaticStruct() && Member_AmmoBoxClass.IsAvailable() && Member_AmmoBoxMinSpawnPercent.IsAvailable() && Member_AmmoBoxMaxSpawnPercent.IsAvailable(); }
};

// Battle Royale's map settings (from 1.7.2; DefaultMapInfo_C, placed in Athena_Terrain). AFortGameModeAthena's own
// FinishWorldInitialization (1.7.2 0x3CF860) finds it and sets AFortGameStateAthena::MapInfo.
class AFortAthenaMapInfo : public AActor
{
    DefineUnrealClass(AFortAthenaMapInfo, FortniteGame)

public:
    // The match's aircraft paths, one or one per team.
    DefineUStructArrayProperty(FAircraftFlightInfo, FlightInfos)
    static bool HasFlightInfos() { return Member_FlightInfos.IsAvailable() && FAircraftFlightInfo::StaticStruct(); }
    // How near the first path passes to Point and how far from it the drop starts and ends, in metres (for the log).
    FString DescribeFlightPath(const FVector& Point) const;

    // How many of the map's placed chests and ammo boxes a match keeps (AthenaGameData's Default.TreasureChest.* and
    // Default.AmmoBox.* rows). The 21.40 PDB still has them, as FFortTreasureChestSpawnInfo and FFortAmmoBoxSpawnInfo.
    DefineUProperty(UClass*, TreasureChestClass)
    DefineUStructProperty(FScalableFloat, TreasureChestMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, TreasureChestMaxSpawnPercent)
    DefineUProperty(UClass*, AmmoBoxClass)
    DefineUStructProperty(FScalableFloat, AmmoBoxMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, AmmoBoxMaxSpawnPercent)
    // The same for the chests and ammo boxes of the match's Hot Spots (9.10 on; Default.TreasureChest.GoldenPoi.* and
    // Default.AmmoBox.GoldenPoi.*).
    DefineUStructProperty(FScalableFloat, GoldenPoiTreasureChestMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, GoldenPoiTreasureChestMaxSpawnPercent)
    DefineUStructProperty(FScalableFloat, GoldenPoiAmmoBoxMinSpawnPercent)
    DefineUStructProperty(FScalableFloat, GoldenPoiAmmoBoxMaxSpawnPercent)
    static bool HasGoldenPoiSpawnPercents()
    {
        return Member_GoldenPoiTreasureChestMinSpawnPercent.IsAvailable() && Member_GoldenPoiTreasureChestMaxSpawnPercent.IsAvailable()
            && Member_GoldenPoiAmmoBoxMinSpawnPercent.IsAvailable() && Member_GoldenPoiAmmoBoxMaxSpawnPercent.IsAvailable();
    }
    // The Supply Llama (from 3.3; AthenaSupplyDrop_Llama_C) and how many a match has (AthenaGameData's
    // Default.Llamas.QuantityMin and QuantityMax rows).
    DefineUProperty(UClass*, LlamaClass)
    DefineUStructProperty(FScalableFloat, LlamaQuantityMin)
    DefineUStructProperty(FScalableFloat, LlamaQuantityMax)
    // The vending machine (from 3.5; B_Athena_VendingMachine_C) and the weights of its rarities (AthenaGameData's
    // Default.VendingMachine.RarityWeights, levels 0 to 5: 75 for no machine, then 10 Common, 20 Uncommon, 20 Rare, 7.5
    // Epic and 5 Legendary).
    DefineUProperty(UClass*, VendingMachineClass)
    DefineUStructProperty(FScalableFloat, VendingMachineRarityCount)
    static bool HasVendingMachines() { return Member_VendingMachineClass.IsAvailable() && Member_VendingMachineRarityCount.IsAvailable(); }
    // The weapon upgrade bench (from 11.00; B_Athena_Wumba_C) and the chance that a placed one stands (AthenaGameData's
    // Default.Wumba.SpawnChance: 1 from 12.61 to 14.10, 0 in the game data of 13.30's Unvaulted, Snipers, Blitz, One Shot,
    // High Explosives, Solid Gold and others, and 0 in every table of 15.00 and 15.10).
    DefineUProperty(UClass*, WeaponUpgradeMachineClass)
    DefineUStructProperty(FScalableFloat, WeaponUpgradeMachineSpawnChance)
    static bool HasWeaponUpgradeMachines() { return Member_WeaponUpgradeMachineClass.IsAvailable() && Member_WeaponUpgradeMachineSpawnChance.IsAvailable(); }
    // The heights a supply drop's ground trace runs between (AthenaGameData's Default.SupplyDrop.MinPlacementHeight and
    // MaxPlacementHeight rows), which the "SPAWNLLAMA" command passes to SpawnSupplyDropAtLocation from 3.6 (Max as
    // TraceStartZ, Min as TraceEndZ).
    DefineUStructProperty(FScalableFloat, SupplyDropMinPlacementHeight)
    DefineUStructProperty(FScalableFloat, SupplyDropMaxPlacementHeight)
    static bool HasSupplyDropPlacementHeights() { return Member_SupplyDropMinPlacementHeight.IsAvailable() && Member_SupplyDropMaxPlacementHeight.IsAvailable(); }
    // The match's storm circles, and how long after the safe zones start the first one comes (AthenaGameData's
    // Default.SafeZone.StartDelay).
    DefineUStructArrayProperty(FFortSafeZoneDefinition, SafeZoneDefinitions)
    DefineUStructProperty(FScalableFloat, SafeZoneStartDelay)
    static bool HasSafeZoneStartDelay() { return Member_SafeZoneStartDelay.IsAvailable(); }
    static bool HasSafeZoneDefinitions() { return Member_SafeZoneDefinitions.IsAvailable() && FFortSafeZoneDefinition::IsAvailable(); }
    // 7.40+: the one definition whose curve levels are the circles (8.20 to 8.40 +0x538).
    DefineUStructProperty(FFortSafeZoneDefinition, SafeZoneDefinition)
    static bool HasSafeZoneDefinition() { return Member_SafeZoneDefinition.IsAvailable() && FFortSafeZoneDefinition::HasCount(); }
    // Where the bus may drop players: the island, which PickSupplyDropLocation keeps its points in.
    DefineUProperty(FBox2D, AircraftDropZone)
    DefineUProperty(AVolume*, AircraftDropVolume)
    // How high the bus flies over the map info (AthenaGameData's Default.Aircraft.Height row, which a playlist's own game
    // data replaces from 1.11).
    DefineUStructProperty(FScalableFloat, AircraftHeight)
    static bool HasAircraftHeight() { return Member_AircraftHeight.IsAvailable(); }
    // Under it a skydiving pawn looks for the ground to open its parachute (AFortPlayerPawnAthena::Tick).
    DefineUStructProperty(FScalableFloat, SkydivingScanForImpactWorldZ)
    static bool HasSkydivingScanForImpactWorldZ() { return Member_SkydivingScanForImpactWorldZ.IsAvailable(); }
    // The vehicles the map's spawners may spawn, with their spawn percents.
    DefineUStructArrayProperty(FVehicleClassDetails, VehicleClassDetails)
    static bool HasVehicleClassDetails() { return Member_VehicleClassDetails.IsAvailable() && FVehicleClassDetails::IsAvailable(); }

    static bool HasTreasureChestSpawnPercent() { return Member_TreasureChestClass.IsAvailable() && Member_TreasureChestMinSpawnPercent.IsAvailable() && Member_TreasureChestMaxSpawnPercent.IsAvailable(); }
    // The later layout: one entry per kind of chest or ammo box (12.30: Tiered_Chest_Athena, the two faction chests,
    // Tiered_Ammo_Athena).
    DefineUStructArrayProperty(FFortTreasureChestSpawnInfo, TreasureChestSpawnInfos)
    DefineUStructArrayProperty(FFortAmmoBoxSpawnInfo, AmmoBoxSpawnInfos)
    static bool HasTreasureChestSpawnInfos() { return Member_TreasureChestSpawnInfos.IsAvailable() && FFortTreasureChestSpawnInfo::IsAvailable(); }
    static bool HasAmmoBoxSpawnInfos() { return Member_AmmoBoxSpawnInfos.IsAvailable() && FFortAmmoBoxSpawnInfo::IsAvailable(); }
    static bool HasAmmoBoxSpawnPercent() { return Member_AmmoBoxClass.IsAvailable() && Member_AmmoBoxMinSpawnPercent.IsAvailable() && Member_AmmoBoxMaxSpawnPercent.IsAvailable(); }
    // Whether the build has Supply Llamas (3.3 on) and the native code that places them (Finder::ResolveSupplyDropSpawnLive).
    static bool HasLlamas();
    // Core's name. The trace type Apollo's water bodies (AWaterBody: the sea, lakes and rivers) block:
    // UWaterRuntimeSettings' CollisionChannelForWaterTraces (13.00 ECC_GameTraceChannel15, FCC_Trace_WaterVolume).
    // TraceTypeQuery_MAX on a build without the Water plugin.
    static uint8_t GetWaterTraceType();

    // The height the bus flies at in the world: AFortAthenaMapInfo::InitializeFlightPath (4.5 0xA3F020) starts every
    // aircraft path at the map info's own location's Z plus AircraftHeight at level 0. The game works it out inline; the
    // name is Core's. -1 where the build has no AircraftHeight.
    float GetAircraftFlightHeight();
    // A random point within Radius of Center (at its height) inside AircraftDropVolume, or Center when 1000 tries find none.
    FVector PickSupplyDropLocation(const FVector& Center, float Radius);
    // Spawns a SupplyDropClass on the ground under Location (AFortAthenaSupplyDrop::FindGroundLocationAt). From 3.6 its
    // ground trace runs from TraceStartZ down to TraceEndZ (the drop stays at TraceEndZ when it hits nothing); before,
    // FindGroundLocationAt read the heights from the map info and the two are ignored.
    AFortAthenaSupplyDrop* SpawnSupplyDropAtLocation(const FVector& Location, const FRotator& Rotation, UClass* SupplyDropClass, float TraceStartZ, float TraceEndZ);
    // Spawns the match's Supply Llamas at random points of the island (from 3.3; stripped, Core supplies its body).
    void SpawnLlamas();
    // Rolls a rarity for each of the map's placed vending machines from VendingMachineRarityCount: no machine (it is
    // destroyed), or Common to Legendary, which sets its StartingGoalLevel (prices 100 to 500 a material, its colour) and
    // the loot tier of the three items it sells (from 3.5; the server step is stripped, Core supplies it). Epic's name and
    // signature (21.40 0x148F47430, a 3-byte stub in the client): AFortGameModeAthena::UpdateLootForBuildingContainers
    // calls it once the playlist's tables are applied. Each machine's own part is the virtual
    // ABuildingItemCollectorActor::AthenaPostApplyPlaylistDataTables (21.40 0x1495640E0, also a stub), which the
    // collector's BeginPlay also calls when the Athena game state's tables flag is set (21.40 +0x11C0), just before
    // FinishItemSelectionSetup (slot 0xB88, two before FinishItemSelectionSetup's 0xB98; 12.61 0xA70, 12.00 0xA58, both
    // nullsub). Core keeps the roll here and the late machines' in SetUpLateVendingMachine, without swapping that slot:
    // it can't be found before 11.x (7.40's BeginPlay, 0xFFFF8009E1241A40, has no game state check or call; 10.40's,
    // 0xFFFF800893D53E80, casts the game state and the call is compiled out), and BeginPlay's gate is the game state's
    // flag (not written by 12.61's surviving ApplyPlaylistDataTables, 0xFFFF80099A953D60), not the match's playlist the
    // machines wait for (#291).
    void UpdateVendingMachines() const;
    // A vending machine that begins play after the world's machines were set up (a Playground playset's, streamed in with
    // its level): its rarity rolled from the same weights (never none: it stays) and what it sells. Nothing before then.
    // Where the weights give no rarity at all (11.00's Chapter 2: every placed machine rolls none), it is destroyed too.
    static void SetUpLateVendingMachine(ABuildingItemCollectorActor* Machine);
    // The base values of the spawn rows a playlist can set to 0, read once per process before the first playlist's game
    // data is copied over AthenaGameData (AFortGameModeAthena::ApplyPlaylistDataTablesOnce).
    void TakeBaseSpawnRows() const;
    // SpawnValue's row as TakeBaseSpawnRows found it; -1 when it wasn't there.
    static float GetBaseSpawnValue(const FScalableFloat& SpawnValue);
    // Whether SpawnValue is 0 because the match's playlist made it 0: its row is there and the base value is above 0. A
    // missing row or a base of 0 says nothing about the playlist, so what it is for stays.
    static bool IsZeroedByPlaylist(const FScalableFloat& SpawnValue);
    // Whether the match's playlist took every chest and ammo box off the map (13.40's Knockout: Shuffle). Core's.
    bool IsLootingOff() const;
    // Rolls WeaponUpgradeMachineSpawnChance for each of the map's placed upgrade benches; one that doesn't stand is
    // destroyed. Core's name: no client build reads the two members but by reflection. Best guess at Epic's moment: with
    // the vending machines, once the match's playlist's tables are applied.
    void UpdateWeaponUpgradeMachines() const;
    // The same for a bench that begins play after them (Apollo's streamed levels). Nothing before then.
    static void RollLateWeaponUpgradeMachine(ABuildingItemCollectorActor* Machine);

private:
    // Whether any of Common to Legendary (levels 1 to 5) has a weight.
    bool HasVendingMachineRarity() const;
};
