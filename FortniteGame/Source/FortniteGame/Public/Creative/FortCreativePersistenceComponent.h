#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Items/FortItem.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/DateTime.h"
#include "StructArray.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/Stack.h"
#include "UObject/WeakObjectPtr.h"

class AFortMinigame;
class AFortPlayerController;
class AFortPlayerPawn;
class AFortPlayerState;

// A player's save on a Creative island (16.10, CL-15913292): each value with whether the save has it (bHasBeenStored).
struct FFortInventory_SaveEntryFloat
{
    DefineUnrealStruct(FFortInventory_SaveEntryFloat, FortniteGame)

public:
    DefineUProperty(bool, bHasBeenStored)
    DefineUProperty(float, Value)
};

struct FFortInventory_SaveEntryUint8
{
    DefineUnrealStruct(FFortInventory_SaveEntryUint8, FortniteGame)

public:
    DefineUProperty(bool, bHasBeenStored)
    DefineUProperty(uint8_t, Value)
};

struct FFortInventory_SaveEntryItems
{
    DefineUnrealStruct(FFortInventory_SaveEntryItems, FortniteGame)

public:
    DefineUProperty(bool, bHasBeenStored)
    DefineUStructArrayProperty(FFortItemEntry, FortItemEntries)
};

struct FFortInventory_SaveEntryCheckpoints
{
    DefineUnrealStruct(FFortInventory_SaveEntryCheckpoints, FortniteGame)

public:
    DefineUProperty(bool, bHasBeenStored)
    // TArray<FFortInventory_CheckpointEntry>: the build's own UpdateCheckpointsFromSave reads it.
    DefineUProperty(FScriptArray, CheckpointsList)
};

struct FFortInventory_SaveEntryTransform
{
    DefineUnrealStruct(FFortInventory_SaveEntryTransform, FortniteGame)

public:
    DefineUProperty(bool, bHasBeenStored)
    // Relative to the island's volume.
    DefineUProperty(FVector, LocationValue)
    DefineUProperty(FQuat, RotationValue)
};

struct FFortInventory_PlayerStatEntry
{
    DefineUnrealStruct(FFortInventory_PlayerStatEntry, FortniteGame)

public:
    DefineUProperty(UClass*, StatFilter)
    DefineUProperty(int32_t, Value)
};

struct FFortInventory_MinigameStats
{
    DefineUnrealStruct(FFortInventory_MinigameStats, FortniteGame)

public:
    DefineUProperty(bool, bHasBeenStored)
    DefineUStructArrayProperty(FFortInventory_PlayerStatEntry, PlayerStatsList)
};

struct FFortInventory_SaveEntry
{
    DefineUnrealStruct(FFortInventory_SaveEntry, FortniteGame)

public:
    // When it was saved (ticks); 0 in the entry of a player who has no save.
    DefineUProperty(FDateTime, MostRecentUseTime)
    DefineUStructProperty(FFortInventory_SaveEntryFloat, Health)
    DefineUStructProperty(FFortInventory_SaveEntryFloat, Shield)
    DefineUStructProperty(FFortInventory_SaveEntryUint8, ClassSlot)
    DefineUStructProperty(FFortInventory_SaveEntryUint8, TeamIndex)
    DefineUStructProperty(FFortInventory_SaveEntryItems, Items)
    DefineUStructProperty(FFortInventory_SaveEntryCheckpoints, Checkpoints)
    DefineUStructProperty(FFortInventory_SaveEntryTransform, PlayerTransform)
    DefineUStructProperty(FFortInventory_MinigameStats, MinigameStats)
};

// What a Save Point device saves and gives back (its options).
struct FFortInventory_SaveEntrySettings
{
    DefineUnrealStruct(FFortInventory_SaveEntrySettings, FortniteGame)

public:
    DefineUProperty(bool, bIncludeHealthAndShield)
    DefineUProperty(bool, bIncludeClassSlot)
    DefineUProperty(bool, bIncludeTeamIndex)
    DefineUProperty(bool, bIncludeMinigameStats)
    DefineUProperty(bool, bIncludeInventory)
    DefineUProperty(bool, bIncludeResources)
    DefineUProperty(bool, bIncludeCheckpoints)
    DefineUProperty(bool, bIncludePlayerLocation)
};

// A save read for a player who can't take it yet.
struct FPendingToApplyData
{
    DefineUnrealStruct(FPendingToApplyData, FortniteGame)

public:
    DefineUProperty(TWeakObjectPtr<AFortPlayerController>, PlayerController)
    DefineUProperty(TWeakObjectPtr<AFortPlayerState>, PlayerState)
    DefineUProperty(TWeakObjectPtr<AFortMinigame>, Minigame)
    DefineUStructProperty(FFortInventory_SaveEntry, SaveEntry)
};

// Creative's Save Point device (CRD_SavePoint). Its saving is whole in 16.10 (StorePlayerRelatedData and StoreAllMinigamePlayersData,
// 0x46A7164 makes the entry, the Clear ones); the three loads read the entry (GetData 0x46B6564) and drop it: ApplyPlayerData is gone.
class UFortCreativePersistenceComponent : public UActorComponent
{
    DefineUnrealClass(UFortCreativePersistenceComponent, FortniteGame)
    DefineUFunction(LoadPlayerRelatedData)
    DefineUFunction(LoadPlayersDataNeededAfterSpawn)
    DefineUFunction(LoadPlayersDataNeededBeforeSpawn)
    DefineUFunction(OnPlayerPawnFinishedTeleported)
    DefineUFunction(RequireVolumeInventoryForAllPlayers)

public:
    // Broadcast with the player's controller once their save is applied (the device's "when loaded" channel).
    DefineUProperty(FMulticastScriptDelegate, OnPlayerDataLoaded)
    DefineUStructProperty(FFortInventory_SaveEntrySettings, SaveEntrySettings)
    DefineUProperty(TArray<UClass*>, ItemClassesNotToSave)
    DefineUStructArrayProperty(FPendingToApplyData, PendingToApplyData)

    // The device's "load" channel, a player who spawned after joining a running game, and with "Every Spawn" each spawn.
    void LoadPlayerRelatedData(AFortPlayerState* PlayerState, AFortMinigame* Minigame);
    // The device's two steps of a game's start: as it sets up (the checkpoints and where each player starts) and once it is in progress.
    void LoadPlayersDataNeededBeforeSpawn(AFortMinigame* Minigame);
    void LoadPlayersDataNeededAfterSpawn(AFortMinigame* Minigame);
    // Bound to the minigame's OnPawnTeleportedForMinigame while a save waits for it.
    void OnPlayerPawnFinishedTeleported(AFortPlayerPawn* FortPlayerPawn);

    static void HookNatives();

private:
    bool GetPlayerData(AFortPlayerState* PlayerState, AFortMinigame* Minigame, FFortInventory_SaveEntry& OutEntry) const;
    void ApplyPlayerData(AFortPlayerState* PlayerState, const FFortInventory_SaveEntry& SaveEntry, AFortMinigame* Minigame);
    void OnPlayerPawnSpawnedApplyData(AFortPlayerController* PlayerController);
    void ApplyItems(AFortPlayerController* PlayerController, const FFortInventory_SaveEntry& SaveEntry) const;
    bool IsSavedItem(UObject* ItemDefinition) const;

    DECLARE_FUNCTION(execLoadPlayerRelatedData);
    DECLARE_FUNCTION(execLoadPlayersDataNeededBeforeSpawn);
    DECLARE_FUNCTION(execLoadPlayersDataNeededAfterSpawn);
    DECLARE_FUNCTION(execOnPlayerPawnFinishedTeleported);
    DECLARE_FUNCTION(execOnPlayerPawnSpawnedApplyData);

    // UFortPlayerSaveComponent's reader (0x46B6564) and UpdateCheckpointsFromSave (0x46BED90).
    static inline void (*GetData)(UActorComponent* PlayerSaveComponent, const void* PlayerId, void* Unused, void* OutEntry) = nullptr;
    static inline void (*UpdateCheckpointsFromSave)(UFortCreativePersistenceComponent* This, AFortPlayerState* PlayerState, AFortMinigame* Minigame, const void* CheckpointsList) = nullptr;
    static inline UFunction* SpawnedFunction = nullptr;
};

// The island's answer whether its players may clear their own saves (the island menu), from its Save Point devices' options.
class UFortVolumePersistenceOptions : public UActorComponent
{
    DefineUnrealClass(UFortVolumePersistenceOptions, FortniteGame)
    DefineUFunction(RegistryFortCreativePersistenceComponent)
    DefineUFunction(UpdatePersistenceComponent)
    DefineUFunction(UnregistryFortCreativePersistenceComponent)
    DefineUFunction(GetFirstOrderedPersistenceComponent)

public:
    // Replicated.
    DefineBitfieldUProperty(bAllowPlayerToClearData)

    // The stripped natives of the device's Blueprint.
    void RegistryFortCreativePersistenceComponent(UFortCreativePersistenceComponent* Component, bool bComponentAllowsPlayerToClearData);
    void UnregistryFortCreativePersistenceComponent(UFortCreativePersistenceComponent* Component);
    UFortCreativePersistenceComponent* GetFirstOrderedPersistenceComponent() const;

    static void HookNatives();

private:
    // TMap<UFortCreativePersistenceComponent*, FFortCreativePersistenceOptions>, whose struct is its one bool.
    using FOptionsMap = TMap<UObject*, bool>;
    static inline Reflection::FMemberInfo Member_FortCreativePersistenceOptionsMap{ &StaticReflectionOwner, TEXT("FortCreativePersistenceOptionsMap"), sizeof(FOptionsMap), Reflection::EMemberKind::Value };
    FOptionsMap& GetOptionsMap() const { return Reflection::AccessMember<FOptionsMap>(this, Member_FortCreativePersistenceOptionsMap); }
    void UpdateAllowPlayerToClearData();

    DECLARE_FUNCTION(execRegistryFortCreativePersistenceComponent);
    DECLARE_FUNCTION(execUnregistryFortCreativePersistenceComponent);
    DECLARE_FUNCTION(execGetFirstOrderedPersistenceComponent);
};
