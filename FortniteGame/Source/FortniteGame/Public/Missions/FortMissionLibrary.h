#pragma once

#include "GameplayTagContainer.h"
#include "Missions/FortObjectiveBase.h"
#include "Misc/Guid.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"

class ABuildingActor;
class AFortPickup;
class AFortPlayerController;
class UFortAIEncounterInfo;
class UFortMissionInfo;
class UFortSchematicItemDefinition;
class UFortWorldItemDefinition;

class UFortMissionLibrary : public UObject
{
    DefineUnrealClass(UFortMissionLibrary, FortniteGame)
    DefineUFunction(ExecuteMissionEvent)
    DefineUFunction(LoadMission)
    DefineUFunction(SpawnAndCollectPlayerPickups)
    DefineUFunction(GiveMissionRewardsToPlayer)
    DefineUFunction(GiveMissionRewardsToPlayerAsPickups)
    DefineUFunction(SpawnMissionItemPickupInWorld)
    DefineUFunction(GiveMissionSchematicItemDirectlyToPlayer)
    DefineUFunction(StopAIEncounter)
    DefineUFunction(FindActorsWithTags)
    DefineUFunction(TeleportPawnNearLocation)

public:
    static void ExecuteMissionEvent(UObject* WorldContextObject, FName EventType, UObject* Params);
    static void ExecuteMissionEvent(UObject* WorldContextObject, FName EventType, const FGuid& MissionGuid, const FGameplayTagContainer& ObjectiveHandle, UObject* Params);
    static void LoadMission(UObject* WorldContextObject, UFortMissionInfo* MissionInfo);
    static void SpawnAndCollectPlayerPickups(UObject* WorldContextObject, AFortPlayerController* PlayerController, const FVector& StartPosition, FName LootTierGroup, int32_t LootTier);

    // The loot LootTierGroup rolls for PlayerController (every player in the world when null), given to their world
    // inventory. Frostnite's Mission_Endless gives each player its starting kit with it as they begin play (#491).
    static void GiveMissionRewardsToPlayer(UObject* WorldContextObject, AFortPlayerController* PlayerController, FName LootTierGroup, int32_t LootTier);
    static void GiveMissionRewardsToPlayerAsPickups(UObject* WorldContextObject, const FGuid& MissionGUID, AFortPlayerController* PlayerController, const FVector& StartPosition, float Radius, FName LootTierGroup, int32_t LootTier);
    static AFortPickup* SpawnMissionItemPickupInWorld(UObject* WorldContextObject, const FGuid& MissionGuid, UFortWorldItemDefinition* ItemDefinition, int32_t NumberToSpawn, const FVector& Position, const FVector& Direction, int32_t OverrideMaxStackCount);
    static bool GiveMissionSchematicItemDirectlyToPlayer(UObject* WorldContextObject, AFortPlayerController* TargetPlayer, const FGuid& MissionGuid, UFortSchematicItemDefinition* SchematicDefinition);
    static void StopAIEncounter(UObject* WorldContextObject, UFortAIEncounterInfo* ActiveEncounter, EFortObjectiveStatus EncounterStopReason);

    // The zone's building actors with all of Tags. Mission_MimicSurvivor looks for the quest marker its survivor waits at.
    static TArray<ABuildingActor*> FindActorsWithTags(UObject* WorldContextObject, const FGameplayTagContainer& Tags);

    DECLARE_FUNCTION(execSpawnAndCollectPlayerPickups);
    DECLARE_FUNCTION(execGiveMissionRewardsToPlayer);
    DECLARE_FUNCTION(execGiveMissionRewardsToPlayerAsPickups);
    DECLARE_FUNCTION(execSpawnMissionItemPickupInWorld);
    DECLARE_FUNCTION(execGiveMissionSchematicItemDirectlyToPlayer);
    DECLARE_FUNCTION(execStopAIEncounter);
    DECLARE_FUNCTION(execFindActorsWithTags);
    DECLARE_FUNCTION(execTeleportPawnNearLocation);

    static void HookNatives();
};
