#pragma once

#include "Components/ActorComponent.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"

struct FPlayspaceSpawningInfo;

struct FReplicatedSpawnInfo
{
    DefineUnrealStruct(FReplicatedSpawnInfo, PlayspaceSystem)

public:
    DefineUProperty(FVector, SpawnLocation)
    DefineUProperty(FRotator, SpawnRotation)
    DefineUProperty(float, ServerSpawnTime)
    // Both from 14.20.
    DefineOptionalUProperty(FVector, LastLocation)
    DefineOptionalUProperty(float, MinTimeForCameraFadeTransition)
};

class UPlayspaceControllerComponent_PlayerSpawning : public UActorComponent
{
    DefineUnrealClass(UPlayspaceControllerComponent_PlayerSpawning, PlayspaceSystem)

public:
    // Set by the client's ServerMarkReadyForSpawning, once it has the spawn place's levels.
    DefineBitfieldUProperty(bClientReadyForSpawning)
    DefineUStructProperty(FReplicatedSpawnInfo, ReplicatedSpawnInfo)

    void HandlePlayerQueueForSpawning(const FPlayspaceSpawningInfo& SpawnInfo, bool bExistingQueueUpdated);
};
