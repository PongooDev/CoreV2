#include "pch.h"
#include "PlayspaceControllerComponent_PlayerSpawning.h"
#include "GameFramework/Actor.h"
#include "PlayspaceGameStateComponent_PlayerSpawningManager.h"

void UPlayspaceControllerComponent_PlayerSpawning::HandlePlayerQueueForSpawning(const FPlayspaceSpawningInfo& SpawnInfo, bool bExistingQueueUpdated)
{
#if WITH_SERVER_CODE
    const AActor* const OwnerActor = GetOwner();
    if (!OwnerActor || OwnerActor->Role != ROLE_Authority)
    {
        return;
    }
    // The client's OnRep_ReplicatedSpawnInfo (14.40 0x17628B0) moves its camera there and answers with
    // ServerMarkReadyForSpawning.
    bClientReadyForSpawning = false;
    FReplicatedSpawnInfo& Replicated = ReplicatedSpawnInfo;
    Replicated.ServerSpawnTime = SpawnInfo.SpawnTimeServer;
    Replicated.LastLocation = SpawnInfo.LastLocation;
    Replicated.MinTimeForCameraFadeTransition = SpawnInfo.MinTimeForCameraFadeTransition;
    const TWeakObjectPtr<AActor> SpawnLocationActor = SpawnInfo.SpawnLocationActor;
    if (const AActor* const SpawnActor = SpawnLocationActor.Get())
    {
        Replicated.SpawnLocation = SpawnActor->GetTransform().GetLocation();
        Replicated.SpawnRotation = SpawnActor->GetActorRotation();
    }
    else
    {
        Replicated.SpawnLocation = SpawnInfo.SpawnLocation;
        Replicated.SpawnRotation = SpawnInfo.SpawnRotation;
    }
#endif
}
