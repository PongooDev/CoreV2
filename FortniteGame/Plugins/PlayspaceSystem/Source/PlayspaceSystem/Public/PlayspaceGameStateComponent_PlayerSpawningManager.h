#pragma once

#include "Components/ActorComponent.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class APlayspace;
struct FPlayspaceUser;

struct FPlayspaceSpawningInfo
{
    DefineUnrealStruct(FPlayspaceSpawningInfo, PlayspaceSystem)

public:
    DefineUStructProperty(FUniqueNetIdRepl, UserId)
    DefineUProperty(TWeakObjectPtr<APlayspace>, RequestingPlayspace)
    DefineUProperty(TWeakObjectPtr<AActor>, SpawnLocationActor)
    DefineUProperty(FVector, SpawnLocation)
    DefineUProperty(FRotator, SpawnRotation)
    DefineUProperty(float, SpawnTimeServer)
    // Both from 14.20.
    DefineOptionalUProperty(FVector, LastLocation)
    DefineOptionalUProperty(float, MinTimeForCameraFadeTransition)
};

class UPlayspaceGameStateComponent_PlayerSpawningManager : public UActorComponent
{
    DefineUnrealClass(UPlayspaceGameStateComponent_PlayerSpawningManager, PlayspaceSystem)

public:
    DefineUStructArrayProperty(FPlayspaceSpawningInfo, SpawningUsersArray)

    // The build's TickComponent (14.40 0x175B5D0) restarts each queued player once PlayerCanRestart lets them, and turns
    // itself off when the queue is empty.
    bool QueueUserToSpawn(const APlayspace* Playspace, const FPlayspaceUser& User);
};
