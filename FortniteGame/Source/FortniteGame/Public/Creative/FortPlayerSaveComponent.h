#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Templates/SharedPointer.h"

class AFortMinigame;
class AFortVolume;
class FJsonObject;
class UVkPersistence;

// The players' saves on one project (a Creative island), 16.10's (CL-15913292). Whole in the build but for who makes one and sets
// it up: nothing of it is reflected, its members are UVkPersistenceManager's in FortPlayerSaveComponent.cpp.
class UVkPersistenceManager : public UObject
{
    DefineUnrealClass(UVkPersistenceManager, VkPersistence)
};

// What an island volume keeps of its players (16.10 on): each one's persistence, loaded before they may play on an island with a
// Save Point device and written out as they leave (0x45F7BB8, whole).
class UFortPlayerSaveComponent : public UActorComponent
{
    DefineUnrealClass(UFortPlayerSaveComponent, FortniteGame)
    DefineUProperty(UVkPersistenceManager*, PersistenceManager)

public:
    using FOnPersistenceEvent = TMulticastDelegate<const FUniqueNetIdWrapper&>;

    // Whether the build has the component with the members below around PersistenceManager.
    static bool IsAvailable();

    // The volume's component, ready for the island loaded on it: a new one where the last was another island's. Null where the saves
    // can't be reached at all, so nobody waits for them.
    static UFortPlayerSaveComponent* GetForLoadedIsland(AFortVolume* Volume);

    // Broadcast by OnPersistenceLoaded (0x46B4CB4) with the player whose save is there, or couldn't be had.
    FOnPersistenceEvent& OnPersistenceReady() const;
    FOnPersistenceEvent& OnPersistenceFailed() const;

    // The build's own RequireVolumeInventoryForAllPlayers (0x4E1F000), which nothing calls any more: asks for the save of each player
    // of the game that wasn't asked for yet.
    static void RequireVolumeInventoryForAllPlayers(AFortMinigame* Minigame);
    // Whether the player's save was asked for and hasn't come or failed yet.
    bool IsLoadingForPlayer(const FUniqueNetIdRepl& PlayerId) const;
    // Core's: the player was let in without their save. Should it still come, it is let go (see LetGoOfLateSave), so that the
    // autosave doesn't write what they start with over it.
    void GiveUpOnPlayer(const FUniqueNetIdRepl& PlayerId);
    bool LetGoOfLateSave(const FUniqueNetIdWrapper& PlayerId);
    // Core's: the player starts or joins a game, which waits for their save again.
    void ExpectPlayer(const FUniqueNetIdRepl& PlayerId);

private:
    // As the build sets it: 2 with the player's entry (0x469F76C), 1 or 3 with the answer, 4 while it writes a leaving player's save.
    enum EState : int32_t
    {
        Failed = 1,
        Loading = 2,
        Loaded = 3,
    };

    // The value of the unreflected map of the players (0x46B4CB4), by their FUniqueNetIdWrapper.
    struct FPlayerPersistence
    {
        UVkPersistence* Persistence;
        TSharedPtr<FJsonObject> Document;
        int32_t State;
    };

    FPlayerPersistence* FindPlayer(const FString& PlayerId) const;
    // Epic's (21.40), inlined into nothing in RequireVolumeInventoryForPlayer (0x46BA5F0 only sets its "done" flag): the manager for
    // the island loaded on the volume.
    bool LazyInitPersistenceManager();
    uint8_t* GetMembers() const;
};
