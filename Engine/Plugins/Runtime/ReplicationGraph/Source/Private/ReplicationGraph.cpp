#include "pch.h"
#include "ReplicationGraph.h"
#include "Containers/Map.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "Templates/Casts.h"

DEFINE_LOG_CATEGORY_STATIC(LogReplicationGraph, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogReplicationGraph)

int32_t UReplicationGraph::RemoveActorInfoFromConnections(AActor* Actor)
{
#if WITH_SERVER_CODE
    if (!Actor || !HasConnections() || !Finder::ResolveReplicationGraphActorInfoLive(*reinterpret_cast<void***>(this)))
    {
        return -1;
    }
    int32_t Removed = 0;
    for (UObject* ConnectionManager : static_cast<const TArray<UObject*>&>(Connections))
    {
        if (!ConnectionManager)
        {
            continue;
        }
        void* ActorMap = reinterpret_cast<uint8_t*>(ConnectionManager) + Natives::UNetReplicationGraphConnection_ActorMapOffset;
        if (Natives::FPerConnectionActorInfoMap_RemoveByKey)
        {
            // ConnectionManager->ActorInfoMap.RemoveActor(Actor): TMap::Remove, the number of entries it removed.
            Removed += Natives::FPerConnectionActorInfoMap_RemoveByKey(ActorMap, Actor);
            continue;
        }
        // UE 4.20 (4.1, 4.2): TMap::Remove's two halves, the build's own FindId and TSet::Remove(FSetElementId).
        int32_t ElementId = -1;
        Natives::FPerConnectionActorInfoMap_FindId(ActorMap, &ElementId, Actor);
        if (ElementId != -1)
        {
            Natives::FPerConnectionActorInfoMap_RemoveId(ActorMap, ElementId);
            ++Removed;
        }
    }
    return Removed;
#else
    return -1;
#endif
}

void UReplicationGraph::HandleActorSpawned(AActor* Actor)
{
#if WITH_SERVER_CODE
    UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    UNetDriver* Driver = World ? World->GetNetDriver() : nullptr;
    UReplicationGraph* Graph = Driver && Driver->HasReplicationDriver() ? Cast<UReplicationGraph>(reinterpret_cast<UObject*>(static_cast<UReplicationDriver*>(Driver->ReplicationDriver))) : nullptr;
    const int32_t Removed = Graph ? Graph->RemoveActorInfoFromConnections(Actor) : -1;
    if (Removed <= 0)
    {
        return;
    }
    // The first of each class and every hundredth after it: pickups take each other's addresses all match.
    static TMap<FString, int32_t> Forgotten;
    static int32_t Total = 0;
    ++Total;
    const FString ClassName = Actor->GetClass()->GetName();
    const int32_t OfClass = ++Forgotten.FindOrAdd(ClassName);
    if (OfClass == 1 || OfClass % 100 == 0)
    {
        UE_LOG(LogReplicationGraph, Log, TEXT("ReplicationGraph: %s is spawned at 0x%llX, where %d connection%s still had a destroyed actor's info (a dormant, torn off or culled one's would keep the new actor from that player): forgotten (%d for %s so far, %d in all)"),
            *Actor->GetName(), reinterpret_cast<uintptr_t>(Actor), Removed, Removed == 1 ? TEXT("") : TEXT("s"), OfClass, *ClassName, Total);
    }
#endif
}
