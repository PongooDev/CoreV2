#include "pch.h"
#include "PlayspaceGameStateComponent_PlayerSpawningManager.h"
#include "GameFramework/Controller.h"
#include "Logging/LogMacros.h"
#include "Playspace.h"
#include "PlayspaceComponent_PlayerSpawning.h"
#include "PlayspaceControllerComponent_PlayerSpawning.h"
#include "PlayspaceLibrary.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayspaceSpawning, Log, All);

bool UPlayspaceGameStateComponent_PlayerSpawningManager::QueueUserToSpawn(const APlayspace* Playspace, const FPlayspaceUser& User)
{
#if WITH_SERVER_CODE
    const AActor* const OwnerActor = GetOwner();
    UPlayspaceComponent_PlayerSpawning* const SpawningComponent = OwnerActor && OwnerActor->Role == ROLE_Authority && Playspace ? UPlayspaceLibrary::GetPlayspacePlayerSpawningComponent(Playspace) : nullptr;
    FStructOnScope InfoOnScope(SpawningComponent ? FPlayspaceSpawningInfo::StaticStruct() : nullptr);
    if (!InfoOnScope.IsValid())
    {
        UE_LOG(LogPlayspaceSpawning, Warning, TEXT("QueueUserToSpawn: %s has no PlayerSpawning component, %s gets no pawn"), *GetNameSafe(Playspace), *GetNameSafe(static_cast<AController*>(User.ControllerCached)));
        return false;
    }
    FPlayspaceSpawningInfo& SpawningInfo = *reinterpret_cast<FPlayspaceSpawningInfo*>(InfoOnScope.GetStructMemory());
    AController* const Controller = User.ControllerCached;
    if (!SpawningComponent->GetSpawnInfo(User, SpawningInfo))
    {
        UE_LOG(LogPlayspaceSpawning, Warning, TEXT("QueueUserToSpawn: %s has no place for %s"), *Playspace->GetName(), *GetNameSafe(Controller));
        return false;
    }
    SpawningInfo.RequestingPlayspace = TWeakObjectPtr<APlayspace>(Playspace);

    TStructArray<FPlayspaceSpawningInfo>& Queue = SpawningUsersArray;
    const FString UserId = SpawningInfo.UserId.ToString();
    int32_t QueueIndex = 0;
    while (QueueIndex < Queue.Num() && Queue[QueueIndex].UserId.ToString() != UserId)
    {
        ++QueueIndex;
    }
    const bool bExistingQueueUpdated = QueueIndex < Queue.Num();
    FPlayspaceSpawningInfo& Queued = bExistingQueueUpdated ? Queue[QueueIndex] : Queue.AddDefaulted();
    FPlayspaceSpawningInfo::StaticStruct()->CopyScriptStruct(&Queued, &SpawningInfo);

    if (UPlayspaceControllerComponent_PlayerSpawning* const ControllerComponent = UPlayspaceLibrary::GetPlayspaceControllerPlayerSpawningComponent(Controller))
    {
        ControllerComponent->HandlePlayerQueueForSpawning(SpawningInfo, bExistingQueueUpdated);
    }
    // Epic asks IsComponentTickEnabled first, which only spares the call.
    SetComponentTickEnabled(true);
    // Epic's then broadcasts OnUserQueuedToSpawn, a native delegate the builds don't reflect. Not restored.
    UE_LOG(LogPlayspaceSpawning, Log, TEXT("QueueUserToSpawn: %s %s in %s, at %.1f"), *GetNameSafe(Controller), bExistingQueueUpdated ? TEXT("is queued again") : TEXT("is queued"), *Playspace->GetName(),
        SpawningInfo.SpawnTimeServer);
    return true;
#else
    return false;
#endif
}
