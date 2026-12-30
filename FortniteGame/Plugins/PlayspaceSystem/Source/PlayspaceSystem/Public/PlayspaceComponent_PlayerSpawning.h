#pragma once

#include "Components/ActorComponent.h"
#include "Reflection.h"

struct FPlayspaceSpawningInfo;
struct FPlayspaceUser;

// Queues a playspace's users for their pawn (Party Royale's is UPapayaPlayerSpawningComponent, from 14.20). A player there
// gets a pawn only through UPlayspaceGameStateComponent_PlayerSpawningManager's queue: its PlayerCanRestart, which the
// Playspace game mode asks, refuses everyone who isn't in it.
class UPlayspaceComponent_PlayerSpawning : public UActorComponent
{
    DefineUnrealClass(UPlayspaceComponent_PlayerSpawning, PlayspaceSystem)

public:
    DefineBitfieldUProperty(bQueueUserForSpawnWhenAdded)
    DefineUProperty(float, SpawnDelayMin)
    DefineUProperty(float, SpawnDelayMax)

    // Where and when the user's pawn comes. False where the playspace has no place for it.
    bool GetSpawnInfo(const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo);
    void OnPlayspaceUserAdded(FPlayspaceUser& AddedUser);

    static void HookNatives();

protected:
    static int32_t GetSpawnInfoSlot() { return GetSpawnInfoIndex; }

private:
    static bool GetSpawnInfoHK(UPlayspaceComponent_PlayerSpawning* This, const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo);
    static void OnPlayspaceUserAddedHK(UPlayspaceComponent_PlayerSpawning* This, FPlayspaceUser& AddedUser);
    static int32_t FindGetSpawnInfoIndex();

    static inline int32_t GetSpawnInfoIndex = -1;
};
