#include "pch.h"
#include "Athena/FortAthenaMapInfo.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Building/BuildingItemCollectorActor.h"
#include "Conversation/FortConversationTaskNode.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Volume.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Natives.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cmath>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// The world whose placed vending machines UpdateVendingMachines set up: the machines it brings in later get theirs as
// they begin play (SetUpLateVendingMachine).
static TWeakObjectPtr<UWorld> VendingWorld;
// The map info that did.
static TWeakObjectPtr<AFortAthenaMapInfo> VendingMapInfo;
// The map info whose world's placed upgrade benches UpdateWeaponUpgradeMachines rolled (RollLateWeaponUpgradeMachine).
static TWeakObjectPtr<AFortAthenaMapInfo> UpgradeMapInfo;
// The spawn rows' values before any playlist's game data (TakeBaseSpawnRows).
static TMap<FName, float> BaseSpawnRows;

bool AFortAthenaMapInfo::HasLlamas()
{
    return Member_LlamaClass.IsAvailable() && Member_LlamaQuantityMin.IsAvailable() && Member_LlamaQuantityMax.IsAvailable()
        && Finder::ResolveSupplyDropSpawnLive(Member_LlamaClass.GetOffsetChecked());
}

FString AFortAthenaMapInfo::DescribeFlightPath(const FVector& Point) const
{
    TStructArray<FAircraftFlightInfo>* const Paths = HasFlightInfos() ? &GetMember_FlightInfos() : nullptr;
    if (!Paths || Paths->Num() == 0)
    {
        return L"no path";
    }
    const FAircraftFlightInfo& Flight = (*Paths)[0];
    const FVector Start = Flight.FlightStartLocation;
    const FRotator Rotation = Flight.FlightStartRotation;
    const float Speed = Flight.FlightSpeed;
    const float Yaw = Rotation.Yaw * 3.14159265f / 180.0f;
    const FVector Direction(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0f);
    const auto DistanceAt = [&](float Seconds)
    {
        const float X = Start.X + Direction.X * Speed * Seconds - Point.X;
        const float Y = Start.Y + Direction.Y * Speed * Seconds - Point.Y;
        return FMath::Sqrt(X * X + Y * Y) / 100.0f;
    };
    const float FlightEnd = Flight.TimeTillFlightEnd;
    const float Along = Speed > 0.0f ? ((Point.X - Start.X) * Direction.X + (Point.Y - Start.Y) * Direction.Y) / Speed : 0.0f;
    const float Nearest = FMath::Clamp(Along, 0.0f, FMath::Max(FlightEnd, 0.0f));
    const float DropStart = Flight.TimeTillDropStart;
    const float DropEnd = Flight.TimeTillDropEnd;
    return FString::Printf(L"it starts at (%.0f, %.0f, %.0f) yaw %.0f and passes %.0f m away after %.0f s; the drop starts %.0f m away after %.0f s and ends %.0f m away after %.0f s", Start.X, Start.Y, Start.Z,
        static_cast<float>(Rotation.Yaw), DistanceAt(Nearest), Nearest, DistanceAt(DropStart), DropStart, DistanceAt(DropEnd), DropEnd);
}

float AFortAthenaMapInfo::GetAircraftFlightHeight()
{
    // 4.5 0xA3F020: "movaps xmm1, [RootComponent+190h]" (the map info's location), then GetValueAtLevel(&AircraftHeight,
    // 0) plus that location's Z is the height every FlightStartLocation gets.
    if (!HasAircraftHeight())
    {
        return -1.0f;
    }
    const FScalableFloat& Height = AircraftHeight;
    return GetTransform().GetLocation().Z + Height.GetValueAtLevel(0.0f);
}

FVector AFortAthenaMapInfo::PickSupplyDropLocation(const FVector& Center, float Radius)
{
    FVector Result = Center;
    if (Natives::AFortAthenaMapInfo_PickSupplyDropLocation)
    {
        // What the build's own supply drops pass (13.00 0x1D6181A): no trace for water, which IsOpenGround does itself.
        Natives::AFortAthenaMapInfo_PickSupplyDropLocation(this, &Result, Center, Radius, false, -1.0f, -1.0f);
    }
    return Result;
}

AFortAthenaSupplyDrop* AFortAthenaMapInfo::SpawnSupplyDropAtLocation(const FVector& Location, const FRotator& Rotation, UClass* SupplyDropClass, float TraceStartZ, float TraceEndZ)
{
    return Natives::AFortAthenaMapInfo_SpawnSupplyDropAtLocation ? Natives::AFortAthenaMapInfo_SpawnSupplyDropAtLocation(this, Location, Rotation, SupplyDropClass, TraceStartZ, TraceEndZ) : nullptr;
}

// The colliding bounds of the map's water (_WaterMeshBlueprintMaster_C: Loot Lake, the rivers and the sea). Its
// collision only overlaps, so the drops' ground trace goes through it to the bed below.
static TArray<FBox> FindWaterBounds(UWorld* World)
{
    TArray<FBox> Water;
    UClass* WaterClass = FindObject<UClass>(nullptr, L"/Game/Packages/DS_Fortnite_Terrain_NoLOD/Blueprints/_WaterMeshBlueprintMaster._WaterMeshBlueprintMaster_C");
    if (!WaterClass)
    {
        // Not a Chapter 1 map. Starting the iterator alone walks every object up to the first actor.
        return Water;
    }
    for (TObjectIterator<AActor> It; It; ++It)
    {
        AActor* Actor = *It;
        if (Actor->GetWorld() != World || Actor->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || !Actor->IsA(WaterClass))
        {
            continue;
        }
        FVector Origin;
        FVector Extent;
        Actor->GetActorBounds(true, Origin, Extent);
        if (Extent.X > 0.0f && Extent.Y > 0.0f)
        {
            Water.Emplace(Origin - Extent, Origin + Extent);
        }
    }
    return Water;
}

uint8_t AFortAthenaMapInfo::GetWaterTraceType()
{
    const UClass* const SettingsClass = FindObject<UClass>(nullptr, L"/Script/Water.WaterRuntimeSettings");
    const UProperty* const Channel = SettingsClass ? SettingsClass->FindPropertyByName(FName(L"CollisionChannelForWaterTraces", FNAME_Find)) : nullptr;
    const UCollisionProfile* const Profile = Channel ? UCollisionProfile::Get() : nullptr;
    return Profile ? Profile->ConvertToTraceType(*(reinterpret_cast<const uint8_t*>(SettingsClass->GetDefaultObject()) + Channel->GetOffset_ForInternal()))
        : UCollisionProfile::TraceTypeQuery_MAX;
}

// Whether the first thing a trace down from Location hits is the island's landscape, above the water: what the drop's
// ground trace would put the llama on. Not a tree top, a roof, Loot Lake's surface (BP_Athena_Water_C blocks) or a
// river's bed.
static bool IsOpenGround(UObject* WorldContextObject, const FVector& Location, UClass* LandscapeClass, const TArray<FBox>& Water, uint8_t WaterTraceType)
{
    FVector Ground;
    UObject* GroundActor = nullptr;
    UObject* GroundComponent = nullptr;
    if (!UKismetSystemLibrary::LineTraceSingle(WorldContextObject, Location, FVector(Location.X, Location.Y, Location.Z - 200000.0f), 0, false, false, Ground, GroundActor, GroundComponent)
        || !GroundActor || !GroundActor->IsA(LandscapeClass))
    {
        return false;
    }
    // A water body doesn't block the trace above, which goes on to its bed: 13.20 put half of its llamas on the sea's.
    FVector Surface;
    if (WaterTraceType != UCollisionProfile::TraceTypeQuery_MAX
        && UKismetSystemLibrary::LineTraceSingle(WorldContextObject, Location, FVector(Location.X, Location.Y, Location.Z - 200000.0f), WaterTraceType, false, false, Surface)
        && Surface.Z > Ground.Z + 1.0f)
    {
        return false;
    }
    return !Water.ContainsByPredicate([&Ground](const FBox& Body)
    {
        return Ground.X > Body.Min.X && Ground.X < Body.Max.X && Ground.Y > Body.Min.Y && Ground.Y < Body.Max.Y && Ground.Z < Body.Max.Z;
    });
}

void AFortAthenaMapInfo::SpawnLlamas()
{
#if WITH_SERVER_CODE
    // The Supply Llamas are new in 3.3, and this is stripped with the rest of the server-only code: no client build reads
    // LlamaQuantityMin or LlamaQuantityMax, and only AFortGameModeAthena's "SPAWNLLAMA" console command (3.3 0x9E8230)
    // spawns one. The llama itself is native and Blueprint (AthenaSupplyDrop_Llama_C, an AFortAthenaSupplyDrop):
    // searching it rolls Loot_AthenaLlama with UFortKismetLibrary::PickLootDrops and drops each item with SpawnPickup.
    //
    // Between LlamaQuantityMin and LlamaQuantityMax of LlamaClass (AthenaGameData's Default.Llamas rows, 3 and 3 on 3.3),
    // each at a random point of the island, on the ground, facing a random way. The quantity is rolled as 3.3's safe zone
    // supply drops roll theirs (0xA039C0: Min plus a random 0 to Max - Min), and each llama is placed as "SPAWNLLAMA"
    // places one: a random yaw and SpawnSupplyDropAtLocation, at a point PickSupplyDropLocation picked inside
    // AircraftDropVolume (SpawnSupplyDropAtLocation's FindGroundLocationAt reads the placement heights from this map info
    // up to 3.5; from 3.6 the command passes them).
    UClass* Llama = static_cast<UClass*>(LlamaClass);
    if (!Llama)
    {
        UE_LOG(LogFort, Log, TEXT("Battle Royale: the map info has no llama class, no Supply Llamas"));
        return;
    }

    const int32_t QuantityMin = static_cast<int32_t>(LlamaQuantityMin.GetValueAtLevel(0.0f));
    const int32_t QuantityMax = static_cast<int32_t>(LlamaQuantityMax.GetValueAtLevel(0.0f));
    const int32_t Range = QuantityMax - QuantityMin;
    const int32_t Quantity = QuantityMin + (Range + 1 > 0 ? FMath::Min(static_cast<int32_t>(FMath::FRand() * static_cast<float>(Range + 1)), Range) : 0);

    // The island: the drop volume's bounds (PickSupplyDropLocation keeps its points inside the volume), else the drop zone.
    FVector Center;
    float Radius = 0.0f;
    if (AVolume* DropVolume = AircraftDropVolume)
    {
        FVector Extent;
        DropVolume->GetActorBounds(false, Center, Extent);
        Radius = FMath::Max(Extent.X, Extent.Y);
    }
    else if (const FBox2D DropZone = AircraftDropZone; DropZone.bIsValid)
    {
        Center = FVector((DropZone.MinX + DropZone.MaxX) * 0.5f, (DropZone.MinY + DropZone.MaxY) * 0.5f, 0.0f);
        Radius = FMath::Max(DropZone.MaxX - DropZone.MinX, DropZone.MaxY - DropZone.MinY) * 0.5f;
    }
    if (Radius <= 0.0f)
    {
        UE_LOG(LogFort, Error, TEXT("Battle Royale: the map info has no drop volume or drop zone, no Supply Llamas"));
        return;
    }

    // Core's addition: Epic's placement isn't known, and a point PickSupplyDropLocation picks can be over a tree, a
    // building or water, where the ground trace puts the llama on a tree top, a roof or Loot Lake. Such a point is picked
    // again (up to 50 times; about half of the island's points are open ground).
    UClass* LandscapeClass = FindObject<UClass>(nullptr, L"/Script/Landscape.LandscapeProxy");
    const TArray<FBox> Water = FindWaterBounds(GetWorld());
    const uint8_t WaterTraceType = GetWaterTraceType();

    // From 3.6 "SPAWNLLAMA" passes the trace heights too: SupplyDropMaxPlacementHeight and SupplyDropMinPlacementHeight at
    // level 0 (4.2 0xA10BE8). Without them the trace ran between whatever was in xmm3 and on the stack, hit nothing and
    // left the llama at that height (#305).
    float TraceStartZ = 0.0f;
    float TraceEndZ = 0.0f;
    if (Natives::AFortAthenaMapInfo_SpawnSupplyDropAtLocationTakesHeights && Member_SupplyDropMaxPlacementHeight.IsAvailable() && Member_SupplyDropMinPlacementHeight.IsAvailable())
    {
        TraceStartZ = SupplyDropMaxPlacementHeight.GetValueAtLevel(0.0f);
        TraceEndZ = SupplyDropMinPlacementHeight.GetValueAtLevel(0.0f);
    }
    int32_t Spawned = 0;
    int32_t Repicked = 0;
    for (int32_t Index = 0; Index < Quantity; ++Index)
    {
        FVector Location = PickSupplyDropLocation(Center, Radius);
        for (int32_t Try = 0; LandscapeClass && Try < 50 && !IsOpenGround(this, Location, LandscapeClass, Water, WaterTraceType); ++Try, ++Repicked)
        {
            Location = PickSupplyDropLocation(Center, Radius);
        }
        const FRotator Rotation(0.0f, FMath::FRand() * 360.0f, 0.0f);
        AFortAthenaSupplyDrop* SupplyDrop = SpawnSupplyDropAtLocation(Location, Rotation, Llama, TraceStartZ, TraceEndZ);
        if (!SupplyDrop)
        {
            continue;
        }
        ++Spawned;
        const FVector Placed = SupplyDrop->GetTransform().GetLocation();
        UE_LOG(LogFort, Log, TEXT("Battle Royale: Supply Llama %s at (%.0f, %.0f, %.0f)"), *GetNameSafe(SupplyDrop), Placed.X, Placed.Y, Placed.Z);
    }
    UE_LOG(LogFort, Log, TEXT("Battle Royale: %d of %d Supply Llamas spawned (quantity %d-%d), %d points off open ground picked again%s%s"), Spawned, Quantity, QuantityMin, QuantityMax, Repicked,
        *(Natives::AFortAthenaMapInfo_SpawnSupplyDropAtLocationTakesHeights ? FString::Printf(L", traced from Z %.0f to %.0f", TraceStartZ, TraceEndZ) : FString()),
        WaterTraceType != UCollisionProfile::TraceTypeQuery_MAX ? L", kept out of the water bodies" : L"");
#endif
}

// The rarity roll (level 0 none, then Common to Legendary): level 1 to 5 when bMayBeNone is false. A row whose weights are
// all 0 (a playlist without machines) gives none, or Legendary when bMayBeNone is false.
static int32_t RollVendingMachineLevel(const AFortAthenaMapInfo* MapInfo, bool bMayBeNone);

void AFortAthenaMapInfo::UpdateVendingMachines() const
{
#if WITH_SERVER_CODE
    // The vending machines are placed in the map (B_Athena_VendingMachine_C). Their BeginPlay (3.5.1 0xA84B40) starts the
    // input cycle at StartingGoalLevel 0, and nothing sells: no rarity is rolled and no output picked, as the server step
    // that did both is gone (nothing in 3.5.1 reads VendingMachineClass or VendingMachineRarityCount but reflection).
    // 3.5's patch notes: each machine randomly picks a rarity, and everything it sells matches it.
    UClass* VendingMachine = HasVendingMachines() ? static_cast<UClass*>(VendingMachineClass) : nullptr;
    if (!VendingMachine || !ABuildingItemCollectorActor::HasOutputItems())
    {
        return;
    }

    UWorld* World = GetWorld();
    constexpr int32_t RarityCount = 5;
    int32_t Placed = 0;
    int32_t Destroyed = 0;
    int32_t ByRarity[RarityCount] = {};
    for (TObjectIterator<ABuildingItemCollectorActor> It; It; ++It)
    {
        ABuildingItemCollectorActor* Machine = *It;
        if (Machine->GetWorld() != World || Machine->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || !Machine->IsA(VendingMachine) || Machine->bDestroyed)
        {
            continue;
        }
        ++Placed;

        // A machine whose ItemCollectorHandle row gives its rarity (6.20's Playground) stands.
        const FItemCollectorRow* Row = Machine->GetItemCollectorRow();
        const int32_t Level = RollVendingMachineLevel(this, !Row || !Row->bUseOverrideRarity);
        if (Level == 0)
        {
            // ABuildingActor's K2_DestroyActor kills the building (bDestroyed, hidden; it replicates).
            Machine->K2_DestroyActor();
            ++Destroyed;
            continue;
        }

        Machine->StartingGoalLevel = Level - 1;
        Machine->FillOutRandomLoot();
        Machine->ForceNetUpdate();
        ++ByRarity[FMath::Clamp<int32_t>(Machine->StartingGoalLevel, 0, RarityCount - 1)];
    }
    VendingWorld = World;
    VendingMapInfo = TWeakObjectPtr<AFortAthenaMapInfo>(this);
    UE_LOG(LogFort, Log, TEXT("Battle Royale: %d of %d vending machines spawn (%d Common, %d Uncommon, %d Rare, %d Epic, %d Legendary), %d destroyed"),
        Placed - Destroyed, Placed, ByRarity[0], ByRarity[1], ByRarity[2], ByRarity[3], ByRarity[4], Destroyed);
#endif
}

static int32_t RollVendingMachineLevel(const AFortAthenaMapInfo* MapInfo, bool bMayBeNone)
{
    // The row's levels are the weights: level 0 no machine, level N rarity N - 1 (the inputs' cost rows have 5 levels).
    constexpr int32_t RarityCount = 5;
    float Weights[RarityCount + 1] = {};
    float TotalWeight = 0.0f;
    const FScalableFloat& RarityWeights = MapInfo->VendingMachineRarityCount;
    for (int32_t Level = bMayBeNone ? 0 : 1; Level <= RarityCount; ++Level)
    {
        Weights[Level] = FMath::Max(RarityWeights.GetValueAtLevel(static_cast<float>(Level)), 0.0f);
        TotalWeight += Weights[Level];
    }
    // A row of zero weights picks nothing, so no machine stands. That is how some playlists take the machines out of
    // their match: 6.30's Wild West (Playlist_WW_*) and Food Fight (AthenaCompositeGD_Barrier) set every level to 0,
    // where High Explosives keeps only level 0. Taken as the top rarity, every machine of those matches stood as a
    // Legendary one selling the playlist's untouched vending rows, normal shotguns among them (CoreV2 #216). A machine
    // that has to stand keeps the top rarity, as before.
    if (TotalWeight <= 0.0f)
    {
        return bMayBeNone ? 0 : RarityCount;
    }
    float Roll = FMath::FRand() * TotalWeight;
    for (int32_t Level = 0; Level < RarityCount; ++Level)
    {
        if (Roll < Weights[Level])
        {
            return Level;
        }
        Roll -= Weights[Level];
    }
    return RarityCount;
}

bool AFortAthenaMapInfo::HasVendingMachineRarity() const
{
    const FScalableFloat& RarityWeights = VendingMachineRarityCount;
    for (int32_t Level = 1; Level <= 5; ++Level)
    {
        if (RarityWeights.GetValueAtLevel(static_cast<float>(Level)) > 0.0f)
        {
            return true;
        }
    }
    return false;
}

void AFortAthenaMapInfo::SetUpLateVendingMachine(ABuildingItemCollectorActor* Machine)
{
#if WITH_SERVER_CODE
    // Only once the world's machines are set up: before that UpdateVendingMachines does this machine too.
    UWorld* World = Machine ? Machine->GetWorld() : nullptr;
    if (!World || VendingWorld.Get() != World || Machine->Role != ROLE_Authority || Machine->bDestroyed || !ABuildingItemCollectorActor::HasOutputItems())
    {
        return;
    }
    AFortAthenaMapInfo* const MapInfo = VendingMapInfo.Get();
    UClass* VendingMachine = MapInfo && HasVendingMachines() ? static_cast<UClass*>(MapInfo->VendingMachineClass) : nullptr;
    if (!VendingMachine || !Machine->IsA(VendingMachine))
    {
        return;
    }
    // 11.00 (CL-9603448): Chapter 2 has no vending machines; the placed ones all roll none (playlist 1083: "0 of 29
    // vending machines spawn, 29 destroyed"), and those in Apollo's streamed levels began play later and stood, never set
    // up (#840). A machine whose row gives its rarity stands, as in UpdateVendingMachines.
    const FItemCollectorRow* Row = Machine->GetItemCollectorRow();
    if ((!Row || !Row->bUseOverrideRarity) && !MapInfo->HasVendingMachineRarity())
    {
        Machine->K2_DestroyActor();
        UE_LOG(LogFort, Log, TEXT("Battle Royale: vending machine %s began play after the others were set up, and the weights give no rarity: destroyed"), *Machine->GetName());
        return;
    }
    Machine->StartingGoalLevel = RollVendingMachineLevel(MapInfo, false) - 1;
    Machine->FillOutRandomLoot();
    Machine->ForceNetUpdate();
    UE_LOG(LogFort, Log, TEXT("Battle Royale: vending machine %s began play after the others were set up (its level streamed in), rarity %d"), *Machine->GetName(),
        static_cast<int32_t>(Machine->StartingGoalLevel));
#endif
}

void AFortAthenaMapInfo::TakeBaseSpawnRows() const
{
    static bool bTaken = false;
    if (bTaken)
    {
        return;
    }
    bTaken = true;
    const auto Take = [](const FScalableFloat& SpawnValue)
    {
        const FCurveTableRowHandle& Row = SpawnValue.Curve;
        float RowValue = 0.0f;
        if (Row.Eval(0.0f, &RowValue, L"TakeBaseSpawnRows"))
        {
            BaseSpawnRows.FindOrAdd(static_cast<FName>(Row.RowName)) = SpawnValue.GetValueAtLevel(0.0f);
        }
    };
    if (HasWeaponUpgradeMachines())
    {
        Take(WeaponUpgradeMachineSpawnChance);
    }
    if (HasTreasureChestSpawnInfos())
    {
        const TStructArray<FFortTreasureChestSpawnInfo>& Infos = TreasureChestSpawnInfos;
        for (int32_t Index = 0; Index < Infos.Num(); ++Index)
        {
            Take(Infos[Index].TreasureChestMaxSpawnPercent);
        }
    }
    if (HasAmmoBoxSpawnInfos())
    {
        const TStructArray<FFortAmmoBoxSpawnInfo>& Infos = AmmoBoxSpawnInfos;
        for (int32_t Index = 0; Index < Infos.Num(); ++Index)
        {
            Take(Infos[Index].AmmoBoxMaxSpawnPercent);
        }
    }
}

float AFortAthenaMapInfo::GetBaseSpawnValue(const FScalableFloat& SpawnValue)
{
    const FCurveTableRowHandle& Row = SpawnValue.Curve;
    const float* const Base = BaseSpawnRows.Find(static_cast<FName>(Row.RowName));
    return Base ? *Base : -1.0f;
}

bool AFortAthenaMapInfo::IsZeroedByPlaylist(const FScalableFloat& SpawnValue)
{
    const FCurveTableRowHandle& Row = SpawnValue.Curve;
    float RowValue = 0.0f;
    return SpawnValue.GetValueAtLevel(0.0f) <= 0.0f && Row.Eval(0.0f, &RowValue, L"IsZeroedByPlaylist") && GetBaseSpawnValue(SpawnValue) > 0.0f;
}

bool AFortAthenaMapInfo::IsLootingOff() const
{
    if (!HasTreasureChestSpawnInfos() || !HasAmmoBoxSpawnInfos())
    {
        return false;
    }
    // Some kinds are 0 in the base data too, so one that the playlist zeroed is asked for.
    bool bChestsZeroed = false;
    const TStructArray<FFortTreasureChestSpawnInfo>& Chests = TreasureChestSpawnInfos;
    for (int32_t Index = 0; Index < Chests.Num(); ++Index)
    {
        const FScalableFloat& MaxPercent = Chests[Index].TreasureChestMaxSpawnPercent;
        if (MaxPercent.GetValueAtLevel(0.0f) > 0.0f)
        {
            return false;
        }
        bChestsZeroed = bChestsZeroed || IsZeroedByPlaylist(MaxPercent);
    }
    const TStructArray<FFortAmmoBoxSpawnInfo>& AmmoBoxes = AmmoBoxSpawnInfos;
    for (int32_t Index = 0; Index < AmmoBoxes.Num(); ++Index)
    {
        const FScalableFloat& MaxPercent = AmmoBoxes[Index].AmmoBoxMaxSpawnPercent;
        if (MaxPercent.GetValueAtLevel(0.0f) > 0.0f)
        {
            return false;
        }
    }
    return bChestsZeroed;
}

// One bench's roll of WeaponUpgradeMachineSpawnChance.
static bool ShouldSpawnWeaponUpgradeMachine(const AFortAthenaMapInfo* MapInfo)
{
    // A fraction (1 in 13.00's and 13.30's tables); over 1 it is read as a percent, as the ammo boxes' rows are.
    const FScalableFloat& SpawnChance = MapInfo->WeaponUpgradeMachineSpawnChance;
    const float Value = SpawnChance.GetValueAtLevel(0.0f);
    if (Value <= 0.0f)
    {
        // Where characters sell the upgrades (from 15.00) a row that reads 0 means no bench, in the base game data too:
        // AthenaGameData has 1 on 12.61 to 14.60 and 0 on 15.00 and 15.10, where no playlist's table raises it. Before
        // that only a playlist's 0 over a base above 0 counts, as the base value on 11.00 to 12.50 isn't known.
        const FCurveTableRowHandle& Row = SpawnChance.Curve;
        float RowValue = 0.0f;
        const bool bRetired = UFortConversationTaskNode_UpgradeItem::StaticClass() && Row.Eval(0.0f, &RowValue, L"ShouldSpawnWeaponUpgradeMachine");
        return !bRetired && !AFortAthenaMapInfo::IsZeroedByPlaylist(SpawnChance);
    }
    const float Chance = Value > 1.0f ? Value / 100.0f : Value;
    return Chance >= 1.0f || FMath::FRand() < Chance;
}

void AFortAthenaMapInfo::UpdateWeaponUpgradeMachines() const
{
#if WITH_SERVER_CODE
    UClass* UpgradeMachine = HasWeaponUpgradeMachines() ? static_cast<UClass*>(WeaponUpgradeMachineClass) : nullptr;
    if (!UpgradeMachine)
    {
        return;
    }
    UWorld* World = GetWorld();
    // The Creative hub's benches are the islands' own, placed by players.
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    const UFortPlaylistAthena* const Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
    if (Playlist && UFortPlaylistAthena::HasEnableCreativeMode() && Playlist->bEnableCreativeMode && !GameState->IsBattleLabModePlaylist())
    {
        return;
    }
    int32_t Placed = 0;
    int32_t Destroyed = 0;
    for (TObjectIterator<ABuildingItemCollectorActor> It; It; ++It)
    {
        ABuildingItemCollectorActor* Machine = *It;
        if (Machine->GetWorld() != World || Machine->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || !Machine->IsA(UpgradeMachine) || Machine->bDestroyed)
        {
            continue;
        }
        ++Placed;
        if (!ShouldSpawnWeaponUpgradeMachine(this))
        {
            Machine->K2_DestroyActor();
            ++Destroyed;
        }
    }
    UpgradeMapInfo = TWeakObjectPtr<AFortAthenaMapInfo>(this);
    const FScalableFloat& SpawnChance = WeaponUpgradeMachineSpawnChance;
    UE_LOG(LogFort, Log, TEXT("Battle Royale: %d of %d weapon upgrade benches spawn (spawn chance %g, base %g, -1 when it has no row), %d destroyed"), Placed - Destroyed, Placed, SpawnChance.GetValueAtLevel(0.0f), GetBaseSpawnValue(SpawnChance), Destroyed);
#endif
}

void AFortAthenaMapInfo::RollLateWeaponUpgradeMachine(ABuildingItemCollectorActor* Machine)
{
#if WITH_SERVER_CODE
    const AFortAthenaMapInfo* const MapInfo = Machine ? UpgradeMapInfo.Get() : nullptr;
    if (!MapInfo || MapInfo->GetWorld() != Machine->GetWorld() || Machine->Role != ROLE_Authority || Machine->bDestroyed)
    {
        return;
    }
    UClass* UpgradeMachine = static_cast<UClass*>(MapInfo->WeaponUpgradeMachineClass);
    if (UpgradeMachine && Machine->IsA(UpgradeMachine) && !ShouldSpawnWeaponUpgradeMachine(MapInfo))
    {
        Machine->K2_DestroyActor();
        UE_LOG(LogFort, Log, TEXT("Battle Royale: weapon upgrade bench %s began play after the others were rolled and doesn't spawn: destroyed"), *Machine->GetName());
    }
#endif
}
