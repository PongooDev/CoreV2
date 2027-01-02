#include "pch.h"
#include "Building/BuildingContainer.h"
#include "AbilitySystemBlueprintLibrary.h"
#include "AbilitySystemComponent.h"
#include "BlueprintGameplayTagLibrary.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/Systems/AthenaAIServiceLoot.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Athena/FortPlaylistAthena.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortGameState.h"
#include "FortKismetLibrary.h"
#include "FortWorldManager.h"
#include "Hooks.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Items/FortPickup.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogMacros.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Natives.h"
#include "Pawns/FortPawn.h"
#include "AI/FortAIFunctionLibrary.h"
#include "Player/FortPlayerController.h"
#include "Player/FortPlayerState.h"
#include "STW/FortGameModePvE.h"
#include "TimerManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "Templates/UnrealTemplate.h"

#include <cmath>

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);

template <class TFunction>
static TFunction ContainerSlot(const ABuildingContainer* Container, int32_t Offset)
{
    return reinterpret_cast<TFunction>((*reinterpret_cast<void* const* const*>(Container))[Natives::ABuildingContainer_SpawnLootIndex + Offset]);
}

// EFortPickupSourceTypeFlag::Container, what the game's interaction hands SpawnLoot from 7.10; 0 on a build whose
// pickups have no source type (before 4.1).
static uint8_t LootSourceTypeFlag()
{
    return AFortPickup::HasPickupSourceTypeFlags() ? static_cast<uint8_t>(EFortPickupSourceTypeFlag::GetContainer()) : 0;
}

static uint8_t FloorLootSourceTypeFlag()
{
    const uint8_t FloorLoot = static_cast<uint8_t>(EFortPickupSourceTypeFlag::GetFloorLoot());
    return FloorLoot != Reflection::InvalidEnumValue ? FloorLoot : 0;
}

// From 11.00 a looted weapon's ammo is a pickup of its own beside it, which the build's
// UFortKismetLibrary::CreateTossAmmoPickupForWeaponItemDefinitionAtLocation spawns; the server code that called it
// (the container's search, the floor loot) is Core's. Nothing before 11.00, whose loot tiers drop the ammo, nor while
// Athena.bAmmoDroppedFromContainersForWeaponPickup is off (UFortKismetLibrary::ShouldTossAmmoForWeaponPickup).
static AFortPickup* SpawnWeaponAmmo(UWorld* World, UFortWorldItemDefinition* ItemDefinition, const FGameplayTagContainer& SourceTags, const FVector& Location, uint8_t SourceTypeFlag, uint8_t SpawnSource)
{
    if (!UFortKismetLibrary::ShouldTossAmmoForWeaponPickup())
    {
        return nullptr;
    }
    UFortWeaponItemDefinition* WeaponDefinition = Cast<UFortWeaponItemDefinition>(static_cast<UFortItemDefinition*>(ItemDefinition));
    return WeaponDefinition ? UFortKismetLibrary::CreateTossAmmoPickupForWeaponItemDefinitionAtLocation(World, WeaponDefinition, SourceTags, Location, SourceTypeFlag, SpawnSource) : nullptr;
}

static void ApplyLootedDurability(FFortItemEntry& Entry, UFortWorldItemDefinition* ItemDefinition, float DurabilityModifier)
{
    const uint8_t ItemType = ItemDefinition->ItemType;
    if (ItemType != EFortItemType::GetWeaponMelee() && ItemType != EFortItemType::GetWeaponRanged())
    {
        return;
    }
    const float Durability = ItemDefinition->GetMaxDurability(Entry.Level) * DurabilityModifier;
    if (Durability != Entry.Durability)
    {
        Entry.Durability = Durability;
        Entry.bIsDirty = true;
    }
    Entry.SetStateValue(EFortItemEntryState::GetDurabilityInitialized(), 1);
}

// The chance the world's containers rolled their random upgrade with, by the container's own tier group, for a playlist
// that comes after another one's roll (ABuildingContainer::RollAthenaLootAgain).
static TMap<FName, float> RolledRandomUpgradeChances;

// The containers whose random upgrade waits for the match's playlist data (WaitForRandomUpgrade).
static TArray<FWeakObjectPtr> PlaylistWaitingUpgrades;

// The containers whose own PostUpdate rolls their random upgrade this frame (RollsOwnRandomUpgrade), and their world.
static TArray<FWeakObjectPtr> OwnRolledUpgrades;
static FWeakObjectPtr OwnRolledUpgradesWorld;

// The containers whose tier group changed before the match's playlist data was in (execSetSearchLootTierGroup).
static TArray<FWeakObjectPtr> PlaylistWaitingTierGroups;

static int32_t FloorLootContainers = 0;
static int32_t FloorLootPickups = 0;
static int32_t FloorLootLoadedWeapons = 0;
// Of FloorLootPickups, the weapons' ammo (11.00+, UFortKismetLibrary::CreateTossAmmoPickupForWeaponItemDefinitionAtLocation).
static int32_t FloorLootWeaponAmmo = 0;
// Of FloorLootContainers, those that waited for their level to be shown (WaitForLevelShown).
static int32_t FloorLootWaitedContainers = 0;
// The floor loot containers that wait for the match's playlist data (WaitForPlaylistData), and
// the world whose waiting floor loot has rolled: its later containers (streamed levels) roll as they come.
static TArray<FWeakObjectPtr> PlaylistWaitingFloorLoot;
static FWeakObjectPtr PlaylistFloorLootWorld;
// Core's natives for ULevelStreaming::OnLevelShown (WaitForLevelShown) and OnLevelHidden, the latter bound with the class
// default object (SpawnFloorLoot); added by ABuildingContainer::HookVTables. Core's hook data, not Epic's members.
static UFunction* FloorLootLevelShownHandler = nullptr;
static UFunction* FloorLootLevelHiddenHandler = nullptr;

// Battle Royale's loot packages have some rows for one loot level only (from 1.8.2: the medium ammo of
// WorldList.AthenaAmmoLarge and WorldList.AthenaLoot.Ammo(.Medium), MinWorldLevel = MaxWorldLevel = 1, 2 and 3). The
// loot level is the game state's WorldLevel (UFortKismetLibrary::GetLootLevel reads it too, for the supply drop), which
// AFortGameStateAthena's constructor sets to 1. 1.9's Per Playlist Loot sets it from the playlist with a new
// AFortGameState virtual (1.9 slot 0xE5, empty in the base). AFortGameStateAthena's override (0x430920) gives
// playlist -1 to 2 level 1, 10 (Duo) level 2, and 9 (Squad) and 11 level 3. AFortGameModeAthena::OnGivenMatchAssignment
// (0x42D2B0) calls it, after it copies the match's playlist to the game state, and so does the world manager when it
// sets the world level (0x667A50). Before the match is assigned, the floor loot is rolled at level 1 (and again, at
// the match's level, when the assignment brings other loot tables: RollAthenaLootAgain). Logged when a roll
// uses a level other than the last one logged, so a server log shows which level each playlist's loot got.
static void LogAthenaLootLevel(ABuildingContainer* Container, int32_t LootLevel)
{
    static int32_t LastLogged = -2;
    if (LootLevel == LastLogged)
    {
        return;
    }
    LastLogged = LootLevel;
    AFortGameModeAthena* GameMode = AFortGameModeAthena::GetCurrent(Container);
    UE_LOG(LogFortBuilding, Log, TEXT("Battle Royale loot level %d (playlist %d), first rolled for %s"), LootLevel, GameMode ? static_cast<int32_t>(GameMode->CurrentPlaylistId) : -1, *Container->GetName());
}

// The match's playlist's LootDropRounds (UFortPlaylistAthena, from 5.0): how many times a Battle Royale search or
// floor loot spot picks its loot. 1 before 5.0, before the game state has the match's playlist, and for a playlist
// that leaves it at 0.
static int32_t GetLootDropRounds(UWorld* World)
{
    if (!UFortPlaylistAthena::HasLootDropRounds() || !AFortGameStateAthena::HasCurrentPlaylist() || !World)
    {
        return 1;
    }
    AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    UFortPlaylistAthena* Playlist = GameState ? GameState->GetCurrentPlaylist() : nullptr;
    return Playlist ? FMath::Clamp(static_cast<int32_t>(Playlist->LootDropRounds), 1, 10) : 1;
}

// PickLootDrops once for each of the playlist's loot drop rounds: each round adds its drops to LootDrops. A container's
// roll takes the match's named weights (8.51's Unvaulting's winner: the live event mutator's
// NamedWeightForContainerLootRoll, AFortGameStateAthena::ModifyNamedWeights).
static void PickLootDropRounds(UWorld* World, TStructArray<FFortItemEntry>& LootDrops, int32_t Rounds, int32_t WorldLevel, FName LootTierKey, UAbilitySystemComponent* AbilitySystemComponent,
    const FGameplayTagContainer& ContextTags)
{
    TMap<FName, float> NamedWeights;
    AFortGameStateAthena::ModifyNamedWeights(reinterpret_cast<UObject*>(World), NamedWeights);
    for (int32_t Round = 0; Round < Rounds; ++Round)
    {
        UFortLootPackage::PickLootDrops(LootDrops, WorldLevel, LootTierKey, AbilitySystemComponent, ContextTags, true, false, NamedWeights.Num() > 0 ? &NamedWeights : nullptr);
    }
}

bool ABuildingContainer::ServerOnAttemptInteract(AFortPawn* InteractingPawn)
{
#if WITH_SERVER_CODE
    if (!InteractingPawn || bDestroyed || (Natives::ABuildingContainer_SpawnLootIndex < 0 && !Finder::ResolveBuildingLootLive()) || IsAlreadySearched(InteractingPawn))
    {
        return false;
    }
    // As the game's interaction calls it: from 7.10 with Container, from 7.20 with the spawn source Unset too (extra
    // arguments a build's SpawnLoot doesn't take are only registers it doesn't read).
    return ContainerSlot<bool (*)(ABuildingContainer*, AFortPawn*, uint8_t, uint8_t)>(this, 0)(this, InteractingPawn, LootSourceTypeFlag(), 0);
#else
    return false;
#endif
}

bool ABuildingContainer::IsAlreadySearched(AFortPawn* Searcher)
{
    // Three slots before SpawnLoot up to 3.3, four from 3.5 (Finder::ResolveBuildingLootLive).
    return ContainerSlot<bool (*)(ABuildingContainer*, AFortPawn*)>(this, Natives::ABuildingContainer_IsAlreadySearchedIndex - Natives::ABuildingContainer_SpawnLootIndex)(this, Searcher);
}

float ABuildingContainer::GetSearchTime()
{
    // 11.30 0x1734600: SearchSpeed.Eval(0, "ABuildingContainer::GetSearchTime") when the handle finds its row, else 0.
    float SearchTime = 0.0f;
    if (HasSearchSpeed())
    {
        SearchSpeed.Eval(0.0f, &SearchTime, TEXT("ABuildingContainer::GetSearchTime"));
    }
    return SearchTime;
}

void ABuildingContainer::ModifyLootDrops(TStructArray<FFortItemEntry>& LootDrops, AFortPlayerController* Looter)
{
    // The slot after SpawnLoot, two after it from 7.30 (Finder::ResolveBuildingLootLive).
    ContainerSlot<void (*)(ABuildingContainer*, TStructArray<FFortItemEntry>&, AFortPlayerController*)>(this, Natives::ABuildingContainer_ModifyLootDropsIndex - Natives::ABuildingContainer_SpawnLootIndex)(this, LootDrops, Looter);
}

void ABuildingContainer::OnPickupSpawn(AFortPickup* Pickup, const AFortPlayerController* Looter)
{
    // The slot after ModifyLootDrops.
    ContainerSlot<void (*)(ABuildingContainer*, AFortPickup*, const AFortPlayerController*)>(this, Natives::ABuildingContainer_ModifyLootDropsIndex - Natives::ABuildingContainer_SpawnLootIndex + 1)(this, Pickup, Looter);
}

void ABuildingContainer::HideContainer()
{
    // Three slots after SpawnLoot, five from 3.2, six from 7.30 (Finder::ResolveBuildingLootLive).
    ContainerSlot<void (*)(ABuildingContainer*)>(this, Natives::ABuildingContainer_HideContainerIndex - Natives::ABuildingContainer_SpawnLootIndex)(this);
}

void ABuildingContainer::SetSearched(AFortPawn* Searcher)
{
    ContainerSlot<void (*)(ABuildingContainer*, AFortPawn*)>(this, Natives::ABuildingContainer_HideContainerIndex - Natives::ABuildingContainer_SpawnLootIndex + 1)(this, Searcher);
}

// Whether HookVTables restored OnCeaseRelevant; SpawnLoot leaves the octree removal to it then. Core's hook data.
static bool bOnCeaseRelevantRestored = false;

void ABuildingContainer::OnCeaseRelevant()
{
#if WITH_SERVER_CODE
    // Epic's body is compiled out; best guess UAthenaAIServiceLoot::UnregisterChestLoot(*this) (see the header). Core's
    // bots' loot octree is the 11.00+ server bot manager's: Epic's player bots stop looking for a container searched,
    // killed or gone.
    if (UAthenaAIServiceLoot* const LootService = UAthenaAIServiceLoot::GetCurrent(GetWorld()))
    {
        LootService->UnregisterChestLoot(*this);
    }
    else if (UFortServerBotManagerAthena* const BotManager = UFortServerBotManagerAthena::GetServerBotManager(this))
    {
        BotManager->RemoveLootActor(this);
    }
#endif
}

void ABuildingContainer::OnCeaseRelevantHK(ABuildingContainer* This)
{
    This->OnCeaseRelevant();
}

void ABuildingContainer::BounceContainer()
{
    Reflection::FParams Params(StaticFunction_BounceContainer());
    Params.Call(this);
}

static void UpdateReplicatedLootTier(ABuildingContainer* Container)
{
    // 1.2 replicates the tier instead of the key (GetLootTier returns ReplicatedLootTier); Cert has no such member.
    static const int32_t Offset = []
    {
        const UProperty* Property = ABuildingContainer::StaticClass() ? ABuildingContainer::StaticClass()->FindPropertyByName(FName(L"ReplicatedLootTier", FNAME_Find)) : nullptr;
        return Property ? Property->GetOffset_ForInternal() : -1;
    }();
    if (Offset >= 0)
    {
        const FName LootTierKey = Container->ContainerLootTierKey;
        *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(Container) + Offset) = LootTierKey.IsNone() ? -1 : UFortLootTier::FindLootTierFromKey(LootTierKey);
    }
}

static FName GetSearchLootTierGroup(ABuildingContainer* Container)
{
    const FName TierGroup = Container->SearchLootTierGroup;
    AFortGameModeAthena* AthenaGameMode = AFortGameModeAthena::GetCurrent(Container);
    return AthenaGameMode ? AthenaGameMode->RedirectLootTierGroup(TierGroup) : TierGroup;
}

static bool CanRollRandomUpgrade(ABuildingContainer* Container)
{
    return Natives::ABuildingContainer_ApplyRandomUpgrade && ABuildingContainer::HasPotentialRandomUpgrades() && FRandomUpgradeData::IsAvailable() && Container->GetMember_PotentialRandomUpgrades().Num() > 0;
}

static bool IsRandomUpgradeApplied(ABuildingContainer* Container)
{
    if (!CanRollRandomUpgrade(Container))
    {
        return false;
    }
    const FName TierGroup = Container->SearchLootTierGroup;
    TStructArray<FRandomUpgradeData>& Upgrades = Container->PotentialRandomUpgrades;
    for (int32_t Index = 0; Index < Upgrades.Num(); ++Index)
    {
        if (TierGroup == static_cast<FName>(Upgrades[Index].LootTierGroupIfApplied))
        {
            return true;
        }
    }
    return false;
}

// 0 to 1, from the odds AthenaGameData has now.
static float GetRandomUpgradeChance(ABuildingContainer* Container)
{
    // As the game's roll (11.01 0x14C9680) reads them: each enabled upgrade in turn, a percent against a roll of 0 to 100.
    float NoneChance = 1.0f;
    TStructArray<FRandomUpgradeData>& Upgrades = Container->PotentialRandomUpgrades;
    for (int32_t Index = 0; Index < Upgrades.Num(); ++Index)
    {
        FRandomUpgradeData& Upgrade = Upgrades[Index];
        if (Upgrade.Enabled.GetValueAtLevel(0.0f) > 0.0f)
        {
            NoneChance *= 1.0f - FMath::Clamp(Upgrade.ChanceToApplyPerContainer.GetValueAtLevel(0.0f) / 100.0f, 0.0f, 1.0f);
        }
    }
    return 1.0f - NoneChance;
}

static void ApplyRandomUpgrade(ABuildingContainer* Container)
{
    if (!CanRollRandomUpgrade(Container) || IsRandomUpgradeApplied(Container))
    {
        return;
    }
    const FName OwnGroup = Container->SearchLootTierGroup;
    RolledRandomUpgradeChances.FindOrAdd(OwnGroup) = GetRandomUpgradeChance(Container);
    Natives::ABuildingContainer_ApplyRandomUpgrade(Container, true);
}

static void ApplyRandomUpgradeAgain(ABuildingContainer* Container, float RolledChance)
{
    // A second playlist's odds can be others than the ones rolled with (11.00: 2% and 10%, Playground 40% and 40%, Solid
    // Gold 100%). A container that missed rolls again only as often as leaves the world at the playlist's odds; an upgraded
    // one keeps its upgrade, as SelectMeshSet has no way back from a mesh set.
    const float Chance = GetRandomUpgradeChance(Container);
    if (Chance <= RolledChance || IsRandomUpgradeApplied(Container))
    {
        return;
    }
    if (FMath::FRand() * (1.0f - RolledChance) * Chance <= Chance - RolledChance)
    {
        Natives::ABuildingContainer_ApplyRandomUpgrade(Container, true);
    }
}

static void LogRandomUpgrades(UWorld* World)
{
    struct FGroupCount
    {
        int32_t Containers = 0;
        int32_t Upgraded = 0;
        int32_t WithMesh = 0;
        float Chance = 0.0f;
        ABuildingContainer* First = nullptr;
    };
    TMap<UClass*, FGroupCount> Classes;
    for (TObjectIterator<ABuildingContainer> It; It; ++It)
    {
        ABuildingContainer* Container = *It;
        if (Container->GetWorld() != World || Container->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || Container->bDestroyed
            || !CanRollRandomUpgrade(Container))
        {
            continue;
        }
        FGroupCount& Count = Classes.FindOrAdd(Container->GetClass());
        Count.Chance = GetRandomUpgradeChance(Container);
        ++Count.Containers;
        if (IsRandomUpgradeApplied(Container))
        {
            ++Count.Upgraded;
            Count.WithMesh += Container->AltMeshIdx != -1 ? 1 : 0;
            Count.First = Count.First ? Count.First : Container;
        }
    }
    for (const auto& Entry : Classes)
    {
        const FGroupCount& Count = Entry.Value;
        UE_LOG(LogFortBuilding, Log, TEXT("Rare containers: %d of %d %s (%.1f%%, odds %.1f%%), %d with the rare mesh, first %s (%s)"), Count.Upgraded, Count.Containers, *Entry.Key->GetName(),
            100.0f * static_cast<float>(Count.Upgraded) / static_cast<float>(Count.Containers), 100.0f * Count.Chance, Count.WithMesh, *GetNameSafe(Count.First),
            Count.First ? *static_cast<FName>(Count.First->ContainerLootTierKey).ToString() : TEXT("-"));
    }
}

static bool StartsAlreadySearched(ABuildingContainer* Container)
{
    // Nothing in 1.7.2 reads bStartAlreadySearched_Athena (+0x1078 bit 6) any more; only the constructor (0x457940) sets
    // the toss defaults.
    return ABuildingContainer::HasStartAlreadySearchedAthena() && Container->bStartAlreadySearched_Athena && AFortGameModeAthena::GetCurrent(Container);
}

// Save the World's: the game mode has no loot in containers of this class (AFortGameModePvE).
static bool StartsAlreadySearchedInZone(ABuildingContainer* Container)
{
    UWorld* const World = AFortGameModePvE::HasBuildingContainersStartAlreadySearched() ? Container->GetWorld() : nullptr;
    AFortGameModePvE* const GameMode = World ? Cast<AFortGameModePvE>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    if (!GameMode || !GameMode->bBuildingContainersStartAlreadySearched)
    {
        return false;
    }
    for (const TSubclassOf<ABuildingContainer>& ContainerClass : GameMode->BuildingContainersThatRequireSearching)
    {
        if (static_cast<UClass*>(ContainerClass) && Container->IsA(ContainerClass))
        {
            return false;
        }
    }
    return true;
}

static bool TossesLoot(ABuildingContainer* Container)
{
    UWorld* const World = Container->GetWorld();
    AFortGameMode* const GameMode = World && AFortGameMode::HasContainersForceTossLoot() ? Cast<AFortGameMode>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    return (ABuildingContainer::HasForceTossLootOnSpawn() && Container->bForceTossLootOnSpawn) || (GameMode && GameMode->bContainersForceTossLoot);
}

static FVector GetAthenaTossForward(ABuildingContainer* Container)
{
    // LootTossDirection_Athena's yaw on the ground, relative to the container (the constructor's 90: local +Y, the side
    // LootSpawnLocation is on).
    constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
    const float Yaw = static_cast<FRotator>(Container->LootTossDirection_Athena).Yaw * DegreesToRadians;
    FVector Forward = Container->GetTransform().Rotation.RotateVector(FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0f));
    Forward.Z = 0.0f;
    const float ForwardSize = FMath::Sqrt(Forward.X * Forward.X + Forward.Y * Forward.Y);
    return ForwardSize > 0.0f ? Forward * (1.0f / ForwardSize) : FVector(1.0f, 0.0f, 0.0f);
}

namespace
{
    // A floor loot container's spot, kept after the container is gone, with the pickups its roll spawned, so the roll
    // can be made again with the match's loot tables (RollAthenaLootAgain).
    struct FFloorLootSpot
    {
        FWeakObjectPtr World;
        FVector Base;
        FVector Forward;
        float Height = 0.0f;
        FName TierGroup;
        FGameplayTagContainer Tags;
        float DurabilityModifier = 1.0f;
        // The container's streamed level, if it was in one. The pickups are spawned in the persistent level
        // (AFortPickup::CreatePickup takes no level), so a streamed level's floor loot leaves with it in
        // OnFloorLootLevelHidden.
        FWeakObjectPtr StreamedLevel;
        bool bInStreamedLevel = false;
        // The floor loot container, the pickups' spawn owner while it stands (bDestroyContainerOnSearch takes it away
        // after its first roll, so a roll again spawns without one).
        FWeakObjectPtr Container;
        TArray<FWeakObjectPtr> Pickups;
    };
}

static TArray<FFloorLootSpot> FloorLootSpots;

static ULevelStreaming* FindLevelStreaming(UWorld* World, ULevel* Level)
{
    if (!World || !Level || Level == static_cast<ULevel*>(World->PersistentLevel))
    {
        return nullptr;
    }
    for (ULevelStreaming* Streaming : static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels))
    {
        if (Streaming && static_cast<ULevel*>(Streaming->LoadedLevel) == Level)
        {
            return Streaming;
        }
    }
    return nullptr;
}

// The spots of an earlier world are gone with it.
static void ForgetFloorLootSpotsOfOtherWorlds(UWorld* World)
{
    for (int32_t Index = FloorLootSpots.Num() - 1; Index >= 0; --Index)
    {
        if (FloorLootSpots[Index].World.Get() != World)
        {
            FloorLootSpots.RemoveAt(Index);
        }
    }
}

static void GetFloorLootLocations(const FFloorLootSpot& Spot, int32_t Index, int32_t Count, FVector& OutSpawnLocation, FVector& OutFinalLocation)
{
    // Floor loot (Tiered_Athena_FloorLoot_01) is out before anyone lands, so it is only dropped into place (#72): each
    // item gets its own spot around the container's pivot (its floor) and drops from LootSpawnLocation's height a little
    // short of it, never straight above it: AFortPickup::TossPickup (1.7.2 0x6622F0) sends a toss with no distance in a
    // random direction 512 away.
    constexpr float FloorLootRadius = 40.0f;
    constexpr float DropShortfall = 20.0f;
    const FVector Right(-Spot.Forward.Y, Spot.Forward.X, 0.0f);
    const float Angle = Count > 1 ? 2.0f * 3.1415926535897932f * static_cast<float>(Index) / static_cast<float>(Count) : 0.0f;
    const FVector Direction = Spot.Forward * FMath::Cos(Angle) + Right * FMath::Sin(Angle);
    OutFinalLocation = Spot.Base + Direction * (Count > 1 ? FloorLootRadius : DropShortfall);
    OutSpawnLocation = OutFinalLocation - Direction * DropShortfall + FVector(0.0f, 0.0f, Spot.Height);
}

// By index, not reference: the roll's synchronous loads (item definitions, the pickup) can flush the streaming, and a
// level streamed in then has its foundations PostUpdate their containers, whose own SpawnFloorLoot adds spots and can
// move the array (9.21 headless BR boot: bad_array_new_length on the old spot's Pickups).
static void SpawnFloorLootAt(int32_t SpotIndex, UWorld* World, int32_t WorldLevel)
{
    const FFloorLootSpot Spot = FloorLootSpots[SpotIndex];
    TArray<FWeakObjectPtr> SpawnedPickups;
    FName LootTierKey;
    int32_t LootTier = -1;
    UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(LootTierKey, LootTier, Spot.TierGroup, WorldLevel, -1, Spot.Tags);
    ++FloorLootContainers;
    if (!UFortLootTier::ShouldDropLoot(LootTierKey, L"ABuildingContainer::PostUpdate"))
    {
        return;
    }

    TStructArray<FFortItemEntry> LootDrops{};
    PickLootDropRounds(World, LootDrops, GetLootDropRounds(World), WorldLevel, LootTierKey, nullptr, Spot.Tags);
    AFortPickup::CombineItemEntries(LootDrops, nullptr);
    const FRotator SpawnRotation(0.0f, 0.0f, 0.0f);
    for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
    {
        FFortItemEntry& Entry = LootDrops[Index];
        UFortWorldItemDefinition* WorldItemDefinition = Cast<UFortWorldItemDefinition>(static_cast<UFortItemDefinition*>(Entry.ItemDefinition));
        if (!WorldItemDefinition)
        {
            continue;
        }
        ApplyLootedDurability(Entry, WorldItemDefinition, Spot.DurabilityModifier);
        FloorLootLoadedWeapons += Entry.LoadFullClip() ? 1 : 0;
        FVector SpawnLocation;
        FVector FinalLocation;
        GetFloorLootLocations(Spot, Index, LootDrops.Num(), SpawnLocation, FinalLocation);
        AActor* const SpawnOwner = static_cast<AActor*>(Spot.Container.Get());
        if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, Entry, &SpawnLocation, &SpawnRotation, nullptr, nullptr, -1, 0, false, SpawnOwner && !SpawnOwner->IsPendingKill() ? SpawnOwner : nullptr))
        {
            Pickup->TossPickup(FinalLocation, nullptr, 0);
            SpawnedPickups.Emplace(Pickup);
            ++FloorLootPickups;
            // 11.00+: a floor weapon's ammo lies beside it (Chapter 2's floor loot tiers drop the weapon alone). The
            // build's function (CL-9562734 0x17D8720) spawns the ammo at Location and tosses it with Location as its
            // final position too, so AFortPickupAthena's toss (vtable +0x6E8, 0x1857270) sends it 512 away in a random
            // direction at Location's height. FinalLocation is the floor itself: the pickup started with half its
            // collision in the ground and its toss ran along it, and some ammo fell through. It starts where the
            // pickup's root rests over the weapon's spot instead (its capsule's half height, the build's own:
            // AFortPickup::GetCollisionHalfHeight, 60 on 12.30).
            const FVector AmmoLocation(FinalLocation.X, FinalLocation.Y, Spot.Base.Z + AFortPickup::GetCollisionHalfHeight());
            if (AFortPickup* Ammo = UFortKismetLibrary::ShouldTossAmmoForWeaponPickup() ? SpawnWeaponAmmo(World, WorldItemDefinition, Spot.Tags, AmmoLocation, FloorLootSourceTypeFlag(), 0) : nullptr)
            {
                SpawnedPickups.Emplace(Ammo);
                ++FloorLootPickups;
                ++FloorLootWeaponAmmo;
            }
        }
    }
    LootDrops.Empty();
    FloorLootSpots[SpotIndex].Pickups.Append(SpawnedPickups);
}

static float GetAthenaLootFront(ABuildingContainer* Container)
{
    // How far along GetAthenaTossForward the front of the container's collision is. The actor's bounds are a box on the
    // world's axes, and most containers are turned some way (386 of 553 on Athena_Terrain), so for a chest turned 45
    // degrees the box's front was 40 past the real one, 30 past the pivot (Tiered_Chest_6_Parent's mesh is 84 x 69). The
    // front is the middle of those bounds plus half the depth of the mesh's own box (GetLocalBounds) along the toss.
    constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
    FVector Origin;
    FVector Extent;
    Container->GetActorBounds(true, Origin, Extent);
    const FVector Forward = GetAthenaTossForward(Container);
    FVector Min;
    FVector Max;
    UStaticMeshComponent* Mesh = Container->StaticMeshComponent;
    const bool bHasMeshBounds = Mesh && Mesh->GetLocalBounds(Min, Max);
    // A container opened by its death (10.10+, Finder::ContainerOpensOnDestruction) has no collision left:
    // ABuildingActor::HandleDestroyed (10.20 0x13CE9E0) turns the actor's off (SetActorEnableCollision) before the
    // container's HandleOutOfHealth override (10.20 0x13F7930, slot 0x102) calls SpawnLoot. Its colliding bounds are then
    // empty, at the world's origin, which moved the loot of about half the map's chests far off along the toss (#841).
    // The mesh, the container's root, is still where it stood.
    if (Extent.X == 0.0f && Extent.Y == 0.0f && Extent.Z == 0.0f)
    {
        Origin = Container->GetTransform().TransformPosition(bHasMeshBounds ? (Min + Max) * 0.5f : FVector(0.0f, 0.0f, 0.0f));
    }
    if (!bHasMeshBounds)
    {
        return (Origin | Forward) + FMath::Abs(Forward.X) * Extent.X + FMath::Abs(Forward.Y) * Extent.Y;
    }
    const float Yaw = static_cast<FRotator>(Container->LootTossDirection_Athena).Yaw * DegreesToRadians;
    const FVector Scale = Container->GetTransform().Scale3D;
    const float Depth = FMath::Abs(FMath::Cos(Yaw) * Scale.X) * (Max.X - Min.X) + FMath::Abs(FMath::Sin(Yaw) * Scale.Y) * (Max.Y - Min.Y);
    return (Origin | Forward) + Depth * 0.5f;
}

static FVector GetAthenaLootSpawnLocation(ABuildingContainer* Container)
{
    // Battle Royale's chests and ammo boxes pop their loot out from the edge of their collision (#90). LootSpawnLocation
    // is no longer the container's own point by then: SetMeshSet (1.7.2 0x45F840, called by SelectMeshSet 0x47E2A0)
    // copies the chosen mesh set's over it, and every tiered mesh set keeps the FMeshSet default, 100 over the pivot. Loot
    // started there, 31 above a chest's lid (Tiered_Chest_6_Parent's mesh is 69 high) and 51 above an ammo box's (49).
    // The class's own point (its default object's) is the one its blueprint sets: a chest's (0, 42, 72) is just past its
    // front (local +Y, 30 from the pivot) at the top of the lid, an ammo box's (Tiered_Short_Ammo_3_Parent) (0, 0, 32)
    // is inside it. Where the build has Battle Royale's own point, LootSpawnLocation_Athena (no mesh set copies over it;
    // 12.30 Tiered_Chest_Athena (0, 50, 30), LootSpawnLocation (0, 42, 40)), the loot leaves from that. The point is
    // moved out to just past the front of the container's collision, and no lower than where the pickup's own collision
    // (AFortPickup::GetCollisionHalfHeight) sits on the container's floor, as its toss can't start inside the floor: the
    // height AFortPickup::CreateFromData itself raises a pickup to over its SpawnOwner's root (80 over the pivot on 1.7.2,
    // 60 on 12.30). Epic's search is compiled out; its pickups likely had the container as SpawnOwner, as the 12.30
    // Creative containers' do and as SpawnLoot passes it (it becomes the pickup's Owner too).
    const float PickupRadius = AFortPickup::GetCollisionRadius();
    ABuildingContainer* Default = static_cast<ABuildingContainer*>(Container->GetClass()->GetDefaultObject());
    const FVector LocalLocation = ABuildingContainer::HasLootSpawnLocationAthena() ? static_cast<FVector>(Container->LootSpawnLocation_Athena)
        : Default && Default != Container ? static_cast<FVector>(Default->LootSpawnLocation) : static_cast<FVector>(Container->LootSpawnLocation);
    const FTransform ContainerTransform = Container->GetTransform();
    FVector Location = ContainerTransform.TransformPosition(LocalLocation);
    const FVector Forward = GetAthenaTossForward(Container);
    Location = Location + Forward * FMath::Max(GetAthenaLootFront(Container) + PickupRadius - (Location | Forward), 0.0f);
    Location.Z = FMath::Max(Location.Z, ContainerTransform.GetLocation().Z + AFortPickup::GetCollisionHalfHeight());
    return Location;
}

static FVector GetAthenaLootTossVelocity(ABuildingContainer* Container)
{
    // The container's own toss, from the properties Battle Royale added for it (1.7.2 on; the constructor, 2.4 0x47B620,
    // sets LootTossDirection_Athena (pitch 65, yaw 90: up and out over local +Y, the side LootSpawnLocation is on),
    // LootTossSpeed_Athena 550 and LootTossConeHalfAngle_Athena 60). The search that read them is server code no client
    // build has: in 2.4 nothing but the constructor touches them. Each item leaves at LootTossSpeed_Athena in a random
    // direction within LootTossConeHalfAngle_Athena of LootTossDirection_Athena, turned with the container, and its
    // bounces decide where it lands (#203).
    constexpr float DegreesToRadians = 3.1415926535897932f / 180.0f;
    const FRotator TossRotation = Container->LootTossDirection_Athena;
    const float Pitch = TossRotation.Pitch * DegreesToRadians;
    const float Yaw = TossRotation.Yaw * DegreesToRadians;
    const FVector LocalDirection(FMath::Cos(Pitch) * FMath::Cos(Yaw), FMath::Cos(Pitch) * FMath::Sin(Yaw), FMath::Sin(Pitch));
    const FVector TossDirection = Container->GetTransform().Rotation.RotateVector(LocalDirection);
    const float ConeHalfAngle = FMath::Clamp(static_cast<float>(Container->LootTossConeHalfAngle_Athena), 0.0f, 180.0f) * DegreesToRadians;
    return UKismetMathLibrary::RandomUnitVectorInCone(TossDirection, ConeHalfAngle) * FMath::Max(static_cast<float>(Container->LootTossSpeed_Athena), 0.0f);
}

static FVector GetAthenaLootFinalLocation(ABuildingContainer* Container)
{
    // Where the toss is headed, for the pickup's LootFinalPosition: the container's LootFinalLocation (the constructor's
    // (0, 100, 0): on its floor, 100 out over local +Y). The launch decides where the item really lands.
    const FTransform ContainerTransform = Container->GetTransform();
    if (ABuildingContainer::HasLootFinalLocation())
    {
        return ContainerTransform.TransformPosition(static_cast<FVector>(Container->LootFinalLocation));
    }
    return ContainerTransform.GetLocation() + GetAthenaTossForward(Container) * 100.0f;
}

void ABuildingContainer::SpawnFloorLoot()
{
    // Battle Royale's floor loot (Tiered_Athena_FloorLoot_01: Loot_AthenaFloorLoot, bStartAlreadySearched_Athena,
    // bDestroyContainerOnSearch) is never searched: its roll lies on the ground from the start, without the container.
    UWorld* World = GetWorld();
    const int32_t WorldLevel = GetWorldManager() ? GetWorldLevel() : -1;
    LogAthenaLootLevel(this, WorldLevel);

    ForgetFloorLootSpotsOfOtherWorlds(World);
    const FTransform ContainerTransform = GetTransform();
    FFloorLootSpot Spot;
    Spot.World = World;
    Spot.Container = this;
    Spot.Base = ContainerTransform.GetLocation();
    Spot.Forward = GetAthenaTossForward(this);
    Spot.Height = FMath::Max(ContainerTransform.TransformPosition(LootSpawnLocation).Z - Spot.Base.Z, 30.0f);
    Spot.TierGroup = GetSearchLootTierGroup(this);
    Spot.Tags.AppendTags(StaticGameplayTags);
    Spot.DurabilityModifier = LootedWeaponsDurabilityModifier;
    // A calendar POI select (10.00's Tilted Town over Neo Tilted, 10.10's Retail Row Rift Zone over Mega Mall) or an island
    // swap turns a plot off after the world rolled its floor loot (SetDynamicFoundationEnabled streams its level out), and
    // the outgoing POI's pickups stayed where its floors had been, in the air (#785).
    if (FloorLootLevelHiddenHandler)
    {
        if (ULevelStreaming* Streaming = FindLevelStreaming(World, GetLevel()))
        {
            Spot.StreamedLevel = GetLevel();
            Spot.bInStreamedLevel = true;
            Streaming->OnLevelHidden.AddUniqueDynamic(StaticClass()->GetDefaultObject(), FloorLootLevelHiddenHandler->GetFName());
        }
    }
    SpawnFloorLootAt(FloorLootSpots.Add(MoveTemp(Spot)), World, WorldLevel);
}

// True when the floor loot waits for the container's level to be shown (OnFloorLootLevelShown).
static bool WaitForLevelShown(ABuildingContainer* Container)
{
    // 9.00's Athena_POI_Foundations makes Neo Tilted's and Mega Mall's plots dynamic (LF_Athena_POI_50x53: City_002;
    // LF_Athena_StreamingTest23: StripMall_003, which streams Mall_001; StartEnabled_Stationary, Static on 9.20). Their
    // levels' buildings are PostUpdated before the level is visible, while the container's transform is still the
    // identity: the floor loot spawned at the world's origin and fell through the ground (9.00 boot: 37 + 108 pickups at
    // (0, 0), Z -894 after 40 s; Diner_001's, on a Static plot, rested at pivot + 60) (#694). It waits for the level to be
    // shown (ULevelStreaming::OnLevelShown): the container is on its plot then, and the floor under it has collision.
    // On that 9.00 boot 331 of 2691 containers waited, and City_002's and Mall_001's pickups rested at pivot + 60.
    ULevel* Level = Container->GetLevel();
    if (!FloorLootLevelShownHandler || !Level || !ULevel::HasIsVisible() || Level->bIsVisible)
    {
        return false;
    }
    if (ULevelStreaming* Streaming = FindLevelStreaming(Container->GetWorld(), Level))
    {
        Streaming->OnLevelShown.AddUniqueDynamic(Container, FloorLootLevelShownHandler->GetFName());
        ++FloorLootWaitedContainers;
        return true;
    }
    return false;
}

void ABuildingContainer::OnFloorLootLevelShown()
{
    ULevel* Level = GetLevel();
    if (UWorld* World = GetWorld())
    {
        for (ULevelStreaming* Streaming : static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels))
        {
            if (Streaming && static_cast<ULevel*>(Streaming->LoadedLevel) == Level)
            {
                Streaming->OnLevelShown.RemoveDynamic(this, FloorLootLevelShownHandler->GetFName());
            }
        }
    }
    if (!IsPendingKill() && !bDestroyed)
    {
        InitializeTierGroupData(EFortBuildingPersistentState::GetNew(), false);
    }
}

DEFINE_FUNCTION(ABuildingContainer::execOnFloorLootLevelShown)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingContainer*>(Context)->OnFloorLootLevelShown();
    P_NATIVE_END;
}

// True while the match's playlist data is still to come and the game mode will apply it (4.2+, before the bus).
static bool IsPlaylistDataPending(ABuildingContainer* Container)
{
    UWorld* World = Container->GetWorld();
    AFortGameModeAthena* GameMode = World && AFortGameStateAthena::HasPlaylistDataLoadState() ? AFortGameModeAthena::GetCurrent(Container) : nullptr;
    AFortGameStateAthena* GameState = GameMode ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    return GameState && GameMode->RollsFromPlaylistDataTables() && !GameState->bPlaylistDataIsLoaded && GameState->GamePhase < EAthenaGamePhase::GetAircraft();
}

// True when the random upgrade waits for the match's playlist data, as the build's own roll does (11.31's PostUpdate,
// WaitForPlaylistData): the odds are AthenaGameData's Default.ApolloChest and Default.ApolloAmmo rows, which 13.30's Vamp,
// Toss and Wild West turn off. The match's playlist comes before its players.
static bool WaitForRandomUpgrade(ABuildingContainer* Container)
{
    if (!CanRollRandomUpgrade(Container) || IsRandomUpgradeApplied(Container) || !IsPlaylistDataPending(Container))
    {
        return false;
    }
    // PostUpdate can initialize a container twice.
    PlaylistWaitingUpgrades.Add(FWeakObjectPtr(Container));
    return true;
}

// Picks a rolled container's tier, and the mesh set with it, again after its tier group changed.
static void PickLootTierFromNewGroup(ABuildingContainer* Container)
{
    UWorld* World = Container->GetWorld();
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    FName PickedKey;
    int32_t LootTier = -1;
    UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, GetSearchLootTierGroup(Container),
        GameState && GameState->WorldManager ? static_cast<int32_t>(GameState->WorldLevel) : -1, -1, Container->StaticGameplayTags);
    if (!PickedKey.IsNone())
    {
        Container->ContainerLootTierKey = PickedKey;
        Container->SelectMeshSet(LootTier);
        UpdateReplicatedLootTier(Container);
    }
}

// The random upgrades that waited roll now, from the tables as they are. An upgraded container's tier, and the mesh set
// with it, is picked again from its new group.
static void RollWaitingRandomUpgrades(UWorld* World)
{
    if (PlaylistWaitingUpgrades.Num() == 0)
    {
        return;
    }
    TArray<FWeakObjectPtr> Waiting = PlaylistWaitingUpgrades;
    PlaylistWaitingUpgrades.Empty();
    TSet<ABuildingContainer*> Rolled;
    int32_t Upgraded = 0;
    for (const FWeakObjectPtr& WeakContainer : Waiting)
    {
        ABuildingContainer* Container = static_cast<ABuildingContainer*>(WeakContainer.Get());
        if (!Container || Container->GetWorld() != World || Container->IsPendingKill() || Container->bDestroyed || static_cast<FName>(Container->ContainerLootTierKey).IsNone()
            || Rolled.Contains(Container))
        {
            continue;
        }
        Rolled.Add(Container);
        ApplyRandomUpgrade(Container);
        if (!IsRandomUpgradeApplied(Container))
        {
            continue;
        }
        ++Upgraded;
        PickLootTierFromNewGroup(Container);
    }
    UE_LOG(LogFortBuilding, Log, TEXT("Rare containers: %d of the %d that waited for the match's playlist are upgraded"), Upgraded, Rolled.Num());
}

// True when the container's own PostUpdate rolls the random upgrade right after InitializeTierGroupData: the match's playlist
// data is loaded already, as for a level that streams in during the match. The roll is intact (16.20 0x46FAE16 calls
// 0x46F196C; 21.40's ABuildingContainer::AthenaPostApplyPlaylistDataTables), so a roll here too gave it twice the odds.
static bool RollsOwnRandomUpgrade(ABuildingContainer* Container)
{
    UWorld* const World = Container->GetWorld();
    if (!World || !CanRollRandomUpgrade(Container) || Container->Role != ROLE_Authority || !AFortGameStateAthena::HasPlaylistDataLoadState() || !AFortGameModeAthena::GetCurrent(Container))
    {
        return false;
    }
    AFortGameStateAthena* const GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    return GameState && GameState->bPlaylistDataIsLoaded;
}

static void PickTiersOfOwnRolledUpgrades(UWorld* World)
{
    if (!World || OwnRolledUpgradesWorld.Get() != World)
    {
        return;
    }
    TArray<FWeakObjectPtr> Rolled = OwnRolledUpgrades;
    OwnRolledUpgrades.Empty();
    int32_t Upgraded = 0;
    for (const FWeakObjectPtr& WeakContainer : Rolled)
    {
        ABuildingContainer* const Container = static_cast<ABuildingContainer*>(WeakContainer.Get());
        if (Container && Container->GetWorld() == World && !Container->IsPendingKill() && !Container->bDestroyed && !Container->LootTestingData
            && !static_cast<FName>(Container->ContainerLootTierKey).IsNone() && !Container->IsAlreadySearched(nullptr) && IsRandomUpgradeApplied(Container))
        {
            PickLootTierFromNewGroup(Container);
            ++Upgraded;
        }
    }
    if (Upgraded > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Rare containers: %d of %d that came in after the match's playlist are upgraded"), Upgraded, Rolled.Num());
    }
}

// The container's own roll only changes its tier group. What followed it, likely InitializeTierGroupData(New, true), is
// stripped, and nothing the game calls is left after PostUpdate's roll: the tier and its mesh set are picked on the next tick.
static void PickTierAfterOwnRandomUpgrade(ABuildingContainer* Container)
{
    RolledRandomUpgradeChances.FindOrAdd(static_cast<FName>(Container->SearchLootTierGroup)) = GetRandomUpgradeChance(Container);
    UWorld* const World = Container->GetWorld();
    if (OwnRolledUpgrades.Num() == 0 || OwnRolledUpgradesWorld.Get() != World)
    {
        OwnRolledUpgrades.Empty();
        OwnRolledUpgradesWorld = World;
        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakWorld = FWeakObjectPtr(World)]()
        {
            PickTiersOfOwnRolledUpgrades(static_cast<UWorld*>(WeakWorld.Get()));
        }));
    }
    OwnRolledUpgrades.Add(FWeakObjectPtr(Container));
}

// Picks a container's tier again after its Blueprint changed its tier group.
static void RollChangedTierGroup(ABuildingContainer* Container)
{
    UWorld* const World = Container->GetWorld();
    AFortGameState* const GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const FName PreviousKey = Container->ContainerLootTierKey;
    // A group without a live row in the match's tables leaves the container searched and hidden, as RollAthenaLootAgain does.
    const bool bDropsLoot = Container->RollLootTierAgain(GameState && GameState->WorldManager ? static_cast<int32_t>(GameState->WorldLevel) : -1);
    UE_LOG(LogFortBuilding, Log, TEXT("%s searches %s now: %s instead of loot tier %s"), *Container->GetName(), *static_cast<FName>(Container->SearchLootTierGroup).ToString(),
        bDropsLoot ? *FString::Printf(TEXT("loot tier %s"), *static_cast<FName>(Container->ContainerLootTierKey).ToString()) : TEXT("no live row, left empty"),
        *PreviousKey.ToString());
}

// The containers whose tier group changed while the match's playlist data was still to come pick their tier now.
static void RollWaitingTierGroups(UWorld* World)
{
    TArray<FWeakObjectPtr> Waiting = PlaylistWaitingTierGroups;
    PlaylistWaitingTierGroups.Empty();
    for (const FWeakObjectPtr& WeakContainer : Waiting)
    {
        ABuildingContainer* const Container = static_cast<ABuildingContainer*>(WeakContainer.Get());
        if (Container && Container->GetWorld() == World && !Container->IsPendingKill() && !Container->bDestroyed && !Container->LootTestingData
            && !static_cast<FName>(Container->ContainerLootTierKey).IsNone() && !Container->IsAlreadySearched(nullptr))
        {
            RollChangedTierGroup(Container);
        }
    }
}

// True when the floor loot waits for the match's playlist data (InitializeWaitingFloorLoot).
static bool WaitForPlaylistData(ABuildingContainer* Container)
{
    // Epic's server rolled a Battle Royale container's playlist-dependent loot only once the match's playlist data was
    // loaded: 11.31's container PostUpdate (0x1745940) calls InitializeTierGroupData(State, false), then rolls the random
    // upgrade (0x1730FC0) only when the game state's bPlaylistDataIsLoaded is set; the server code that finished the
    // waiting containers later (InitializeTierGroupData(State, true); 21.40 keeps it as ABuildingContainer's
    // bAthenaPostApplyPlaylistDataTables and AFortGameStateAthena::ApplyPlaylistDataTables) is stripped. Floor loot is
    // such a roll: it waits, so it rolls once, with the match's playlist's tables and with the calendar's event flags the
    // game state took as the playlist loaded (ActiveEventNamesAtPlaylistLoad, AFortGameStateAthena::ModifyNamedWeights).
    // The game mode lets it roll the tick after OnCurrentPlaylistLoaded, or as the bus leaves without a playlist
    // (AFortGameModeAthena's ApplyMatchPlaylist / HandleGamePhaseChanged). Before 4.2 (no bPlaylistDataIsLoaded), or
    // where the game mode doesn't apply the match's playlist, it rolls at once, as before.
    UWorld* World = Container->GetWorld();
    if (!World || PlaylistFloorLootWorld.Get() == World || !IsPlaylistDataPending(Container))
    {
        return false;
    }
    // PostUpdate can initialize a container twice (a streamed level's, again as it is shown): it rolls once.
    PlaylistWaitingFloorLoot.AddUnique(FWeakObjectPtr(Container));
    return true;
}

void ABuildingContainer::LogChestsWithOwnLoot(UWorld* World)
{
#if WITH_SERVER_CODE
    if (!Finder::HasColdPieces())
    {
        return;
    }
    // 16.00 (CL-15685441) places 13 Tiered_Chest_Athena_Prepper_C in its houses and bases, of which its map info keeps 60
    // percent (TreasureChestSpawnInfos; 8 of 13 in the first match), and 9 buried spawners
    // (B_Athena_BuriedChest_Prepper_Dirt_Spawner_C, _Sand_Spawner_C; 60 percent, Default.PrepperChest.MinSpawnPercent), whose
    // Blueprints spawn B_Athena_BuriedChest_PrepperChest_C under a prop once the playlist's data and an EQS query are in. No
    // tier rolls for a chest a Blueprint spawned until it is searched (SpawnLoot), so its group's rows are what is asked.
    struct FChestCount
    {
        int32_t Chests = 0;
        int32_t WithLoot = 0;
        FName TierGroup;
        ABuildingContainer* First = nullptr;
    };
    // IsAlreadySearched is a slot found with SpawnLoot's; without them no container gives anything.
    const bool bGivesLoot = Natives::ABuildingContainer_SpawnLootIndex >= 0 || Finder::ResolveBuildingLootLive();
    TMap<UClass*, FChestCount> Classes;
    for (TObjectIterator<ABuildingContainer> It; It; ++It)
    {
        ABuildingContainer* const Container = *It;
        if (Container->GetWorld() != World || Container->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || Container->IsPendingKill() || Container->bDestroyed)
        {
            continue;
        }
        AFortGameModeAthena* const GameMode = AFortGameModeAthena::GetCurrent(Container);
        const FName TierGroup = GetSearchLootTierGroup(Container);
        if (!GameMode || TierGroup.IsNone() || TierGroup == GameMode->RedirectLootTierGroup(FName(L"Loot_Treasure")) || !TierGroup.ToString().Contains(L"Treasure"))
        {
            continue;
        }
        FChestCount& Count = Classes.FindOrAdd(Container->GetClass());
        ++Count.Chests;
        Count.TierGroup = TierGroup;
        Count.First = Count.First ? Count.First : Container;
        TArray<FFortLootTierRow> Rows;
        float TotalWeight = 0.0f;
        UFortLootTier::GetLootTierRows(Rows, TotalWeight, TierGroup, Container->GetWorldManager() ? Container->GetWorldLevel() : -1, -1, Container->StaticGameplayTags, ELootQuotaLevel::GetUnlimited());
        Count.WithLoot += bGivesLoot && TotalWeight > 0.0f && !Container->IsAlreadySearched(nullptr) ? 1 : 0;
    }
    for (const auto& Entry : Classes)
    {
        const FChestCount& Count = Entry.Value;
        const FVector Location = Count.First->GetTransform().GetLocation();
        UE_LOG(LogFortBuilding, Log, TEXT("Chests with their own loot: %d %s, %d with loot (%s), first at %.0f %.0f %.0f"), Count.Chests, *Entry.Key->GetName(), Count.WithLoot,
            *Count.TierGroup.ToString(), Location.X, Location.Y, Location.Z);
    }
#endif
}

void ABuildingContainer::InitializeWaitingFloorLoot(UWorld* World, const wchar_t* Why)
{
#if WITH_SERVER_CODE
    if (World)
    {
        // An upgrade writes SearchLootTierGroup, so a container in both lists picks from its upgraded group here, as the
        // build's SetSearchLootTierGroup does: the group, the upgrade, then the tier.
        RollWaitingRandomUpgrades(World);
        RollWaitingTierGroups(World);
    }
    if (!World || PlaylistFloorLootWorld.Get() == World)
    {
        return;
    }
    PlaylistFloorLootWorld = World;
    TArray<FWeakObjectPtr> Waiting = PlaylistWaitingFloorLoot;
    PlaylistWaitingFloorLoot.Empty();
    int32_t Containers = 0;
    FloorLootContainers = 0;
    FloorLootPickups = 0;
    FloorLootLoadedWeapons = 0;
    FloorLootWeaponAmmo = 0;
    FloorLootWaitedContainers = 0;
    for (const FWeakObjectPtr& WeakContainer : Waiting)
    {
        ABuildingContainer* Container = static_cast<ABuildingContainer*>(WeakContainer.Get());
        if (Container && Container->GetWorld() == World && !Container->IsPendingKill() && !Container->bDestroyed)
        {
            Container->InitializeTierGroupData(EFortBuildingPersistentState::GetNew(), true);
            ++Containers;
        }
    }
    AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
    UE_LOG(LogFortBuilding, Log, TEXT("Floor loot: %d containers rolled %s (%d calendar event flag(s) as the playlist loaded): %d spawned %d pickups (%d loaded weapons, %d weapons' ammo)%s"),
        Containers, Why, GameState && AFortGameStateAthena::HasActiveEventNamesAtPlaylistLoad() ? GameState->ActiveEventNamesAtPlaylistLoad.Num() : 0, FloorLootContainers, FloorLootPickups,
        FloorLootLoadedWeapons, FloorLootWeaponAmmo,
        FloorLootWaitedContainers > 0 ? *FString::Printf(TEXT(", %d wait for their level to be shown"), FloorLootWaitedContainers) : TEXT(""));
    FloorLootContainers = 0;
    FloorLootPickups = 0;
    FloorLootLoadedWeapons = 0;
    FloorLootWeaponAmmo = 0;
    FloorLootWaitedContainers = 0;
#endif
}

void ABuildingContainer::OnFloorLootLevelHidden()
{
    // Run on the class default object, as the floor loot containers are gone (bDestroyContainerOnSearch). The delegate
    // doesn't say which level, so every spot whose level is no longer in the world drops its pickups.
    int32_t Spots = 0;
    int32_t Removed = 0;
    TArray<FString> LevelNames;
    for (int32_t SpotIndex = FloorLootSpots.Num() - 1; SpotIndex >= 0; --SpotIndex)
    {
        FFloorLootSpot& Spot = FloorLootSpots[SpotIndex];
        ULevel* Level = static_cast<ULevel*>(Spot.StreamedLevel.Get());
        if (!Spot.bInStreamedLevel || (Level && Level->bIsVisible))
        {
            continue;
        }
        if (Level)
        {
            LevelNames.AddUnique(Level->GetOutermost()->GetName());
        }
        for (const FWeakObjectPtr& Pickup : Spot.Pickups)
        {
            if (AActor* Actor = static_cast<AActor*>(Pickup.Get()); Actor && !Actor->IsPendingKill())
            {
                Actor->K2_DestroyActor();
                ++Removed;
            }
        }
        FloorLootSpots.RemoveAt(SpotIndex);
        ++Spots;
    }
    if (Spots > 0)
    {
        FString Names;
        for (const FString& Name : LevelNames)
        {
            Names += Names.IsEmpty() ? L"" : L", ";
            Names += Name;
        }
        UE_LOG(LogFortBuilding, Log, TEXT("Floor loot: %d pickups of %d containers removed with their level (%s)"), Removed, Spots, *Names);
    }
}

DEFINE_FUNCTION(ABuildingContainer::execOnFloorLootLevelHidden)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingContainer*>(Context)->OnFloorLootLevelHidden();
    P_NATIVE_END;
}

bool ABuildingContainer::IsLootTierGroupZeroed()
{
    const FName TierGroup = GetSearchLootTierGroup(this);
    if (TierGroup.IsNone() || LootTestingData || bAlwaysMaintainLoot)
    {
        return false;
    }
    TArray<FFortLootTierRow> Rows;
    float TotalWeight = 0.0f;
    UFortLootTier::GetLootTierRows(Rows, TotalWeight, TierGroup, GetWorldManager() ? GetWorldLevel() : -1, -1, StaticGameplayTags, ELootQuotaLevel::GetUnlimited());
    return Rows.Num() > 0 && TotalWeight <= 0.0f;
}

bool ABuildingContainer::RollLootTierAgain(int32_t WorldLevel)
{
    FName PickedKey;
    int32_t LootTier = -1;
    UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, GetSearchLootTierGroup(this), WorldLevel, -1, StaticGameplayTags);
    ContainerLootTierKey = PickedKey;
    if (!PickedKey.IsNone())
    {
        SelectMeshSet(LootTier);
    }
    // As InitializeTierGroupData's roll of a new container: a tier that drops nothing (the match's playlist has no
    // live row in the group: Sniper Shootout's Loot_AthenaAmmoLarge, every weight 0, on 1.11 to 3.2) leaves the
    // container searched and hidden, so it doesn't stand there opening onto nothing (CoreV2 #216).
    // SetSearched and HideContainer are slots found with SpawnLoot's (Finder::ResolveBuildingLootLive).
    static const bool bCanEmpty = Natives::ABuildingContainer_SpawnLootIndex >= 0 || Finder::ResolveBuildingLootLive();
    const bool bDropsNothing = bCanEmpty && !bAlwaysMaintainLoot && !UFortLootTier::ShouldDropLoot(PickedKey, L"ABuildingContainer::RollLootTierAgain");
    if (bDropsNothing)
    {
        ContainerLootTierKey = FName();
        SetSearched(nullptr);
        AFortWorldManager* WorldManager = GetWorldManager();
        if (bPersistToWorld && WorldManager)
        {
            UpdateActorRecord(WorldManager, EFortBuildingPersistentState::GetSearched(), false);
        }
        if (!bAlwaysShowContainer)
        {
            HideContainer();
        }
    }
    UpdateReplicatedLootTier(this);
    return !bDropsNothing;
}

void ABuildingContainer::RollAthenaLootAgain(UWorld* World)
{
#if WITH_SERVER_CODE
    // AFortGameModeAthena::ApplyPlaylistDataTables copies the playlist's rows over the default tables when the match is
    // assigned, after the world rolled its chests' and ammo boxes' tiers and spawned its floor loot (at its creation, from
    // the tables the map URL's playlist had). What is rolled when searched (chests, ammo boxes, supply drops) reads the
    // tables then; the rest is rolled again here: each container's tier, and the floor loot, its earlier pickups removed.
    AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const int32_t WorldLevel = GameState && GameState->WorldManager ? static_cast<int32_t>(GameState->WorldLevel) : -1;

    if (World)
    {
        RollWaitingRandomUpgrades(World);
    }
    // Every container picks its tier again here.
    PlaylistWaitingTierGroups.Empty();
    int32_t Containers = 0;
    int32_t Emptied = 0;
    for (TObjectIterator<ABuildingContainer> It; It; ++It)
    {
        ABuildingContainer* Container = *It;
        if (Container->GetWorld() != World || Container->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)) || Container->bDestroyed
            || static_cast<FName>(Container->ContainerLootTierKey).IsNone() || Container->LootTestingData)
        {
            continue;
        }
        if (CanRollRandomUpgrade(Container))
        {
            const float* RolledChance = RolledRandomUpgradeChances.Find(static_cast<FName>(Container->SearchLootTierGroup));
            ApplyRandomUpgradeAgain(Container, RolledChance ? *RolledChance : 0.0f);
        }
        if (!Container->RollLootTierAgain(WorldLevel))
        {
            ++Emptied;
        }
        ++Containers;
    }

    FloorLootContainers = 0;
    FloorLootPickups = 0;
    FloorLootLoadedWeapons = 0;
    FloorLootWeaponAmmo = 0;
    int32_t Removed = 0;
    // The spots there are now: one a roll streams in has just rolled with these tables.
    const int32_t SpotCount = FloorLootSpots.Num();
    for (int32_t SpotIndex = 0; SpotIndex < SpotCount; ++SpotIndex)
    {
        FFloorLootSpot& Spot = FloorLootSpots[SpotIndex];
        if (Spot.World.Get() != World)
        {
            continue;
        }
        for (const FWeakObjectPtr& Pickup : Spot.Pickups)
        {
            if (AActor* Actor = static_cast<AActor*>(Pickup.Get()))
            {
                Actor->K2_DestroyActor();
                ++Removed;
            }
        }
        Spot.Pickups.Reset();
        SpawnFloorLootAt(SpotIndex, World, WorldLevel);
    }
    UE_LOG(LogFortBuilding, Log, TEXT("Loot rolled again (loot level %d): %d containers' tiers (%d drop nothing now, searched and hidden); floor loot: %d pickups removed, %d containers spawned %d pickups (%d loaded weapons, %d weapons' ammo)"),
        WorldLevel, Containers, Emptied, Removed, FloorLootContainers, FloorLootPickups, FloorLootLoadedWeapons, FloorLootWeaponAmmo);
    LogRandomUpgrades(World);
    FloorLootContainers = 0;
    FloorLootPickups = 0;
    FloorLootLoadedWeapons = 0;
    FloorLootWeaponAmmo = 0;
#endif
}

void ABuildingContainer::PostLoad()
{
    PostLoadOG(this);
#if WITH_SERVER_CODE
    if (HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
    {
        return;
    }
    const FName LootTierKey = ContainerLootTierKey;
    if (!LootTierKey.IsNone())
    {
        SelectMeshSet(LootTierKey);
    }
    UpdateReplicatedLootTier(this);
#endif
}

static float& SavedReservedRandomValue(ABuildingContainer* Container)
{
    // Up to 3.1 the container has no SavedReservedRandomValueResult: Core keeps the value for the one call.
    static float Saved = 0.0f;
    return ABuildingContainer::HasSavedReservedRandomValueResult() ? Container->GetMember_SavedReservedRandomValueResult() : Saved;
}

void ABuildingContainer::PostUpdate(EFortBuildingPersistentState State, FFortBuildingRandomList* RandomList)
{
#if WITH_SERVER_CODE
    // As 3.2 (0xA364A0) does it. Up to 3.1 the roll was in PostUpdate itself.
    ABuildingSMActor::PostUpdate(State, RandomList);
    SavedReservedRandomValue(this) = (RandomList ? RandomList->Next() : 0.0f) * 1.0f + 0.00000001f;
    InitializeTierGroupData(State, false);
#endif
}

void ABuildingContainer::InitializeTierGroupData(EFortBuildingPersistentState State, bool bInitializeAgain)
{
#if WITH_SERVER_CODE
    // The loot tables are the match's playlist's from the world's first roll on.
    if (AFortGameModeAthena* AthenaGameMode = AFortGameModeAthena::GetCurrent(this))
    {
        AthenaGameMode->ApplyPlaylistDataTablesOnce();
    }

    if (StartsAlreadySearched(this))
    {
        if (State == EFortBuildingPersistentState::GetNew() && (WaitForLevelShown(this) || WaitForPlaylistData(this)))
        {
            return;
        }
        if (State == EFortBuildingPersistentState::GetNew())
        {
            SpawnFloorLoot();
        }
        ContainerLootTierKey = FName();
        SetSearched(nullptr);
        AFortWorldManager* WorldManager = GetWorldManager();
        if (bPersistToWorld && WorldManager)
        {
            UpdateActorRecord(WorldManager, EFortBuildingPersistentState::GetSearched(), false);
        }
        // With bDestroyContainerOnSearch set, HideContainer takes its destroy branch.
        HideContainer();
        return;
    }

    // Core's: the game's own PostUpdate rolls the random upgrade after this function, and only once the playlist's data is
    // loaded, which comes after the world is created; the server code that rolled the waiting containers then and chose
    // their tier again (this function's bInitializeAgain) is stripped. It is rolled here instead, ahead of the tier that
    // picks the mesh set; the clients get that from ReplicatedLootTier and AltMeshIdx (OnRep_LootTier, 11.01 0x14D89F0).
    // A world created before its match's playlist is known rolls it as that playlist comes (RollWaitingRandomUpgrades).
    // One that comes in later is rolled by its own PostUpdate, and only its tier is left to Core.
    if (State == EFortBuildingPersistentState::GetNew() && RollsOwnRandomUpgrade(this))
    {
        PickTierAfterOwnRandomUpgrade(this);
    }
    else if (State == EFortBuildingPersistentState::GetNew() && !WaitForRandomUpgrade(this))
    {
        ApplyRandomUpgrade(this);
    }

    // Battle Royale rolls its own groups (Loot_Treasure -> Loot_AthenaTreasure, Loot_Ammo -> Loot_AthenaAmmoLarge). With
    // Save the World's, the roll gave no loot tier in a Battle Royale match and every chest and ammo box started searched.
    const FName TierGroup = GetSearchLootTierGroup(this);
    const bool bAthena = AFortGameModeAthena::GetCurrent(this) != nullptr;
    if (State == EFortBuildingPersistentState::GetNew())
    {
        float ShowChance = 0.0f;
        const bool bSpawnAllLoot = FParse::Param(FCommandLine::Get(), L"SpawnAllLoot");
        if (bSpawnAllLoot)
        {
            ShowChance = 1.0f;
        }

        if (!static_cast<FName>(SearchLootTierGroup).IsNone())
        {
            ShowChance = 1.0f;
            AFortWorldManager* WorldManager = GetWorldManager();
            int32_t LootTier = -1;
            // The world loot quota picks from Save the World's groups.
            const FChosenQuotaInfo& ChosenQuota = SearchLootTierChosenQuotaInfo;
            if (ChosenQuota.IsSet() && !bAthena)
            {
                ContainerLootTierKey = ChosenQuota.GetLootTierKey();
                LootTier = ChosenQuota.LootTier;
            }
            else
            {
                FName PickedKey = ContainerLootTierKey;
                UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, TierGroup, WorldManager ? GetWorldLevel() : -1, -1, StaticGameplayTags);
                ContainerLootTierKey = PickedKey;
            }
            SelectMeshSet(LootTier);

            EFortBuildingPersistentState NewState = EFortBuildingPersistentState::GetDefault();
            if (!bSpawnAllLoot && !bAlwaysMaintainLoot && !UFortLootTier::ShouldDropLoot(ContainerLootTierKey, L"ABuildingContainer::PostUpdate"))
            {
                ContainerLootTierKey = FName();
                NewState = EFortBuildingPersistentState::GetSearched();
                SetSearched(nullptr);
                if (!bAlwaysShowContainer)
                {
                    ShowChance = 0.0f;
                }
            }

            if (bPersistToWorld && WorldManager)
            {
                if (AltMeshIdx != -1)
                {
                    UpdateActorRecord(WorldManager, NewState, true);
                }
                else if (NewState == EFortBuildingPersistentState::GetSearched())
                {
                    UpdateActorRecord(WorldManager, NewState, false);
                }
            }
        }

        if (SavedReservedRandomValue(this) > ShowChance)
        {
            HideContainer();
            ContainerLootTierKey = FName();
        }
        // It has its mesh and stands where it would, with nothing in it.
        else if (!bAthena && !static_cast<FName>(ContainerLootTierKey).IsNone() && StartsAlreadySearchedInZone(this))
        {
            ContainerLootTierKey = FName();
            SetSearched(nullptr);
            AFortWorldManager* WorldManager = GetWorldManager();
            if (bPersistToWorld && WorldManager)
            {
                UpdateActorRecord(WorldManager, EFortBuildingPersistentState::GetSearched(), AltMeshIdx != -1);
            }
        }
        UE_LOG(LogFortBuilding, Verbose, TEXT("ABuildingContainer::PostUpdate() on new container Container: %s, ContainerLootTierKey: %s, AltMeshIdx: %d"), *GetName(), *static_cast<FName>(ContainerLootTierKey).ToString(), static_cast<int32_t>(AltMeshIdx));
    }
    else
    {
        const FName LootTierKey = ContainerLootTierKey;
        if (!LootTierKey.IsNone())
        {
            SelectMeshSet(LootTierKey);
        }
        else
        {
            int32_t LootTier = -1;
            FName PickedKey = ContainerLootTierKey;
            UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, TierGroup, GetWorldLevel(), -1, StaticGameplayTags);
            ContainerLootTierKey = PickedKey;
            SelectMeshSet(LootTier);
        }
        if (State == EFortBuildingPersistentState::GetSearched())
        {
            SetSearched(nullptr);
        }
        UE_LOG(LogFortBuilding, Verbose, TEXT("ABuildingContainer::PostUpdate() Container: %s, ContainerLootTierKey: %s, AltMeshIdx: %d"), *GetName(), *static_cast<FName>(ContainerLootTierKey).ToString(), static_cast<int32_t>(AltMeshIdx));
    }
    UpdateReplicatedLootTier(this);
#endif
}

// The group of the container's first enabled LootTierGroupTagOverrideData the looter's tags match, else none. Nothing intact
// reads the member (15.10: only the constructor and the destructor), so its reader went with the search; best guess from
// its names: the group is picked for the player who opens the container.
static FName GetLootTierGroupTagOverride(ABuildingContainer* Container, UAbilitySystemComponent* LooterAbilitySystem)
{
    if (!LooterAbilitySystem || !ABuildingContainer::HasLootTierGroupTagOverrideData())
    {
        return FName();
    }
    TStructArray<FLootTierGroupTagOverride>& Overrides = Container->LootTierGroupTagOverrideData;
    FGameplayTagContainer LooterTags;
    if (Overrides.Num() > 0)
    {
        LooterAbilitySystem->GetOwnedGameplayTags(LooterTags);
    }
    for (int32_t Index = 0; Index < Overrides.Num(); ++Index)
    {
        FLootTierGroupTagOverride& Override = Overrides[Index];
        if (Override.IsEnabled.GetValueAtLevel(0.0f) > 0.0f && UBlueprintGameplayTagLibrary::DoesContainerMatchTagQuery(LooterTags, Override.PlayerTagQuery))
        {
            return Override.OverrideLootTierGroup;
        }
    }
    return FName();
}

bool ABuildingContainer::SpawnLoot(AFortPawn* Looter, uint8_t InPickupSourceTypeFlag, uint8_t InPickupSpawnSource)
{
#if WITH_SERVER_CODE
    // Each pickup comes out marked with where it came from: InPickupSourceTypeFlag or'd into its PickupSourceTypeFlags
    // and InPickupSpawnSource as its PickupSpawnSource (FFortCreatePickupData, 7.20's CreateFromData 0x114BC20 copies
    // both), the values the game's interaction hands SpawnLoot (Container, Unset).
    const int32_t PickupSourceTypeFlags = AFortPickup::HasPickupSourceTypeFlags() ? static_cast<int32_t>(InPickupSourceTypeFlag) : -1;
    // From 10.10 the container's OnDeathServer opens it once it is destroyed, with the instigator's player pawn or none
    // (Finder::ContainerOpensOnDestruction). Otherwise a destroyed container (Battle Royale's chests and ammo boxes the
    // match doesn't spawn, #205) has nothing to search. A standing container opens without a looter too: 12.00's
    // Season 12 locks (BGA_Athena_Lock_Parent_C::OpenContainers) call BP_SpawnLoot(nullptr) on their chest, and the
    // game's IsAlreadySearched (0x19DD1A0) and SetSearched (0x19E44D0) don't need one.
    const bool bOpenedByDeath = bDestroyed && Finder::ContainerOpensOnDestruction();
    if (Role < ROLE_Authority || (bDestroyed && !bOpenedByDeath))
    {
        return false;
    }

    bool bSpawnedLoot = false;
    ForceNetUpdate();
    const FTransform ContainerTransform = GetTransform();
    const bool bAthena = AFortGameModeAthena::GetCurrent(this) != nullptr;
    if (!IsAlreadySearched(Looter))
    {
        AFortWorldManager* WorldManager = GetWorldManager();
        // A Battle Royale container whose tier was never rolled (no PostUpdate) rolls its redirected group now; a destroyed
        // one without a tier is one the match culled (#205), unless a Blueprint spawned it: InitializeKismetSpawnedBuildingActor
        // (14.40 slot 0x103) runs no PostUpdate, and 14.40's candy buckets (B_Athena_Spawner_CandyBucket) can only be destroyed.
        // Best guess: Epic likely rolled the tier as the container was spawned. Creative's are left as they were, and one that
        // nobody destroyed (no looter: the match or a Blueprint took it away) has nothing to drop.
        // The map's faction chests have no tier either until they are searched (#1247): their class names no group, their Blueprint
        // sets it as the match starts (execSetSearchLootTierGroup). The culled ones' classes name theirs. They need no looter: a
        // piece placed into one kills it with nobody's name (StructuralSupport), and a cull doesn't get here (OnDeathServer).
        const ABuildingContainer* const ClassDefault = static_cast<const ABuildingContainer*>(GetClass()->GetDefaultObject(false));
        const bool bGroupSetInMatch = ClassDefault && static_cast<FName>(ClassDefault->SearchLootTierGroup).IsNone() && !static_cast<FName>(SearchLootTierGroup).IsNone();
        const bool bBroken = bDestroyed && (bGroupSetInMatch || (Looter && !IsNetStartupActor())) && !AFortPlayerControllerAthena::IsCreativeMatch(this);
        if (bAthena && (!bDestroyed || bBroken) && !LootTestingData && static_cast<FName>(ContainerLootTierKey).IsNone())
        {
            FName PickedKey;
            int32_t LootTier = -1;
            UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, GetSearchLootTierGroup(this), WorldManager ? GetWorldLevel() : -1, -1, StaticGameplayTags);
            ContainerLootTierKey = PickedKey;
        }
        // A container without a tier has nothing to override: it is one the match emptied.
        const FName OverrideTierGroup = !LootTestingData && !static_cast<FName>(ContainerLootTierKey).IsNone() ? GetLootTierGroupTagOverride(this, Looter ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Looter) : nullptr) : FName();
        if (!OverrideTierGroup.IsNone())
        {
            FName PickedKey;
            int32_t LootTier = -1;
            if (UFortKismetLibrary::PickLootTierKeyAndLootTierFromTierGroup(PickedKey, LootTier, OverrideTierGroup, WorldManager ? GetWorldLevel() : -1, -1, StaticGameplayTags))
            {
                ContainerLootTierKey = PickedKey;
            }
        }
        const FVector SpawnLocation = bAthena ? GetAthenaLootSpawnLocation(this) : ContainerTransform.TransformPosition(LootSpawnLocation);
        const FRotator SpawnRotation(0.0f, 0.0f, 0.0f);
        UWorld* World = GetWorld();
        UScriptStruct* EntryStruct = FFortItemEntry::StaticStruct();

        if (UFortWorldItemDefinition* TestingData = LootTestingData)
        {
            TArray<uint8_t> EntryStorage;
            EntryStorage.AddZeroed(EntryStruct->GetStructureSize());
            FFortItemEntry* Entry = reinterpret_cast<FFortItemEntry*>(EntryStorage.GetData());
            FFortItemEntry::Construct(Entry, TestingData, 1, 0);
            ApplyLootedDurability(*Entry, TestingData, LootedWeaponsDurabilityModifier);
            if (bAthena)
            {
                Entry->LoadFullClip();
            }
            if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, *Entry, &SpawnLocation, &SpawnRotation, nullptr, nullptr, PickupSourceTypeFlags, InPickupSpawnSource, false, this))
            {
                if (Looter)
                {
                    Pickup->SetPickupTarget(Looter, -1.0f, FVector(0.0f, 0.0f, 1.0f), true);
                }
                bSpawnedLoot = true;
            }
            EntryStruct->DestroyStruct(Entry);
        }
        else if (!static_cast<FName>(ContainerLootTierKey).IsNone())
        {
            TStructArray<FFortItemEntry> LootDrops{};
            const int32_t LootLevel = WorldManager ? GetWorldLevel() : -1;
            if (bAthena)
            {
                LogAthenaLootLevel(this, LootLevel);
            }
            // A Battle Royale search picks once for each of the match's playlist's loot drop rounds (5.10's Playground: 3).
            PickLootDropRounds(World, LootDrops, bAthena ? GetLootDropRounds(World) : 1, LootLevel, ContainerLootTierKey, Looter ? UAbilitySystemBlueprintLibrary::GetAbilitySystemComponent(Looter) : nullptr,
                StaticGameplayTags);

            AFortPlayerController* LooterController = Looter ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Looter->Controller))) : nullptr;
            ModifyLootDrops(LootDrops, LooterController);
            AFortPickup::CombineItemEntries(LootDrops, LooterController ? static_cast<AFortInventory*>(LooterController->WorldInventory) : nullptr);
            const bool bToss = bAthena || TossesLoot(this);
            const FVector FinalLocation = bToss ? GetAthenaLootFinalLocation(this) : FVector(0.0f, 0.0f, 0.0f);
            HighestRarity = 0;
            for (int32_t Index = 0; Index < LootDrops.Num(); ++Index)
            {
                FFortItemEntry& Entry = LootDrops[Index];
                UFortItemDefinition* ItemDefinition = Entry.ItemDefinition;
                UFortWorldItemDefinition* WorldItemDefinition = Cast<UFortWorldItemDefinition>(ItemDefinition);
                if (!WorldItemDefinition)
                {
                    UE_LOG(LogFortBuilding, Warning, TEXT("Attempted to spawn non-world item %s!"), ItemDefinition ? *ItemDefinition->GetName() : TEXT("None"));
                    continue;
                }

                HighestRarity = FMath::Max(static_cast<uint8_t>(HighestRarity), WorldItemDefinition->GetRarity());
                ApplyLootedDurability(Entry, WorldItemDefinition, LootedWeaponsDurabilityModifier);
                if (bAthena)
                {
                    // Battle Royale's looted weapons come loaded (#85); the ammo for them is the loot package's own drop, and
                    // from 11.00 the pickup SpawnWeaponAmmo tosses from the container after the weapon.
                    Entry.LoadFullClip();
                }
                // The container is the pickup's spawn owner, as in the game's own container spawns (12.30's
                // ABuildingCustomizableSpawnContainer::SpawnLoot 0xFFFF8009200EE570 passes itself to CreateFromData);
                // this SpawnLoot is compiled out, so that's Epic's likely call here too.
                if (AFortPickup* Pickup = AFortPickup::CreatePickup(World, Entry, &SpawnLocation, &SpawnRotation, nullptr, nullptr, PickupSourceTypeFlags, InPickupSpawnSource, false, this))
                {
                    if (bToss && bAthena && UFortKismetLibrary::HasTossPickupFromContainer() && Member_LootTossDirection_Athena.IsAvailable() && Member_LootTossSpeed_Athena.IsAvailable()
                        && Member_LootTossConeHalfAngle_Athena.IsAvailable())
                    {
                        // Where the build has its container toss (12.21+), the loot leaves through it, in its fan rather
                        // than Core's random cone, and doesn't combine when it lands (the toss leaves
                        // bCombinePickupsWhenTossCompletes off). Epic's search, compiled out, likely made this call
                        // for each item; Step is the item's index.
                        const bool bHideMinimap = Member_bForceHidePickupMinimapIndicator.IsAvailable() && bForceHidePickupMinimapIndicator;
                        UFortKismetLibrary::TossPickupFromContainer(World, this, Pickup, LootDrops.Num(), Index, LootTossConeHalfAngle_Athena, LootTossDirection_Athena, LootTossSpeed_Athena, bHideMinimap);
                    }
                    else if (bToss)
                    {
                        Pickup->TossFromContainer(FinalLocation, GetAthenaLootTossVelocity(this));
                    }
                    else if (Looter)
                    {
                        const FVector Direction = UKismetMathLibrary::RandomUnitVectorInCone(FVector(0.0f, 0.0f, 1.0f), 0.2617994f);
                        const float FlyTime = Pickup->GetFlyTime() + static_cast<float>(Index) * 0.3f;
                        Pickup->SetPickupTarget(Looter, FlyTime, Direction, true);
                    }
                    OnPickupSpawn(Pickup, LooterController);
                    bSpawnedLoot = true;
                    if (bAthena)
                    {
                        SpawnWeaponAmmo(World, WorldItemDefinition, StaticGameplayTags, SpawnLocation, static_cast<uint8_t>(PickupSourceTypeFlags >= 0 ? PickupSourceTypeFlags : 0), InPickupSpawnSource);
                    }
                }
            }

            LootDrops.Empty();
        }

        if (AFortPlayerStateZone* PlayerState = Looter ? Cast<AFortPlayerStateZone>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(Looter->PlayerState))) : nullptr)
        {
            PlayerState->ModifyStat(EFortReplicatedStat::GetContainersLooted(), 1, 1, ContainerTransform.GetLocation());
        }

        const float NoiseRange = LootNoiseRange;
        if (NoiseRange > 0.0f && Looter)
        {
            UFortAIFunctionLibrary::MakeNoiseEventAtLocation(Looter, NoiseRange, ContainerTransform.GetLocation(), FName());
        }

        if (!bDestroyed)
        {
            SetSearched(Looter);
            if (bPersistToWorld && WorldManager)
            {
                UpdateActorRecord(WorldManager, EFortBuildingPersistentState::GetSearched(), false);
            }
            // With bDestroyContainerOnSearch set, HideContainer takes its destroy branch.
            if (bDestroyContainerOnSearch)
            {
                HideContainer();
            }
        }
        // Epic's player bots (11.00+) stop looking for it (UFortServerBotManagerAthena::RemoveLootActor). Where OnCeaseRelevant
        // is restored, SetSearched's SetContainerSearched ends on it (a destroyed one had it from HandleDestroyed).
        if (UAthenaAIServiceLoot* const LootService = bAthena && !bOnCeaseRelevantRestored ? UAthenaAIServiceLoot::GetCurrent(GetWorld()) : nullptr)
        {
            LootService->UnregisterChestLoot(*this);
        }
        else if (UFortServerBotManagerAthena* const BotManager = bAthena && !bOnCeaseRelevantRestored ? UFortServerBotManagerAthena::GetServerBotManager(this) : nullptr)
        {
            BotManager->RemoveLootActor(this);
        }
    }

    if (!Looter)
    {
        return bSpawnedLoot;
    }
    const FVector LooterLocation = Looter->GetTransform().GetLocation();
    const FVector ContainerLocation = ContainerTransform.GetLocation();
    FVector BounceNormal(LooterLocation.X - ContainerLocation.X, LooterLocation.Y - ContainerLocation.Y, 0.0f);
    const float SizeSquared = BounceNormal.SizeSquared();
    if (SizeSquared > 0.00000001f)
    {
        BounceNormal = BounceNormal * FMath::InvSqrt(SizeSquared);
    }
    FFortSearchBounceData& Bounce = SearchBounceData;
    Bounce.BounceNormal = BounceNormal;
    Bounce.SearchAnimationCount = Bounce.SearchAnimationCount + 1;
    BounceContainer();
    return bSpawnedLoot;
#else
    return false;
#endif
}

// The faction chests' Blueprint sets their group (Loot_AthenaTreasure_Blue, _Red, _White) once the playlist's data is
// ready. Epic's goes on to AthenaPostApplyPlaylistDataTables (21.40 0x149543910 -> 0x14951D270, 14.00 0x21935B0 ->
// 0x21790D0), whose server part that initialized the tier group again (its parameter is bReInitializeTierGroups; most
// likely InitializeTierGroupData(New, true)) is stripped. The pick below is for a container that has a tier by then.
// 14.00's faction chests don't: their class has no group, so PostUpdate leaves the tier None, on the map and in the
// Quinjets (Apollo_3x3_quinjet_a) alike, this returns early and SpawnLoot picks from the new group (all four Quinjets'
// chests opened on a 14.00 server: Loot_AthenaTreasure_Blue_01). The one other caller known, by reading, is the Ancient
// Astronaut's ship (13.30 and 13.40, AthenaQuestActor_SW_Main): it spawns its reward chest, then sets
// Loot_ApolloTreasure_Rare. Where a mode's faction groups weigh 0 (Solid Gold, Close Encounters) the placed ones
// go with the spawn percents (CullChestsWithoutLoot). One that streams in later, as the Quinjets' do in those modes too
// (Default.QuinnJet.Enabled 1), is searched and hidden here, once the match's tables are in.
// The build's own native, with its random upgrade roll, runs first.
DEFINE_FUNCTION(ABuildingContainer::execSetSearchLootTierGroup)
{
    ABuildingContainer* const Container = static_cast<ABuildingContainer*>(Context);
    const FName PreviousGroup = Container->SearchLootTierGroup;
    execSetSearchLootTierGroupOG(Context, TheStack, RESULT_PARAM);
#if WITH_SERVER_CODE
    if (static_cast<FName>(Container->SearchLootTierGroup) == PreviousGroup || Container->Role < ROLE_Authority || Container->bDestroyed || Container->LootTestingData
        || !AFortGameModeAthena::GetCurrent(Container) || Container->IsAlreadySearched(nullptr))
    {
        return;
    }
    // Without a tier yet, PostUpdate or SpawnLoot picks from the new group.
    if (static_cast<FName>(Container->ContainerLootTierKey).IsNone())
    {
        UWorld* const World = Container->GetWorld();
        if (World && PlaylistFloorLootWorld.Get() == World && Container->IsLootTierGroupZeroed())
        {
            RollChangedTierGroup(Container);
        }
        return;
    }
    // On 12.x the Blueprint's playlist-ready event runs inside the game state's OnCurrentPlaylistLoaded broadcast, before
    // bPlaylistDataIsLoaded (12.61 0x1993782; 13.00+ sets it first, 14.00 0x1F5C6B1) and Core's ApplyMatchPlaylist: the
    // pick waits for the match's tables. ApplyMatchPlaylist rolls the world again only where they differ from the
    // world's (Playlist_Trios has none of its own).
    if (IsPlaylistDataPending(Container))
    {
        PlaylistWaitingTierGroups.AddUnique(FWeakObjectPtr(Container));
        return;
    }
    RollChangedTierGroup(Container);
#endif
}

void ABuildingContainer::HookNatives()
{
    UFunction* const Function = FindStaticFunction_SetSearchLootTierGroup();
    if (!Function || !Function->GetNativeFunc() || Function->GetNativeFunc() == &execSetSearchLootTierGroup)
    {
        return;
    }
    execSetSearchLootTierGroupOG = Function->GetNativeFunc();
    Function->SetNativeFunc(&execSetSearchLootTierGroup);
    UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingContainer::SetSearchLootTierGroup: native"));
}

void ABuildingContainer::HookVTables()
{
    if (Natives::ABuildingContainer_SpawnLootIndex < 0 && !Finder::ResolveBuildingLootLive())
    {
        return;
    }
    HookNatives();

    FloorLootLevelShownHandler = ULevel::HasIsVisible() ? StaticClass()->AddNativeFunction(L"OnFloorLootLevelShown", &execOnFloorLootLevelShown) : nullptr;
    FloorLootLevelHiddenHandler = ULevel::HasIsVisible() && ULevelStreaming::HasOnLevelHidden() ? StaticClass()->AddNativeFunction(L"OnFloorLootLevelHidden", &execOnFloorLootLevelHidden) : nullptr;

    const int32_t SpawnLootIndex = Natives::ABuildingContainer_SpawnLootIndex;
    const int32_t PostUpdateIndex = Natives::ABuildingSMActor_PostUpdateIndex;
    const int32_t PostLoadIndex = Natives::ABuildingContainer_PostLoadIndex;
    const uintptr_t StrippedPostUpdate = Natives::ABuildingSMActor_bPostUpdateStripped ? Natives::ABuildingSMActor_PostUpdate : 0;
    const uintptr_t StrippedPostLoad = Natives::ABuildingContainer_bPostLoadStripped ? Natives::ABuildingContainer_PostLoad : 0;
    const int32_t InitializeTierGroupDataIndex = Natives::ABuildingContainer_InitializeTierGroupDataIndex;
    TArray<uintptr_t> RedirectedPostUpdates;
    const uintptr_t LoggedSpawnLootStub = Finder::LoggedSpawnLootStub();
    const auto IsStrippedSpawnLoot = [LoggedSpawnLootStub](uintptr_t Function)
    {
        return Finder::IsStubFunction(Function) || Finder::IsGetWorldStub(Function, 0) || (LoggedSpawnLootStub && Function == LoggedSpawnLootStub);
    };
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        UObject* ClassDefault = Class->IsChildOf(StaticClass()) ? Class->GetDefaultObject(false) : nullptr;
        void** VTable = ClassDefault ? *reinterpret_cast<void***>(ClassDefault) : nullptr;
        if (!VTable)
        {
            continue;
        }

        // 1.2 stubs SpawnLoot (return false) and turns the PostUpdate override into a jump to the logging-only parent.
        // 2.4.2's stub still calls GetWorld when it has authority (Finder::IsGetWorldStub); from 10.30 it logs first
        // (Finder::LoggedSpawnLootStub).
        const uintptr_t SpawnLoot = reinterpret_cast<uintptr_t>(VTable[SpawnLootIndex]);
        if (IsStrippedSpawnLoot(SpawnLoot))
        {
            Hooks::SwapVTable(L"ABuildingContainer::SpawnLoot", VTable, SpawnLootIndex, reinterpret_cast<void*>(&SpawnLootHK));
        }
        // AKeepItemCoreContainer's override tail-jumps to the stubbed parent.
        else if (const uintptr_t SpawnLootEnd = SpawnLoot >= Finder::TextBegin() && SpawnLoot < Finder::TextEnd() ? Finder::FunctionEnd(SpawnLoot) : 0; SpawnLootEnd > SpawnLoot + 5 && *reinterpret_cast<const uint8_t*>(SpawnLootEnd - 5) == 0xE9
                 && IsStrippedSpawnLoot(Finder::RelativeTarget(SpawnLootEnd - 5, 1, 5)))
        {
            Hooks::RedirectCall(L"ABuildingContainer::SpawnLoot (Super)", reinterpret_cast<uint8_t*>(SpawnLootEnd - 5), reinterpret_cast<void*>(&SpawnLootHK));
        }

        const uintptr_t PostUpdate = reinterpret_cast<uintptr_t>(VTable[PostUpdateIndex]);
        // 2.4.2's override calls the stripped parent, then GetWorld (Finder::IsGetWorldStub).
        const bool bJumpsToStripped = StrippedPostUpdate && *reinterpret_cast<const uint8_t*>(PostUpdate) == 0xE9 && Finder::RelativeTarget(PostUpdate, 1, 5) == StrippedPostUpdate;
        if (StrippedPostUpdate && (PostUpdate == StrippedPostUpdate || bJumpsToStripped || Finder::IsGetWorldStub(PostUpdate, StrippedPostUpdate)))
        {
            Hooks::SwapVTable(L"ABuildingContainer::PostUpdate", VTable, PostUpdateIndex, reinterpret_cast<void*>(&PostUpdateHK));
        }
        // 3.2 keeps PostUpdate (Finder::ResolveBuildingLootLive) and strips InitializeTierGroupData, where the tier and
        // mesh are rolled: with neither, every container kept its placeholder mesh and no loot tier (#239, #240). The
        // kept PostUpdate's Super call goes to the stripped ABuildingSMActor::PostUpdate, as the other buildings' do.
        else if (InitializeTierGroupDataIndex >= 0)
        {
            const uintptr_t InitializeTierGroupData = reinterpret_cast<uintptr_t>(VTable[InitializeTierGroupDataIndex]);
            if (Finder::IsGetWorldTail(InitializeTierGroupData) || Finder::IsStubFunction(InitializeTierGroupData) || Finder::IsGetWorldStub(InitializeTierGroupData, 0))
            {
                Hooks::SwapVTable(L"ABuildingContainer::InitializeTierGroupData", VTable, InitializeTierGroupDataIndex, reinterpret_cast<void*>(&InitializeTierGroupDataHK));
            }
            const uintptr_t PostUpdateEnd = StrippedPostUpdate && PostUpdate >= Finder::TextBegin() && PostUpdate < Finder::TextEnd() ? Finder::FunctionEnd(PostUpdate) : 0;
            if (PostUpdateEnd && !RedirectedPostUpdates.Contains(PostUpdate))
            {
                RedirectedPostUpdates.Add(PostUpdate);
                for (const auto& [Site, Target] : Finder::DirectCalls(PostUpdate, PostUpdateEnd))
                {
                    if (Target == StrippedPostUpdate)
                    {
                        Hooks::RedirectCall(L"ABuildingContainer::PostUpdate (Super)", reinterpret_cast<uint8_t*>(Site), reinterpret_cast<void*>(&PostUpdateSuperHK));
                    }
                }
            }
        }

        if (StrippedPostLoad && reinterpret_cast<uintptr_t>(VTable[PostLoadIndex]) == StrippedPostLoad)
        {
            PostLoadOG = reinterpret_cast<decltype(PostLoadOG)>(StrippedPostLoad);
            Hooks::SwapVTable(L"ABuildingContainer::PostLoad", VTable, PostLoadIndex, reinterpret_cast<void*>(&PostLoadHK));
        }

        // The slot is shared with every other stub (nullsub), so each container vtable that still has it is swapped.
        const int32_t OnCeaseRelevantIndex = Natives::ABuildingContainer_OnCeaseRelevantIndex;
        if (OnCeaseRelevantIndex >= 0 && Finder::IsStubFunction(reinterpret_cast<uintptr_t>(VTable[OnCeaseRelevantIndex])))
        {
            bOnCeaseRelevantRestored |= Hooks::SwapVTable(L"ABuildingContainer::OnCeaseRelevant", VTable, OnCeaseRelevantIndex, reinterpret_cast<void*>(&OnCeaseRelevantHK));
        }
    }
}

void ABuildingContainer::LogWorldContainers(UWorld* World)
{
    // What the world's creation left the containers as. A tiered container that is still there with no mesh index keeps
    // its placeholder mesh on every client (#61); one that rolled no loot was destroyed and waits in the net driver's
    // destroyed startup actors until each client has its level.
    int32_t Containers = 0;
    int32_t WithLootTier = 0;
    int32_t Tiered = 0;
    int32_t TieredWithMesh = 0;
    int32_t TieredDormant = 0;
    ABuildingContainer* FirstWithoutMesh = nullptr;
    for (TObjectIterator<ABuildingContainer> It; It; ++It)
    {
        ABuildingContainer* Container = *It;
        if (Container->GetWorld() != World || Container->HasAnyFlags(static_cast<EObjectFlags>(RF_ClassDefaultObject | RF_ArchetypeObject)))
        {
            continue;
        }
        ++Containers;
        WithLootTier += static_cast<FName>(Container->ContainerLootTierKey).IsNone() ? 0 : 1;
        const TStructArray<FTierMeshSets>& TierMeshSets = Container->AlternateMeshes;
        if (TierMeshSets.Num() <= 0)
        {
            continue;
        }
        ++Tiered;
        TieredDormant += Container->NetDormancy == DORM_Initial ? 1 : 0;
        if (Container->AltMeshIdx != -1)
        {
            ++TieredWithMesh;
        }
        else if (!FirstWithoutMesh)
        {
            FirstWithoutMesh = Container;
        }
    }

    UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
    const int32_t DestroyedActors = NetDriver ? NetDriver->DestroyedStartupOrDormantActors.Num() : -1;
    UE_LOG(LogFortBuilding, Log, TEXT("World containers: %d (%d with a loot tier); tiered %d: %d with a mesh, %d initially dormant, first without a mesh %s in %s; %d destroyed startup or dormant actors to send"),
        Containers, WithLootTier, Tiered, TieredWithMesh, TieredDormant, *GetNameSafe(FirstWithoutMesh), FirstWithoutMesh ? *GetNameSafe(FirstWithoutMesh->GetOutermost()) : TEXT("-"), DestroyedActors);
    LogRandomUpgrades(World);
    // The floor loot this world's creation spawned. A Battle Royale server loads its map again for every match
    // (AFortGameSessionDedicated::Restart after the match, or when the matchmaking service drops it), and each world
    // spawns its own: the counts start again for the next one.
    if (FloorLootContainers > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Floor loot: %d containers spawned %d pickups (%d loaded weapons%s)%s"), FloorLootContainers, FloorLootPickups, FloorLootLoadedWeapons,
            FloorLootWeaponAmmo > 0 ? *FString::Printf(TEXT(", %d weapons' ammo"), FloorLootWeaponAmmo) : TEXT(""),
            FloorLootWaitedContainers > 0 ? *FString::Printf(TEXT(", %d of the containers once their level was shown"), FloorLootWaitedContainers) : TEXT(""));
    }
    int32_t WaitingFloorLoot = 0;
    for (const FWeakObjectPtr& WeakContainer : PlaylistWaitingFloorLoot)
    {
        UObject* Container = WeakContainer.Get();
        WaitingFloorLoot += Container && Container->GetWorld() == World ? 1 : 0;
    }
    if (WaitingFloorLoot > 0)
    {
        UE_LOG(LogFortBuilding, Log, TEXT("Floor loot: %d containers wait for the match's playlist data (AFortGameStateAthena::bPlaylistDataIsLoaded)"), WaitingFloorLoot);
    }
    FloorLootWeaponAmmo = 0;
    FloorLootWaitedContainers = 0;
    FloorLootContainers = 0;
    FloorLootPickups = 0;
    FloorLootLoadedWeapons = 0;}

void ABuildingContainer::PostLoadHK(ABuildingContainer* This)
{
    This->PostLoad();
}

void ABuildingContainer::PostUpdateHK(ABuildingContainer* This, uint8_t State, FFortBuildingRandomList* RandomList)
{
    This->PostUpdate(EFortBuildingPersistentState{ State }, RandomList);
}

void ABuildingContainer::PostUpdateSuperHK(ABuildingContainer* This, uint8_t State, FFortBuildingRandomList* RandomList)
{
    This->ABuildingSMActor::PostUpdate(EFortBuildingPersistentState{ State }, RandomList);
}

void ABuildingContainer::InitializeTierGroupDataHK(ABuildingContainer* This, uint8_t State, bool bInitializeAgain)
{
    This->InitializeTierGroupData(EFortBuildingPersistentState{ State }, bInitializeAgain);
}

bool ABuildingContainer::SpawnLootHK(ABuildingContainer* This, AFortPawn* Looter, uint8_t InPickupSourceTypeFlag, uint8_t InPickupSpawnSource)
{
    // Only the arguments the build's interaction passes are read (Finder::ResolveBuildingLootLive); before 7.10 its
    // pickups are Container, as the game's interaction says from 7.10 (Core's: earlier builds' SpawnLoot bodies are
    // stripped and the call passes nothing).
    const uint8_t SourceTypeFlag = Natives::ABuildingContainer_bSpawnLootTakesSourceTypeFlag ? InPickupSourceTypeFlag : LootSourceTypeFlag();
    const uint8_t SpawnSource = Natives::ABuildingContainer_bSpawnLootTakesSpawnSource ? InPickupSpawnSource : 0;
    return This->SpawnLoot(Looter, SourceTypeFlag, SpawnSource);
}
