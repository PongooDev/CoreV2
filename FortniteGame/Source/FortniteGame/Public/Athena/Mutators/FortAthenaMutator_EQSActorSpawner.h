#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Containers/Array.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/Object.h"
#include "UObject/Stack.h"

class AFortAthenaMutator_EQSActorSpawner;
class UEnvQuery;

// 16.40's order: StartSpawningManually takes only 0 (0x468291B).
enum class EEQSActorSpawnerTriggerType : uint8_t
{
    Manual,
    SafeZoneState
};

// What a spawner spawns, and when. 16.00's name for FSafeZoneStateBasedActorSpawnerData; only what the restored half reads.
struct FEQSActorSpawnerData
{
    DefineUnrealStruct(FEQSActorSpawnerData, FortniteGame)
    DefineUProperty(FName, NameId)
    DefineBitfieldUProperty(bEnabled)
    DefineUProperty(uint8_t, SpawningTrigger)
    DefineUProperty(uint8_t, SafeZoneStateToStartSpawning)
    DefineUProperty(int32_t, SafeZoneIndexToSpawnIn)
    DefineUProperty(TArray<UClass*>, SpawnerHelperDestroyActorsInAreaClasses)
    DefineUProperty(UEnvQuery*, BasePlacementQuery)
    DefineUProperty(float, BaseQueryingAttemptIntervalTimeSeconds)

    static bool IsAvailable()
    {
        return StaticStruct() && Member_NameId.IsAvailable() && Member_bEnabled.IsAvailable() && Member_SpawningTrigger.IsAvailable() && Member_SafeZoneStateToStartSpawning.IsAvailable()
            && Member_SafeZoneIndexToSpawnIn.IsAvailable() && Member_SpawnerHelperDestroyActorsInAreaClasses.IsAvailable() && Member_BasePlacementQuery.IsAvailable()
            && Member_BaseQueryingAttemptIntervalTimeSeconds.IsAvailable();
    }
};

// One of the mutator's ActorSpawningDatas at work. 16.40 keeps what it does once started (StartSpawningInternal 0x4682390 to
// StopSpawning 0x46837B0).
class UEQSActorSpawner : public UObject
{
    DefineUnrealClass(UEQSActorSpawner, FortniteGame)

public:
    DefineUProperty(AFortAthenaMutator_EQSActorSpawner*, OwningActorSpawnerMutator)
    DefineUProperty(TArray<UObject*>, SpawnerHelperDestroyActorsInAreaList)

    static bool IsAvailable();
    static bool AddQueryHandlers();

    void Initialize(AFortAthenaMutator_EQSActorSpawner* InOwningMutator, const FEQSActorSpawnerData& InSpawnerData);

private:
    // Its copy of the data, unreflected: the member before OwningActorSpawnerMutator (16.40 +0x38 and +0x298).
    FEQSActorSpawnerData& GetNativeSpawnerData() const;
    void AttemptToStartBaseQuerying();
    DECLARE_FUNCTION(execOnBaseQueryFinished);
};

// Spawns actors, AIs and pickups where its queries find room, by the storm circle's state or as another mutator asks
// (StartSpawningManually). 16.00 to 16.40 lost what makes it work: BeginPlay and EndPlay (slots 0x67, 0x68) only jump to the
// parent's, so nothing makes its ActorSpawners and nothing runs MutatorBasePlacementQuery, whose results the spawners' own queries
// choose from (FortQueryGenerator_MutatorBaseQueryResults). Core's are as 15.30's AFortAthenaMutator_SafeZoneStateBasedActorSpawner.
class AFortAthenaMutator_EQSActorSpawner : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_EQSActorSpawner, FortniteGame)
    DefineUFunction(StartSpawningManually)

public:
    DefineUProperty(UEnvQuery*, MutatorBasePlacementQuery)
    DefineUProperty(float, MutatorBaseQueryingAttemptIntervalTimeSeconds)
    DefineUStructArrayProperty(FEQSActorSpawnerData, ActorSpawningDatas)
    DefineUProperty(TArray<UEQSActorSpawner*>, ActorSpawners)

    static bool IsAvailable();
    static void HookVTables();

    bool StartSpawningManually(FName NameId, int32_t OptionalActivationId);

private:
    void AttemptToStartMutatorBaseQuerying();
    void OnSafeZoneStateChanged(uint8_t NewState);
    DECLARE_FUNCTION(execOnSafeZoneUpdated);
    DECLARE_FUNCTION(execOnMutatorBaseQueryFinished);
    static void BeginPlayHK(AFortAthenaMutator_EQSActorSpawner* This);
};
