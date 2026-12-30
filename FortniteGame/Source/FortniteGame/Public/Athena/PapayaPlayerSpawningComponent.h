#pragma once

#include "PlayspaceComponent_PlayerSpawning.h"

class AFortPlayerStartWarmup;

// Party Royale's places to spawn (from 14.20): a random one of the warmup starts the fewest players were given.
class UPapayaPlayerSpawningComponent : public UPlayspaceComponent_PlayerSpawning
{
    DefineUnrealClass(UPapayaPlayerSpawningComponent, FortniteGame)

public:
    DefineUProperty(TArray<AFortPlayerStartWarmup*>, BestSpawnPoints)

    bool GetSpawnInfo(const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo);
    void FindBestSpawnPoints();

    static void HookVTables();

private:
    static bool GetSpawnInfoHK(UPapayaPlayerSpawningComponent* This, const FPlayspaceUser& User, FPlayspaceSpawningInfo& OutSpawnInfo);
    // Whether starts with a PlayerStartTag are left out. Unreflected, right before BestSpawnPoints (15.21 0xC0).
    bool& OnlyUntaggedStarts();
};
