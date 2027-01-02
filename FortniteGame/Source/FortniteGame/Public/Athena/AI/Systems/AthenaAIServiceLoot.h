#pragma once

#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Athena/AI/Systems/AthenaAIServiceManager.h"

class AActor;
class ABuildingContainer;
class AFortAthenaSupplyDrop;
class AFortPickup;

// The loot service's TOctree2, read as 16.00's own searches read it (Finder::HasLootOctreeLayout): the root's context, its nodes
// at +0x30, their elements at +0x50. The other builds' only reader is the game's own code.
struct FAILootOctree
{
    // TOctree2::FindElementsWithBoundsTest over a box (15.50 0x1FF9C30).
    void FindLootActors(const FVector& Center, const FVector& Extent, bool bAvailableLootOnly, TArray<AActor*>& OutLootActors) const;
};

// 13.40+: the loot the bots' UFortAthenaAIBotEvaluator_Loot looks for (UFortServerBotManagerAthena's before). The build's
// OnPlaylistLoaded (CL-14113327 0x1E1CC00) is intact: LookForExistingLootActors (0x1E1E4F0) registers the world's pickups,
// containers, supply drops and trees, and GamePhaseStepChanged is bound. What it registers after that is compiled out:
// each Register function's only caller left is LookForExistingLootActors (21.40 too), and no Unregister function is left.
class UAthenaAIServiceLoot : public UAthenaAIService
{
    DefineUnrealClass(UAthenaAIServiceLoot, FortniteGame)

public:
    DefineUStructArrayProperty(FCachedSupplyDrop, CachedSupplyDrops)

    // Whether this build tracks loot in the service and not in the bot manager.
    static bool IsAvailable() { return StaticClass() != nullptr; }
    static UAthenaAIServiceLoot* GetCurrent(UWorld* World);
    // Only once GetCurrent gave a service.
    const FAILootOctree& GetLootOctree() const;

    // The build's (0x1E27800): a pickup at rest joins the loot octree (or moves in it) as new loot; one still moving is
    // also tracked by UpdateMovingLoots.
    void RegisterPickupLoot(AFortPickup& Pickup);
    // The build's (0x1E27540): refuses the classes in BotBuildingContainerBlacklistDataTable.
    void RegisterChestLoot(ABuildingContainer& Container);
    // The build's (0x1E27CB0) for a supply drop it doesn't have yet; it starts UpdateSupplyDropStatus's timer.
    void RegisterSupplyDrop(AFortAthenaSupplyDrop& SupplyDrop);
    void UnregisterPickupLoot(AFortPickup& Pickup);
    // An opened chest stays in as searched: UFortAthenaAIBotEvaluator_Loot's EvaluateNearestLoot (15.21 0x1FEE0A0) reads
    // that only within the skill set's LootStateEvaluationRadius and then excludes it for good, so a bot can walk up to it.
    void UnregisterChestLoot(ABuildingContainer& Container);
    void UnregisterSupplyDrop(AFortAthenaSupplyDrop& SupplyDrop);

    // Core's: registers what World spawns from now on, and what it spawned since LookForExistingLootActors ran. From
    // UFortServerBotManagerAthena::StartBotMutatorServices, with or without a bots mutator.
    static void StartTrackingSpawnedLoot(UWorld* World);
    static void HookCallSites();

private:
    void RemoveLootActor(AActor& LootActor);
    void BindLootActorDestroyed(AActor& LootActor);
    static void OnLootActorSpawned(AActor* Actor);
    DECLARE_FUNCTION(execOnLootActorDestroyed);
};
