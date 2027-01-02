#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"
#include "StructArray.h"

class AActor;
class AFortAthenaMutator_SafeZoneStateBasedActorSpawner;
class UEnvQuery;
class UEnvQueryInstanceBlueprintWrapper;
class UFunction;

// One class a spawner picks from, by Weight.
struct FSafeZoneStateBasedActorSpawnerClassToSpawnData
{
    DefineUnrealStruct(FSafeZoneStateBasedActorSpawnerClassToSpawnData, FortniteGame)
    // The entries with the same one share their turn under bAvoidRepeatClassSpawning.
    DefineUProperty(FName, SharedAssetID)
    DefineUStructProperty(FScalableFloat, Weight)
    // 0 an actor (ActorClassToSpawn), 1 an AI (AISpawnerData).
    DefineUProperty(uint8_t, SpawnActorType)
    DefineUProperty(UClass*, ActorClassToSpawn)
    DefineUProperty(UClass*, AISpawnerData)

    static bool IsAvailable()
    {
        return StaticStruct() && Member_SharedAssetID.IsAvailable() && Member_Weight.IsAvailable() && Member_SpawnActorType.IsAvailable() && Member_ActorClassToSpawn.IsAvailable() && Member_AISpawnerData.IsAvailable();
    }
};

// What a spawner spawns, and when: as the storm circle reaches a state, in one circle or in each.
struct FSafeZoneStateBasedActorSpawnerData
{
    DefineUnrealStruct(FSafeZoneStateBasedActorSpawnerData, FortniteGame)
    DefineUProperty(FName, NameId)
    DefineBitfieldUProperty(bEnabled)
    DefineUProperty(uint8_t, SafeZoneStateToStartSpawning)
    DefineUProperty(int32_t, SafeZoneIndexToSpawnIn)
    DefineUStructProperty(FScalableFloat, DelayBeforeSpawning)
    DefineUStructProperty(FScalableFloat, TimeBetweenSpawns_Min)
    DefineUStructProperty(FScalableFloat, TimeBetweenSpawns_Max)
    DefineUStructProperty(FScalableFloat, TotalActorsToSpawn_Min)
    DefineUStructProperty(FScalableFloat, TotalActorsToSpawn_Max)
    DefineUStructProperty(FScalableFloat, DelayBeforeSpawning_BySafeZoneIndex)
    DefineUStructProperty(FScalableFloat, TimeBetweenSpawns_Min_BySafeZoneIndex)
    DefineUStructProperty(FScalableFloat, TimeBetweenSpawns_Max_BySafeZoneIndex)
    DefineUStructProperty(FScalableFloat, TotalActorsToSpawn_Min_BySafeZoneIndex)
    DefineUStructProperty(FScalableFloat, TotalActorsToSpawn_Max_BySafeZoneIndex)
    // From 15.50.
    DefineUStructProperty(FScalableFloat, bSpawnInCenterOfBuildingGridCell)
    static bool HasSpawnInCenterOfBuildingGridCell() { return Member_bSpawnInCenterOfBuildingGridCell.IsAvailable(); }
    DefineBitfieldUProperty(bAvoidRepeatClassSpawning)
    DefineUStructArrayProperty(FSafeZoneStateBasedActorSpawnerClassToSpawnData, SpawnClassesData)
    DefineUProperty(UEnvQuery*, BasePlacementQuery)
    DefineUProperty(UEnvQuery*, SpawnActorPlacementQuery)
    DefineUProperty(UEnvQuery*, SpawnedActorRemovalQuery)
    DefineUProperty(float, BaseQueryingAttemptIntervalTimeSeconds)
    DefineUProperty(float, SpawnedActorRemovalQueryInterval)

    static bool IsAvailable();
};

// One of the mutator's ActorSpawningDatas at work. The data's copy and the rest of its state aren't reflected (the .cpp keeps them).
class USafeZoneStateBasedActorSpawner : public UObject
{
    DefineUnrealClass(USafeZoneStateBasedActorSpawner, FortniteGame)

public:
    DefineUProperty(AFortAthenaMutator_SafeZoneStateBasedActorSpawner*, OwningActorSpawnerMutator)
    DefineUProperty(TArray<AActor*>, SpawnedActors)

    static bool IsAvailable() { return StaticClass() && Member_OwningActorSpawnerMutator.IsAvailable() && Member_SpawnedActors.IsAvailable(); }
    static bool AddQueryHandlers();

    void Initialize(AFortAthenaMutator_SafeZoneStateBasedActorSpawner* InOwningMutator, int32_t DataIndex);
    void OnSafeZoneStateChanged(uint8_t NewState);

private:
    void AttemptToStartBaseQuerying();
    void HandleQueuedActorSpawn();
    void FindSpawnLocationThenSpawnActor();
    void FindSpawnedActorsToRemove();
    void OnPostActorSpawned(AActor* SpawnedActor);
    void SpawnActorAt(const FVector& SpawnLocation);
    UEnvQueryInstanceBlueprintWrapper* RunQuery(UEnvQuery* Query, uint8_t RunMode, UFunction* Handler, bool bSafeZoneParams);

    DECLARE_FUNCTION(execOnBaseQueryFinished);
    DECLARE_FUNCTION(execOnFindActorSpawnLocationQueryFinished);
    DECLARE_FUNCTION(execRemoveSpawnedActorsQueryFinished);
};

// From 15.30: spawns actors or AIs as the storm circle changes its state (Mando's Bounty's hunters). 15.30 (CL-15341163, vtable
// 0x6F75060) has all of it, and 16.00 to 16.30 as UEQSActorSpawner. 15.50 (CL-15526472, vtable 0x727EEF8, the spawner's 0x727EC58)
// has lost every function of both: BeginPlay and EndPlay (slots 0x67, 0x68) only jump to the parent's. Core's are 15.30's.
class AFortAthenaMutator_SafeZoneStateBasedActorSpawner : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_SafeZoneStateBasedActorSpawner, FortniteGame)

public:
    DefineUStructArrayProperty(FSafeZoneStateBasedActorSpawnerData, ActorSpawningDatas)
    DefineUProperty(TArray<USafeZoneStateBasedActorSpawner*>, ActorSpawners)

    static bool IsAvailable();
    static void HookVTables();

    // The circle the match is in, -1 without a game mode, and its size, -1 without the map's circles.
    int32_t GetSafeZoneIndex() const;
    float GetSafeZoneRadius() const;
    // The Blueprint's events.
    void NotifyActorSpawnPhaseStarted(const FSafeZoneStateBasedActorSpawnerData& Data, int32_t SafeZoneIndex);
    void NotifyActorSpawned(AActor* SpawnedActor, const FSafeZoneStateBasedActorSpawnerData& Data);

private:
    void OnSafeZoneStateChanged(uint8_t NewState);
    static void BeginPlayHK(AFortAthenaMutator_SafeZoneStateBasedActorSpawner* This);
};
