#include "pch.h"
#include "Athena/AI/Systems/AthenaAIServiceLoot.h"
#include "Athena/FortAthenaSupplyDrop.h"
#include "Building/BuildingContainer.h"
#include "Engine/World.h"
#include "Finder.h"
#include "GameFramework/Actor.h"
#include "Items/FortPickup.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaAIServiceLoot, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaAIServiceLoot)

UAthenaAIServiceLoot* UAthenaAIServiceLoot::GetCurrent(UWorld* World)
{
#if WITH_SERVER_CODE
    UAthenaAIServiceManager* const Manager = IsAvailable() ? UAthenaAIServiceManager::GetCurrent(World) : nullptr;
    return Manager && Finder::ResolveAthenaAIServiceLootLive() ? static_cast<UAthenaAIServiceLoot*>(Manager->GetAIService(StaticClass())) : nullptr;
#else
    return nullptr;
#endif
}

void UAthenaAIServiceLoot::RegisterPickupLoot(AFortPickup& Pickup)
{
#if WITH_SERVER_CODE
    Natives::UAthenaAIServiceLoot_RegisterPickupLoot(this, &Pickup);
    BindLootActorDestroyed(Pickup);
#endif
}

#if WITH_SERVER_CODE
static bool IsContainerSearched(ABuildingContainer& Container)
{
    return (Natives::ABuildingContainer_SpawnLootIndex >= 0 || Finder::ResolveBuildingLootLive()) && Container.IsAlreadySearched(nullptr);
}
#endif

void UAthenaAIServiceLoot::RegisterChestLoot(ABuildingContainer& Container)
{
#if WITH_SERVER_CODE
    // ELootElementState: 1 for a searched container, as LookForExistingLootActors passes it.
    Natives::UAthenaAIServiceLoot_RegisterChestLoot(this, &Container, IsContainerSearched(Container) ? 1 : 0);
#endif
}

void UAthenaAIServiceLoot::RegisterSupplyDrop(AFortAthenaSupplyDrop& SupplyDrop)
{
#if WITH_SERVER_CODE
    // The build's adds an entry whatever is in the list.
    if (!FCachedSupplyDrop::StaticStruct() || !Member_CachedSupplyDrops.IsAvailable())
    {
        return;
    }
    TStructArray<FCachedSupplyDrop>& Drops = GetMember_CachedSupplyDrops();
    bool bCached = false;
    for (int32_t Index = 0; Index < Drops.Num() && !bCached; ++Index)
    {
        bCached = Drops[Index].GetMember_SupplyDrop() == &SupplyDrop;
    }
    if (!bCached)
    {
        Natives::UAthenaAIServiceLoot_RegisterSupplyDrop(this, &SupplyDrop);
    }
    BindLootActorDestroyed(SupplyDrop);
#endif
}

void UAthenaAIServiceLoot::UnregisterPickupLoot(AFortPickup& Pickup)
{
    // UpdateMovingLoots drops a destroyed pickup's MovingLoots entry itself.
    RemoveLootActor(Pickup);
}

void UAthenaAIServiceLoot::UnregisterChestLoot(ABuildingContainer& Container)
{
#if WITH_SERVER_CODE
    // 21.40 (0x1536CA8D0) rolls RemoveInvalidChestFromOctreeProbability (0 in 15.21's constructor): removed, else
    // FAILootOctree::SetLootElementState 1. Core doesn't resolve that one: RegisterChestLoot (15.21 0x204B650) makes the
    // same roll for a searched container, and the element's id is the container's object index either way.
    RemoveLootActor(Container);
    // Core's: one killed or never opened leaves the octree (the bus-time spawn-percent roll kills containers).
    if (!Container.IsPendingKill() && !Container.bDestroyed && IsContainerSearched(Container))
    {
        RegisterChestLoot(Container);
    }
#endif
}

void UAthenaAIServiceLoot::UnregisterSupplyDrop(AFortAthenaSupplyDrop& SupplyDrop)
{
#if WITH_SERVER_CODE
    if (FCachedSupplyDrop::StaticStruct() && Member_CachedSupplyDrops.IsAvailable())
    {
        TStructArray<FCachedSupplyDrop>& Drops = GetMember_CachedSupplyDrops();
        for (int32_t Index = Drops.Num() - 1; Index >= 0; --Index)
        {
            if (Drops[Index].GetMember_SupplyDrop() == &SupplyDrop)
            {
                Drops.RemoveAt(Index);
            }
        }
    }
    RemoveLootActor(SupplyDrop);
#endif
}

void UAthenaAIServiceLoot::RemoveLootActor(AActor& LootActor)
{
#if WITH_SERVER_CODE
    if (Natives::FAILootOctree_RemoveLootActor)
    {
        Natives::FAILootOctree_RemoveLootActor(reinterpret_cast<uint8_t*>(this) + Natives::UAthenaAIServiceLoot_LootOctreeOffset, &LootActor);
    }
#endif
}

// Epic's callers of the Register functions are compiled out in 21.40 too; the best guess is each actor's own begin and end
// of play. The world's actor spawns and AActor::OnDestroyed are the moments the build still broadcasts.
void UAthenaAIServiceLoot::StartTrackingSpawnedLoot(UWorld* World)
{
#if WITH_SERVER_CODE
    // The world the handler is on.
    static TWeakObjectPtr<UWorld> TrackedWorld;
    if (!World || !IsAvailable())
    {
        return;
    }
    if (TrackedWorld.Get() != World)
    {
        TrackedWorld = TWeakObjectPtr<UWorld>(World);
        World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda([](AActor* Actor) { OnLootActorSpawned(Actor); }));
    }
    UAthenaAIServiceLoot* const Service = GetCurrent(World);
    if (!Service)
    {
        UE_LOG(LogAthenaAIServiceLoot, Log, TEXT("Battle Royale bots: the playlist's loot service isn't made yet, it looks for the world's loot itself when it is"));
        return;
    }
    int32_t Pickups = 0;
    int32_t Containers = 0;
    int32_t SupplyDrops = 0;
    UObject* const Context = reinterpret_cast<UObject*>(World);
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(Context, AFortPickup::StaticClass()))
    {
        if (Actor && !Actor->IsPendingKill())
        {
            Service->RegisterPickupLoot(*static_cast<AFortPickup*>(Actor));
            ++Pickups;
        }
    }
    for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(Context, ABuildingContainer::StaticClass()))
    {
        ABuildingContainer* const Container = reinterpret_cast<ABuildingContainer*>(Actor);
        if (Container && !Container->IsPendingKill() && !Container->bDestroyed)
        {
            Service->RegisterChestLoot(*Container);
            ++Containers;
        }
    }
    if (AFortAthenaSupplyDrop::StaticClass())
    {
        for (AActor* const Actor : UGameplayStatics::GetAllActorsOfClass(Context, AFortAthenaSupplyDrop::StaticClass()))
        {
            if (Actor && !Actor->IsPendingKill())
            {
                Service->RegisterSupplyDrop(*reinterpret_cast<AFortAthenaSupplyDrop*>(Actor));
                ++SupplyDrops;
            }
        }
    }
    UE_LOG(LogAthenaAIServiceLoot, Log, TEXT("Battle Royale bots: %s has the world's %d containers, %d pickups and %d supply drops; new ones join as they spawn"), *Service->GetName(), Containers,
        Pickups, SupplyDrops);
#endif
}

void UAthenaAIServiceLoot::OnLootActorSpawned(AActor* Actor)
{
#if WITH_SERVER_CODE
    UObject* const Object = reinterpret_cast<UObject*>(Actor);
    if (!Object)
    {
        return;
    }
    const bool bPickup = Object->IsA(AFortPickup::StaticClass());
    const bool bContainer = !bPickup && Object->IsA(ABuildingContainer::StaticClass());
    const bool bSupplyDrop = !bPickup && !bContainer && AFortAthenaSupplyDrop::StaticClass() && Object->IsA(AFortAthenaSupplyDrop::StaticClass());
    UAthenaAIServiceLoot* const Service = bPickup || bContainer || bSupplyDrop ? GetCurrent(Actor->GetWorld()) : nullptr;
    if (!Service)
    {
        return;
    }
    if (bPickup)
    {
        Service->RegisterPickupLoot(*static_cast<AFortPickup*>(Actor));
    }
    else if (bContainer)
    {
        Service->RegisterChestLoot(*reinterpret_cast<ABuildingContainer*>(Actor));
    }
    else
    {
        Service->RegisterSupplyDrop(*reinterpret_cast<AFortAthenaSupplyDrop*>(Actor));
    }
#endif
}

void UAthenaAIServiceLoot::BindLootActorDestroyed(AActor& LootActor)
{
#if WITH_SERVER_CODE
    // execOnLootActorDestroyed once added to the service's class, with OnDestroyed's signature.
    static UFunction* const Function = []() -> UFunction*
    {
        const UFunction* const Signature = AActor::HasOnDestroyed() ? AActor::StaticClass()->FindDelegateSignature(L"OnDestroyed") : nullptr;
        UFunction* const Added = Signature ? StaticClass()->AddNativeFunction(L"OnLootActorDestroyed", &UAthenaAIServiceLoot::execOnLootActorDestroyed, Signature) : nullptr;
        if (!Added)
        {
            UE_LOG(LogAthenaAIServiceLoot, Warning, TEXT("Battle Royale bots: the loot service can't hear its loot's OnDestroyed, so taken pickups stay in the octree"));
        }
        return Added;
    }();
    if (Function)
    {
        LootActor.OnDestroyed.AddUniqueDynamic(this, Function->GetFName());
    }
#endif
}

DEFINE_FUNCTION(UAthenaAIServiceLoot::execOnLootActorDestroyed)
{
    P_GET_OBJECT(AActor, DestroyedActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    UAthenaAIServiceLoot* const Service = static_cast<UAthenaAIServiceLoot*>(Context);
    UObject* const Object = reinterpret_cast<UObject*>(DestroyedActor);
    if (Object && Object->IsA(AFortPickup::StaticClass()))
    {
        Service->UnregisterPickupLoot(*static_cast<AFortPickup*>(DestroyedActor));
    }
    else if (Object)
    {
        Service->UnregisterSupplyDrop(*reinterpret_cast<AFortAthenaSupplyDrop*>(DestroyedActor));
    }
    P_NATIVE_END;
}
