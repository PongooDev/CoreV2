#pragma once

#include "Building/BuildingActor.h"
#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "Creative/PropertyOverrideData.h"
#include "GameFramework/Info.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"
#include "StructArray.h"
#include "UObject/AssetPtr.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"

#include <cstdint>
#include <vector>

class AController;
class AFortAthenaCreativePortal;
class AFortPlayerController;
class AFortPlayerStartCreative;
class AFortVolume;
class APawn;
class APlayerState;
class UAsyncTaskQueue;
class UFortPlaysetItemDefinition;
class ULevelSaveRecord;
class UWorld;

// EVolumeState (7.00): Uninitialized, ReadOnly (a minigame is in progress: the island reverts when it ends),
// Initializing, Ready.
namespace EVolumeState
{
    inline constexpr uint8_t Uninitialized = 0;
    inline constexpr uint8_t ReadOnly = 1;
    inline constexpr uint8_t Initializing = 2;
    inline constexpr uint8_t Ready = 3;
}

// The island limits of the build's DefaultGame.ini (UFortCreativeBudgeterData): how many actors of a class, or from 13.20
// (CL-13777676) pickups of an item, an island holds at once.
struct FFortCreativeBudgetClassInstanceLimit
{
    DefineUnrealStruct(FFortCreativeBudgetClassInstanceLimit, FortniteGame)

public:
    DefineUProperty(FSoftObjectPtr, ActorClass)
    DefineUProperty(int32_t, MaxNumberOfInstances)
    static bool HasLimit() { return Member_ActorClass.IsAvailable() && Member_MaxNumberOfInstances.IsAvailable(); }
};

struct FFortCreativeBudgetPickupInstanceLimit
{
    DefineUnrealStruct(FFortCreativeBudgetPickupInstanceLimit, FortniteGame)

public:
    DefineUProperty(FSoftObjectPtr, ItemDefinition)
    DefineUProperty(int32_t, MaxNumberOfInstances)
    static bool HasLimit() { return Member_ItemDefinition.IsAvailable() && Member_MaxNumberOfInstances.IsAvailable(); }
};

class UFortCreativeBudgeterData : public UObject
{
    DefineUnrealClass(UFortCreativeBudgeterData, FortniteGame)

public:
    // TransientClassLimits: actors an island doesn't save. SavedClassLimits (devices, chests) isn't read by Core.
    DefineUStructArrayProperty(FFortCreativeBudgetClassInstanceLimit, TransientClassLimits)
    DefineUStructArrayProperty(FFortCreativeBudgetPickupInstanceLimit, TransientPickupLimits)
    static bool HasTransientClassLimits() { return Member_TransientClassLimits.IsAvailable() && FFortCreativeBudgetClassInstanceLimit::HasLimit(); }
    static bool HasTransientPickupLimits() { return Member_TransientPickupLimits.IsAvailable() && FFortCreativeBudgetPickupInstanceLimit::HasLimit(); }
};

struct FFortCreativeClassInstanceTracker
{
    DefineUnrealStruct(FFortCreativeClassInstanceTracker, FortniteGame)

public:
    DefineUProperty(TArray<UClass*>, ChildClassesAtLimit)
    DefineUProperty(TArray<UClass*>, ParentClassesAtLimit)

    static ptrdiff_t ChildClassesAtLimitOffset() { return Member_ChildClassesAtLimit.IsAvailable() ? Member_ChildClassesAtLimit.GetOffsetChecked() : -1; }
    static ptrdiff_t ParentClassesAtLimitOffset() { return Member_ParentClassesAtLimit.IsAvailable() ? Member_ParentClassesAtLimit.GetOffsetChecked() : -1; }
};

struct FMemoryBudget
{
    int32_t TotalMemory;
    int32_t InUseMemory;
    uint8_t Padding[8];
};

// One of an island's budgets (11.30 on; EFortBudgetCategory Memory = 0 is the memory bar).
struct FFortCreativeBudget
{
    DefineUnrealStruct(FFortCreativeBudget, FortniteGame)

public:
    DefineUProperty(int32_t, TotalBudget)
    DefineUProperty(int32_t, UsedBudget)
    DefineUProperty(uint8_t, Category)
};

// The budget's asset counts: TMap<TSoftClassPtr<AActor>, int32> (AssetToInstances) and TMap<TSoftObjectPtr<UObject>, int32>
// (UsedAssetDependencies), one layout.
using FFortCreativeAssetCountMap = TMap<FSoftObjectPtr, int32_t>;

// An island's cost budget (Epic's FFortCreativeBudgetTracker).
struct FFortCreativeBudgetTracker
{
    DefineUnrealStruct(FFortCreativeBudgetTracker, FortniteGame)

public:
    DefineUProperty(FMemoryBudget, GlobalBudget)
    DefineUStructProperty(FFortCreativeClassInstanceTracker, ClassTracker)
    // 11.30 on (12.21 CL-12353830 layout): unreflected InstanceActors (TArray<AActor*>) at +0, Budgets, unreflected
    // AssetToInstances (TMap<TSoftClassPtr<AActor>, int32>) right after Budgets, AssetInstances (the actors' classes, one
    // each), UsedAssetDependencies (Transient).
    DefineUStructArrayProperty(FFortCreativeBudget, Budgets)
    DefineUProperty(TArray<FSoftObjectPtr>, AssetInstances)
private:
    // DefineUProperty's setter would copy the map, which TMap doesn't allow.
    static inline Reflection::FMemberInfo Member_UsedAssetDependencies{ &StaticReflectionOwner, TEXT("UsedAssetDependencies"), sizeof(FFortCreativeAssetCountMap), Reflection::EMemberKind::Value };

public:
    FFortCreativeAssetCountMap& UsedAssetDependencies() const { return Reflection::AccessMember<FFortCreativeAssetCountMap>(this, Member_UsedAssetDependencies); }
    static bool HasBudgets()
    {
        return Member_Budgets.IsAvailable() && Member_AssetInstances.IsAvailable() && Member_UsedAssetDependencies.IsAvailable()
            && Member_Budgets.GetOffsetChecked() == 0x10 && Member_AssetInstances.GetOffsetChecked() == Member_Budgets.GetOffsetChecked() + 0x60
            && (HasSoftAssetInstances() || HasHashedAssetInstances());
    }
    // AssetInstances' element: the actors' soft class paths (11.30 to 12.61), or from 13.00 (CL-13649278; 21.40 too) a
    // uint32 per asset, GetTypeHash of the class path's ToString(), which CostUsedByAssets (13.00 0x2277DF0) looks up.
    // AssetLastInstances changed with it; Core doesn't write it.
    static bool HasSoftAssetInstances();
    static bool HasHashedAssetInstances();
    TArray<uint32_t>& AssetInstanceHashes() const { return reinterpret_cast<TArray<uint32_t>&>(GetMember_AssetInstances()); }
    TArray<AActor*>& InstanceActors() const { return *reinterpret_cast<TArray<AActor*>*>(reinterpret_cast<uintptr_t>(&GetMember_Budgets()) - 0x10); }
    FFortCreativeAssetCountMap& AssetToInstances() const { return *reinterpret_cast<FFortCreativeAssetCountMap*>(reinterpret_cast<uintptr_t>(&GetMember_Budgets()) + 0x10); }

    // The island's cost of an actor that came onto it or left it (11.50 CL-11265652 0x1A0A290 / 0x1A23300; stripped with
    // their only callers, UFortVolumeObjectTrackingComponent::AddActorAtLocation and RemoveActor, from 12.00).
    bool AddActorInternal(AActor* Actor);
    void RemoveActorInternal(AActor* Actor);

    // Epic's (9.00 0x12F6AD0 and 0x12F6B50, 9.10 0x136E9F0 and 0x136EA70): whether the island can take the new actors,
    // by class limits and their costs. 9.00 to 9.21 have no replacement form (8.51's 0x125A360 took actors to remove):
    // the actor cost's only callers are these, AddActor and RemoveActor.
    bool CanAddActor(AActor* NewActor) const;
    bool CanAddActors(const TArray<AActor*>& NewActors) const;

    static ptrdiff_t ClassTrackerOffset() { return Member_ClassTracker.IsAvailable() ? Member_ClassTracker.GetOffsetChecked() : -1; }
};

// The volume's object tracking (11.30 CL-10708866 on): the island's budget moved here from AFortVolume.
class UFortVolumeObjectTrackingComponent : public UActorComponent
{
    DefineUnrealClass(UFortVolumeObjectTrackingComponent, FortniteGame)
    DefineUFunction(AddActorAtLocation)
    DefineUFunction(RemoveActor)

public:
    DefineUProperty(AFortVolume*, ParentVolume)
    DefineUStructProperty(FFortCreativeBudgetTracker, BudgetTracker)
    DefineUProperty(bool, bRunNewVersion)
    // Its counts are an unreflected map whose elements 13.20 changed, so Core keeps them beside it (FortVolumeObjectTrackingComponent.cpp).
    DefineUStructProperty(FFortCreativeClassInstanceTracker, TransientTracker)
    static bool HasTransientTracker() { return Member_TransientTracker.IsAvailable(); }

    // Bound by the volume (12.21 0x1B78010, from AFortVolume::BeginPlay 0x1B5B240 on the authority: its `+0xF0 == 3` is
    // Role, not VolumeState +0x400) to the actor added to it (AFortVolume::AddActor, 0x1B54DC0, which broadcasts on the
    // authority whatever the VolumeState) and to OnActorExit: the island's budget takes the actor or gives it back. Their
    // natives run the shared empty function on 12.00+ (12.21 execs 0x2670B30 / 0x2699B90), so the memory bar stayed at 0
    // (CoreV2 #1056). An island's first load is counted by the same path: ULevelRecordSpawner's spawn batch (0x1F5E300)
    // calls AddActor(VolumeCurrentlySpawningWithin, actor) for every actor it spawns, and the Creative volumes begin play
    // after the playlist is set (they're in its streamed levels), so the component exists before any island loads. 11.50's
    // late creation for volumes that began play before the Creative playlist (the volume manager's pass over its volumes,
    // 11.50 0x189C190, called from 0x1F49300) has no 12.21 copy; Core's flow never needs it.
    void AddActorAtLocation(AActor* Actor, const FVector& Location);
    void RemoveActor(AActor* Actor, UActorComponent* ActorComponent, APawn* InstigatorPawn, AFortVolume* Volume);
    static void HookNatives();

private:
    // The TransientTracker's AddInstance and RemoveInstance (12.00 CL-11556442 0x1BFEA40 and 0x1C17F90), for pickups.
    void AddTransientInstance(AActor* Actor);
    void RemoveTransientInstance(AActor* Actor);

    DECLARE_FUNCTION(execAddActorAtLocation);
    DECLARE_FUNCTION(execRemoveActor);
};

// A Creative island's space (from 7.00; FortVolumeActor_Base_C in Athena_Playground): its playset (the island's own
// level, streamed by its UPlaysetLevelStreamComponent), its UFortLevelSaveComponent (what was built on it) and the
// rifts linked to it.
class AFortVolume : public ABuildingActor
{
    DefineUnrealClass(AFortVolume, FortniteGame)

public:
    DefineUProperty(UFortPlaysetItemDefinition*, CurrentPlayset)
    static bool HasCurrentPlayset() { return Member_CurrentPlayset.IsAvailable(); }
    DefineUProperty(uint8_t, VolumeState)
    DefineBitfieldUProperty(bNeverAllowSaving)
    static bool HasNeverAllowSaving() { return Member_bNeverAllowSaving.IsAvailable(); }
    DefineUProperty(UAsyncTaskQueue*, TaskQueue)
    DefineUProperty(FMulticastScriptDelegate, OnFinishVolumeClear)
    // The hub's rifts linked to the island (each rift's LinkedVolume registers it here).
    DefineUProperty(TArray<AFortAthenaCreativePortal*>, LinkedPortals)
    static bool HasLinkedPortals() { return Member_LinkedPortals.IsAvailable(); }
    DefineUStructProperty(FFortCreativeBudgetTracker, BudgetTracker)
    DefineUProperty(UFortVolumeObjectTrackingComponent*, ObjectTrackingComponent)

    // The island's budget: the volume's own until 11.21, its ObjectTrackingComponent's from 11.30. Null without either.
    const FFortCreativeBudgetTracker* GetBudgetTracker() const
    {
        if (Member_BudgetTracker.IsAvailable())
        {
            return &GetMember_BudgetTracker();
        }
        UFortVolumeObjectTrackingComponent* Tracking = Member_ObjectTrackingComponent.IsAvailable() ? static_cast<UFortVolumeObjectTrackingComponent*>(ObjectTrackingComponent) : nullptr;
        return Tracking ? &Tracking->GetMember_BudgetTracker() : nullptr;
    }

    // The volume's task queue, which its island's loads and resets run on (the game's own getter, 7.00 0xD8F7A0: TaskQueue,
    // made on first use). Null where the build's getter wasn't found.
    UAsyncTaskQueue* GetTaskQueue();
    // The queue step that empties the volume of what an island put there (the game's own, 7.00 0xD83860, the first step
    // of AFortVolumeManager::ResetVolumeAndLevelRecord after the read-only state): on the authority it clears the volume's
    // actors and returns OnFinishVolumeClear, which it broadcasts once they are gone; null elsewhere.
    FMulticastScriptDelegate* ClearVolumeOnServer();

    // The queue step that sets VolumeState and tells the state's listeners (the game's own, done at once: null).
    FMulticastScriptDelegate* SetVolumeStateAsync(uint8_t NewState);

    // Puts the actor on the volume's list (GetVolumeForActor's first answer) and tells the volume's listeners: the island's
    // record and budget take it. Nothing for an actor already on it.
    void AddActor(AActor* Actor);
    static void FindAddActor();

    // AGameplayVolume's.
    DefineUProperty(FGameplayTagContainer, VolumeTags)
    // The island's encounter group with the AI director: its creature spawners' encounters are held to MaxActiveAI together.
    DefineOptionalUProperty(int32_t, MaxActiveAI)
    DefineOptionalUProperty(int32_t, AIGroupEncounterID)
    // 16.10 on, for the Save Point device: its players' saves and the replicated option whether they may clear them.
    DefineOptionalUProperty(UActorComponent*, PlayerSaveComponent)
    DefineOptionalUProperty(UActorComponent*, FortVolumePersistenceOptions)
    static bool HasPlayerSaveComponent() { return Member_PlayerSaveComponent.IsAvailable() && Member_FortVolumePersistenceOptions.IsAvailable(); }
    bool IsIslandVolume() const;
    void BeginPlay();
    static void HookVTables();

    static int32_t VolumeStateOffset() { return Member_VolumeState.IsAvailable() ? Member_VolumeState.GetOffsetChecked() : -1; }
    // TaskQueue's and OnFinishVolumeClear's offsets (-1 without them), for the finders of the two natives.
    static int32_t TaskQueueOffset();
    static int32_t OnFinishVolumeClearOffset();

    // Whether Location is inside the volume's box (its actor bounds, as the volume manager's GetVolumeForLocation).
    bool ContainsLocation(const FVector& Location) const;
    // The Creative player starts in the volume with Tag in their PlayerStartTags (any of them with none), nearest first
    // to Near.
    AFortPlayerStartCreative* FindPlayerStart(const wchar_t* Tag, const FVector& Near) const;
    // The island's start a player arriving on it takes (7.10 and 7.20, #485): its first player start set as an island
    // start (bUseAsIslandStart: a Player Spawner's "Use as Island Start", on by default) and linked to this volume, the
    // pick the game's own respawn place makes for a player on the island outside a game (7.20 0xE8BFF0, inlined in 7.10's
    // 0xDBAD80). Null where there is none, and on 7.00, whose player starts have no such setting.
    AFortPlayerStartCreative* FindIslandStart() const;

private:
    static void BeginPlayHK(AFortVolume* This);
    static inline void (*BeginPlayOG)(AFortVolume* This) = nullptr;
};

// What links a Creative actor to the island space it is in (from 7.00): the volume, once it is found (LinkedVolume).
class UFortCreativeVolumeLinkComponent : public UActorComponent
{
    DefineUnrealClass(UFortCreativeVolumeLinkComponent, FortniteGame)

public:
    DefineUProperty(AFortVolume*, LinkedVolume)
    static bool HasLinkedVolume() { return Member_LinkedVolume.IsAvailable(); }
    // The island's settings as its record saved them with the settings machine.
    DefineUStructProperty(FPropertyOverrideData, LinkedVolumeProperties)

    // ILevelSaveSpawnable: once the island's record has spawned the settings machine, the island takes the settings saved with
    // it. 11.11 (CL-10082788 0x17070A0) gives them to the volume's mutator list, without the knobs that are switched off;
    // 11.20 (CL-10297577) has the shared empty function in its slot, so every island came up with the defaults.
    void PostFinishSpawning_Implementation();
    static void HookPostFinishSpawning();

private:
    static void PostFinishSpawning_ImplementationHK(void* LevelSaveSpawnable);
    static inline int32_t LevelSaveSpawnableOffset = -1;
};

// The match's island spaces (one per world, from 7.00): which volume an actor is in, and the resets and saves of each.
class AFortVolumeManager : public AInfo
{
    DefineUnrealClass(AFortVolumeManager, FortniteGame)
    DefineUFunction(GetVolumeForActor)
    DefineUFunction(GetAllPlayersInVolume)
    DefineUFunction(ResetVolumeAndLevelRecord)
    DefineUFunction(GetVolumeForLocation)
    DefineUFunction(ResaveActor)
    DefineUFunction(ResaveActorWithVolume)
    DefineUFunction(AreIslandsLoading)
    DefineUFunction(IncrementUserIslandLoading)
    DefineUFunction(DecrementUserIslandLoading)
    DefineUFunction(GetVolumeForPlayerState)
    DefineUFunction(HandleActorEnteredVolume)

public:
    // Broadcast by HandleVolumeStateChanged (8.00 0xEF5E70) with each registered volume's new EVolumeState (the volume's
    // SetVolumeState, 8.00 0xEEE730), on the server too.
    DefineUProperty(FMulticastScriptDelegate, OnVolumeStateChanged)
    static bool HasOnVolumeStateChanged() { return Member_OnVolumeStateChanged.IsAvailable(); }
    // Broadcast with (APlayerState* Client, AFortVolume* Volume) once a player joins or leaves VolumeActivePlayers, the list
    // the rifts count their island's players from (FFortVolumeActiveUsers::RemovePlayer, 10.40 0x1436E70, broadcasts the
    // exit after the removal).
    DefineUProperty(FMulticastScriptDelegate, OnClientEnterVolume)
    DefineUProperty(FMulticastScriptDelegate, OnClientExitVolume)
    static bool HasClientVolumeEvents() { return Member_OnClientEnterVolume.IsAvailable() && Member_OnClientExitVolume.IsAvailable(); }

    AFortVolume* GetVolumeForActor(const AActor* Actor);
    void HandleActorEnteredVolume(AActor* Actor, AFortVolume* Volume);
    // The controllers of the players in Volume (the manager's VolumeActivePlayers), the game's own UFunction (from 7.00).
    // Empty where the build has none.
    TArray<AController*> GetAllPlayersInVolume(AFortVolume* Volume);
    // The game's own reset of an island (7.00 0xDA0E70): what was built goes, the record with it, and the playset's
    // own actors come back. 7.10 adds the player who asked for it (RequestingFortPC).
    void ResetVolumeAndLevelRecord(AFortVolume* Volume, AFortPlayerController* RequestingFortPC = nullptr);

    static AFortVolumeManager* Get(const UObject* WorldContextObject);
    // The game's own UFunctions (STAT_Find_Volume's lookup; the level save's update of an actor that changed).
    AFortVolume* GetVolumeForLocation(const FVector& Location);
    void ResaveActor(AActor* Actor);
    // The island's level record takes the actor's current state (9.00 0x1249F40). Nothing where the build lacks it.
    void ResaveActorWithVolume(AActor* Actor, AFortVolume* Volume);
    // Whether an island's level is still loading (the game's own const UFunction; 10.40 0x142E890 reads a flag of the
    // manager's). False where the build has none.
    bool AreIslandsLoading() const;
    // Counts an island load the match waits for (the counter AreIslandsLoading reads; the game's own UFunction, which
    // OnPlotLoadComplete's DecrementUserIslandLoading undoes). Nothing where the build has none.
    void IncrementUserIslandLoading();
    void DecrementUserIslandLoading();
    // The island the manager has the player on (its VolumeActivePlayers; 10.40 0x142B700). The client's island HUD
    // (GetMinigame, UFortCreativeMiniGameInfo) reads the same list. Null where the build has no such UFunction (pre-7.00).
    AFortVolume* GetVolumeForPlayerState(const APlayerState* PlayerState);
    // Core's (#918): a player's own island goes ahead of the published islands waiting in the manager's spawn queue. The
    // build's queue is first come, first served, and a large island takes 9 s to spawn: at a match's start the hub's
    // featured rifts queue up to six, and the first player walked onto an island without its actors for a minute.
    void PrioritizeLevelRecord(const ULevelSaveRecord* Record);
};

// A player start of Creative's (from 7.00): the hub's, by each rift (PortalIndex), and the islands' own, by their tags:
// Playground.LobbyIsland.Spawn, Playground.IslandDock.Spawn, Creative.Island.Spawn.
class AFortPlayerStartCreative : public AActor
{
    DefineUnrealClass(AFortPlayerStartCreative, FortniteGame)

public:
    DefineUProperty(FGameplayTagContainer, PlayerStartTags)
    DefineUProperty(int32_t, PortalIndex)
    // 7.10 and later: whether the start is one a player arriving on the island takes (MinigamePlayerStartPlate, the
    // Player Spawner, sets its child start's from its UseAsIslandStart), and its link to the island space it is in.
    DefineUProperty(bool, bUseAsIslandStart)
    DefineUProperty(UFortCreativeVolumeLinkComponent*, CreativeLinkComponent)
    static bool HasUseAsIslandStart() { return Member_bUseAsIslandStart.IsAvailable(); }
    static bool HasCreativeLinkComponent() { return Member_CreativeLinkComponent.IsAvailable(); }

    bool HasTag(const wchar_t* Tag) const;
};
