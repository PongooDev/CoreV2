#include "pch.h"
#include "Athena/AI/AthenaAISystem.h"
#include "AI/Navigation/NavigationSystem.h"
#include "Athena/AI/AthenaAIController.h"
#include "Athena/AI/AthenaNavSystem.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortServerBotManagerAthena.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Engine/World.h"
#include "Finder.h"
#include "HAL/PlatformTime.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogAthenaAISystem, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogAthenaAISystem)

// The systems whose lists each garbage collection's start clears of pending-kill controllers (one per match world;
// a world's goes once its world is torn down, when the collector no longer walks its lists).
static TArray<FWeakObjectPtr> WatchedSystems;

void UAthenaAIPopulationTracker::RemoveRepeatedBots()
{
#if WITH_SERVER_CODE
    if (!HasBots())
    {
        return;
    }
    int32_t Removed = 0;
    for (TStructArray<FFortServerBotInfo>* const Bots : { &GetMember_PlayerBots(), &GetMember_NoneAthenaParticipantBots() })
    {
        TSet<const AFortAthenaAIBotController*> Listed;
        for (int32_t Index = Bots->Num() - 1; Index >= 0; --Index)
        {
            const AFortAthenaAIBotController* const Bot = (*Bots)[Index].BotController;
            bool bAlreadyListed = false;
            if (Bot)
            {
                Listed.Add(Bot, &bAlreadyListed);
            }
            if (!Bot || bAlreadyListed)
            {
                Bots->RemoveAt(Index);
                ++Removed;
            }
        }
    }
    static int32_t Logged = 0;
    if (Removed > 0 && Logged < 3)
    {
        ++Logged;
        UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale bots: %d repeated entries of respawned bots left %s (%d player bots, %d others)"), Removed, *GetName(),
            GetMember_PlayerBots().Num(), GetMember_NoneAthenaParticipantBots().Num());
    }
#endif
}

void UAthenaAIPopulationTracker::RemoveRepeatedBotsNextTick(UWorld* World)
{
#if WITH_SERVER_CODE
    static TWeakObjectPtr<UAthenaAIPopulationTracker> Pending;
    UAthenaAISystem* const AISystem = World && HasBots() && UAthenaAISystem::HasAIPopulationTracker() ? UAthenaAISystem::Get(World) : nullptr;
    UAthenaAIPopulationTracker* const Tracker = AISystem ? Cast<UAthenaAIPopulationTracker>(static_cast<UObject*>(AISystem->AIPopulationTracker)) : nullptr;
    if (!Tracker || Pending.Get() == Tracker)
    {
        return;
    }
    Pending = Tracker;
    const TWeakObjectPtr<UAthenaAIPopulationTracker> WeakTracker(Tracker);
    World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda([WeakTracker]
    {
        Pending = nullptr;
        if (UAthenaAIPopulationTracker* const BotTracker = WeakTracker.Get())
        {
            BotTracker->RemoveRepeatedBots();
        }
    }));
#endif
}

UAthenaAISystem* UAthenaAISystem::Get(const UWorld* World)
{
    UObject* const AISystem = World ? reinterpret_cast<UObject*>(World->GetAISystem()) : nullptr;
    return AISystem && StaticClass() ? Cast<UAthenaAISystem>(AISystem) : nullptr;
}

bool UAthenaAISystem::IsManagedController(const AAthenaAIController* Controller) const
{
    for (const AAthenaAIController* Managed : GetManagedControllers())
    {
        if (Managed == Controller)
        {
            return true;
        }
    }
    return false;
}

void UAthenaAISystem::OnAISettingsUpdated(const UObject* Settings)
{
#if WITH_SERVER_CODE
    // The match's AI settings are what brings its Athena AI (the AI director they name), so its controllers are watched
    // from here: each takes itself out of this system's lists as it is destroyed (#447).
    if (Settings)
    {
        AAthenaAIController::BindDestroyedForWorld(Cast<UWorld>(GetOuter()));
        WatchGarbageCollection();
    }
    UAthenaAIPerceptionManager* const Manager = PerceptionManager;
    if (!Settings || !Manager || !Finder::ResolveAthenaAIPerceptionLive())
    {
        return;
    }
    Manager->OnAISettingsUpdated(Settings);
    UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale AI: %s's perception manager takes %s's footstep hearing (the players' footsteps reach the AI's hearing from now on)"),
        *GetName(), *Settings->GetName());
#endif
}

int32_t UAthenaAISystem::UnregisterPendingKillControllers(int32_t& Twice)
{
    Twice = 0;
    int32_t Unregistered = 0;
#if WITH_SERVER_CODE
    if (!Natives::UAthenaAISystem_UnregisterManagedController)
    {
        return 0;
    }
    // The collector clears the entries of pending-kill controllers when it marks what is reachable (AIControllers is a
    // UPROPERTY), and AAthenaAIController::BeginDestroy's unregister then swaps a cleared entry into the place it frees
    // and writes the moved controller's index through it (#447, #419). Here, before that, the build's own unregister
    // takes them out while each entry still points at its controller. From the end down, so what a RemoveAtSwap brings
    // into a place is an entry already looked at; each place is looked at again until it holds a live controller.
    const TArray<AAthenaAIController*>& Controllers = GetManagedControllers();
    for (int32_t Index = Controllers.Num() - 1; Index >= 0; --Index)
    {
        while (Index < Controllers.Num())
        {
            AAthenaAIController* Controller = Controllers[Index];
            if (!Controller || !Controller->IsPendingKill() || Get(Controller->GetWorld()) != this)
            {
                break;
            }
            // The unregister takes out the entry the controller's index points at. An entry it doesn't point at (the
            // controller was registered again while still listed) is taken out by pointing the index at it first.
            const bool bSecondEntry = AAthenaAIController::HasManagedTickIndex() && Controller->ManagedTickIndex != Index;
            if (bSecondEntry)
            {
                Controller->ManagedTickIndex = Index;
            }
            const int32_t NumBefore = Controllers.Num();
            Natives::UAthenaAISystem_UnregisterManagedController(Controller);
            if (Controllers.Num() != NumBefore - 1)
            {
                break;
            }
            ++Unregistered;
            Twice += bSecondEntry ? 1 : 0;
        }
    }
#endif
    return Unregistered;
}

void UAthenaAISystem::HandlePreGarbageCollect()
{
#if WITH_SERVER_CODE
    static int32_t Logged = 0;
    for (int32_t Watched = 0; Watched < WatchedSystems.Num();)
    {
        UAthenaAISystem* System = reinterpret_cast<UAthenaAISystem*>(WatchedSystems[Watched].Get());
        if (!System)
        {
            WatchedSystems.RemoveAt(Watched);
            continue;
        }
        ++Watched;
        int32_t Twice = 0;
        const int32_t Unregistered = System->UnregisterPendingKillControllers(Twice);
        int32_t Left = 0;
        for (const AAthenaAIController* Controller : System->GetManagedControllers())
        {
            Left += !Controller || Controller->IsPendingKill() ? 1 : 0;
        }
        if ((Unregistered > 0 || Left > 0) && Logged < 8)
        {
            ++Logged;
            UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale AI: as the garbage collection begins, %d pending-kill Athena AI controller entries (%d of them a controller's second) leave %s's list ")
                TEXT("(UAthenaAISystem::UnregisterManagedController), %d controllers listed%s%s"),
                Unregistered, Twice, *System->GetName(), System->NumManagedControllers(),
                *(Left > 0 ? FString::Printf(L"; %d entries are still null or pending kill", Left) : FString()), Logged == 8 ? L" (no more of these lines)" : L"");
        }
    }
#endif
}

void UAthenaAISystem::WatchGarbageCollection()
{
#if WITH_SERVER_CODE
    // Epic's own last try, AAthenaAIController::BeginDestroy's unregister, comes after the collector cleared the list's
    // entries for the controllers it is destroying, and the build's unregister and BeginDestroy are intact code (no hook).
    // The collector's own broadcast before it marks what is reachable is where the same unregister still finds them.
    static bool bBound = false;
    static bool bFailed = false;
    if (!Natives::UAthenaAISystem_UnregisterManagedController || bFailed)
    {
        return;
    }
    if (!bBound)
    {
        FSimpleMulticastDelegate* PreGarbageCollect = FCoreUObjectDelegates::GetPreGarbageCollectDelegate();
        const FDelegateHandle Handle = PreGarbageCollect ? PreGarbageCollect->AddLambda([]() { HandlePreGarbageCollect(); }) : FDelegateHandle();
        if (!Handle.IsValid())
        {
            bFailed = true;
            UE_LOG(LogAthenaAISystem, Warning, TEXT("Battle Royale AI: the garbage collection's start can't be bound (FCoreUObjectDelegates::GetPreGarbageCollectDelegate %s), so a pending-kill Athena AI ")
                TEXT("controller still in its AI system's list is left there for the collector to clear"), PreGarbageCollect ? L"refused the binding" : L"not found");
            return;
        }
        bBound = true;
    }
    for (const FWeakObjectPtr& Watched : WatchedSystems)
    {
        if (Watched.Get() == this)
        {
            return;
        }
    }
    WatchedSystems.Emplace(this);
    UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale AI: %s's pending-kill Athena AI controllers leave its list as each garbage collection begins (FCoreUObjectDelegates::GetPreGarbageCollectDelegate: ")
        TEXT("UAthenaAISystem::UnregisterManagedController)%s"), *GetName(),
        AAthenaAIController::HasManagedTickIndex() ? L"" : L", by their own index only: AAthenaAIController::ManagedTickIndex wasn't found");
#endif
}

void UAthenaAISystem::HookStartPlay()
{
#if WITH_SERVER_CODE
    static bool bHooked = false;
    if (bHooked || !StaticClass() || !Member_PlayerBotManager.IsAvailable() || !HasAIControllers() || !UFortServerBotManagerAthena::IsAvailable()
        || !FCoreAthenaBotManager::HasNativePlayerBots())
    {
        return;
    }
    bHooked = true;
    Finder::ResolveNavigationSystemLive();
    UObject* const Default = StaticClass()->GetDefaultObject(false);
    UClass* const ParentClass = StaticClass()->GetSuperClass();
    UObject* const ParentDefault = ParentClass ? ParentClass->GetDefaultObject(false) : nullptr;
    UClass* const NavSystemClass = UNavigationSystem::StaticClass();
    UObject* const NavSystemDefault = NavSystemClass ? NavSystemClass->GetDefaultObject(false) : nullptr;
    const UProperty* const MaskProperty = NavSystemClass ? NavSystemClass->FindPropertyByName(FName(L"SupportedAgentsMask", FNAME_Find)) : nullptr;
    if (!Default || !Finder::ResolveAthenaAISystemBotManagerLive(*reinterpret_cast<void***>(Default), ParentDefault ? *reinterpret_cast<void***>(ParentDefault) : nullptr, 0x60,
            static_cast<int32_t>(Member_PlayerBotManager.GetOffsetChecked()), static_cast<int32_t>(AIControllersOffset()),
            NavSystemDefault ? *reinterpret_cast<void***>(NavSystemDefault) : nullptr, MaskProperty ? MaskProperty->GetOffset_ForInternal() : -1))
    {
        return;
    }
    if (!Natives::UAthenaAISystem_StartPlayBotManagerCall)
    {
        return;
    }
    Hooks::RedirectCall(L"UAthenaAISystem::StartPlay GetServerBotManager", Natives::UAthenaAISystem_StartPlayBotManagerCall,
        reinterpret_cast<void*>(&UFortServerBotManagerAthena::GetServerBotManager));
#endif
}

void UAthenaAISystem::SetPlayerBotManager(UFortServerBotManagerAthena* Manager)
{
#if WITH_SERVER_CODE
    HookStartPlay();
    if (!Manager || !Member_PlayerBotManager.IsAvailable() || !Natives::UAthenaAISystem_UpdateNavigationLocks || PlayerBotManager)
    {
        return;
    }
    UWorld* const World = Cast<UWorld>(GetOuter());
    UNavigationSystem* const NavSys = World ? World->GetNavigationSystem() : nullptr;
    if (NavSys)
    {
        RestoreNavigation(NavSys);
    }
    PlayerBotManager = Manager;
    uint8_t* const ManagerBytes = reinterpret_cast<uint8_t*>(Manager);
    int32_t Bound = 0;
    if (Natives::UFortServerBotManagerAthena_PlayerBotsEmptiedDelegateOffset > 0)
    {
        FSimpleMulticastDelegate* const Emptied = reinterpret_cast<FSimpleMulticastDelegate*>(ManagerBytes + Natives::UFortServerBotManagerAthena_PlayerBotsEmptiedDelegateOffset);
        Bound += Emptied->AddUObject(this, &UAthenaAISystem::UpdateNavigationLocks).IsValid() ? 1 : 0;
    }
    if (Natives::UFortServerBotManagerAthena_PlayerBotsAddedDelegateOffset > 0)
    {
        TMulticastDelegate<AActor*>* const Configured = reinterpret_cast<TMulticastDelegate<AActor*>*>(ManagerBytes + Natives::UFortServerBotManagerAthena_PlayerBotsAddedDelegateOffset);
        Bound += Configured->AddUObject(this, &UAthenaAISystem::OnPlayerBotConfigured).IsValid() ? 1 : 0;
    }
    UpdateNavigationLocks();
    // 13.00+: no navigation data shipped for the island (see the definition).
    UAthenaNavSystem::SpawnMissingPlayerBotNavigationData(World);
    UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale bots: %s takes %s as its PlayerBotManager (%d of its 2 delegates call UpdateNavigationLocks); %s"), *GetName(),
        *reinterpret_cast<UObject*>(Manager)->GetName(), Bound, *UAthenaNavSystem::DescribeNavigationData(World));
#endif
}

void UAthenaAISystem::UpdateNavigationLocks()
{
#if WITH_SERVER_CODE
    if (Natives::UAthenaAISystem_UpdateNavigationLocks)
    {
        Natives::UAthenaAISystem_UpdateNavigationLocks(this);
    }
#endif
}

void UAthenaAISystem::OnPlayerBotConfigured(AActor*)
{
    UpdateNavigationLocks();
}

void UAthenaAISystem::RestoreNavigation(UNavigationSystem* NavSys)
{
#if WITH_SERVER_CODE
    ANavigationData* const NavData = NavSys->GetDefaultNavDataInstance();
    TArray<ANavigationData*>& Registered = NavSys->NavDataSet;
    if (!NavData || reinterpret_cast<UObject*>(NavData)->IsPendingKill() || Registered.Contains(NavData))
    {
        return;
    }
    static const UProperty* const MaskProperty = UNavigationSystem::StaticClass() ? UNavigationSystem::StaticClass()->FindPropertyByName(FName(L"SupportedAgentsMask", FNAME_Find)) : nullptr;
    if (!MaskProperty || !Natives::UNavigationSystem_SetSupportedAgentsMask || Natives::UNavigationSystem_RegisterNavDataIndex < 0)
    {
        UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale bots: %s's navigation data %s stays unregistered (SupportedAgentsMask %s, SetSupportedAgentsMask %s, RegisterNavData slot %d)"), *NavSys->GetName(),
            *reinterpret_cast<UObject*>(NavData)->GetName(), (MaskProperty != nullptr) ? TEXT("true") : TEXT("false"), (Natives::UNavigationSystem_SetSupportedAgentsMask != nullptr) ? TEXT("true") : TEXT("false"),
            Natives::UNavigationSystem_RegisterNavDataIndex);
        return;
    }
    // The data's agent: its NavDataConfig's name among the system's SupportedAgents (ApplySupportedAgentsFilter's copy of
    // the class default's list, AthenaNavMesh-Phoebe's "Phoebe" at index 3 in 11.00).
    const FName AgentName = static_cast<FNavDataConfig&>(NavData->NavDataConfig).Name;
    TStructArray<FNavDataConfig>& Agents = NavSys->SupportedAgents;
    int32_t AgentIndex = -1;
    for (int32_t Index = 0; Index < Agents.Num() && AgentIndex < 0; ++Index)
    {
        AgentIndex = static_cast<FName>(Agents[Index].Name) == AgentName ? Index : -1;
    }
    if (AgentIndex < 0 || AgentIndex > 15)
    {
        UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale bots: %s's agent %s isn't among %s's %d supported agents, so it stays unregistered"), *reinterpret_cast<UObject*>(NavData)->GetName(),
            *AgentName.ToString(), *NavSys->GetName(), Agents.Num());
        return;
    }
    uint32_t& Mask = *MaskProperty->ContainerPtrToValuePtr<uint32_t>(NavSys);
    // As UpdateNavigationLocks builds a mask (btr 1Fh): the agents' bits only.
    const uint32_t OldMask = Mask;
    const uint32_t NewMask = (OldMask | (1u << AgentIndex)) & 0x7FFFFFFFu;
    Natives::UNavigationSystem_SetSupportedAgentsMask(NavSys, &NewMask);
    const int32_t Result = CallVirtual<int32_t>(NavSys, Natives::UNavigationSystem_RegisterNavDataIndex, NavData);
    // The locks the no-AI step added, cleared without RemoveNavigationBuildLock's RebuildAll (the cooked tiles stay), then
    // the octree, as the system's own unlock (0x1130D50) does it: lock cleared, ConditionalPopulateNavOctree.
    const uint8_t OldBuildLock = NavSys->NavBuildingLockFlags;
    if (Natives::UNavigationSystem_NavBuildingLockFlags >= 0 && Natives::UAthenaAISystem_NavBuildingLock)
    {
        NavSys->NavBuildingLockFlags = static_cast<uint8_t>(OldBuildLock & ~Natives::UAthenaAISystem_NavBuildingLock);
    }
    double OctreeMs = -1.0;
    if (Natives::UNavigationSystem_bNavOctreeLock >= 0 && Natives::UAthenaAISystem_NavOctreeLock && (NavSys->NavOctreeLockFlags & Natives::UAthenaAISystem_NavOctreeLock))
    {
        NavSys->NavOctreeLockFlags = static_cast<uint8_t>(NavSys->NavOctreeLockFlags & ~Natives::UAthenaAISystem_NavOctreeLock);
        const double Started = FPlatformTime::Seconds();
        NavSys->ConditionalPopulateNavOctree();
        OctreeMs = (FPlatformTime::Seconds() - Started) * 1000.0;
    }
    UE_LOG(LogAthenaAISystem, Log, TEXT("Battle Royale bots: %s registers %s again (agent %d %s, SupportedAgentsMask 0x%X -> 0x%X, RegisterNavData %d), build lock 0x%X -> 0x%X, octree %s"),
        *NavSys->GetName(), *reinterpret_cast<UObject*>(NavData)->GetName(), AgentIndex, *AgentName.ToString(), OldMask, NewMask, Result,
        OldBuildLock, static_cast<int32_t>(NavSys->NavBuildingLockFlags), *(OctreeMs < 0.0 ? FString(L"not locked") : FString::Printf(L"unlocked and populated in %.0f ms", OctreeMs)));
#endif
}
