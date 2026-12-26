#pragma once

#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

// The points a henchman, boss or Stark robot walks between. From 14.00 the living world's events spawn at them, by the tags
// of the path (Gasket.Location.*).
class AFortAthenaPatrolPath : public AActor
{
    DefineUnrealClass(AFortAthenaPatrolPath, FortniteGame)
    DefineUFunction(OnCurrentPlaylistLoaded)

public:
    // From 14.00.
    DefineOptionalUProperty(FGameplayTagContainer, GameplayTags)
    static bool HasGameplayTags() { return Member_GameplayTags.IsAvailable(); }
    DefineUProperty(TArray<AActor*>, PatrolPoints)
    // From 14.00: how many may walk it (-1: no limit), and how many do.
    DefineOptionalUProperty(int32_t, MaxConcurrentUsage)
    DefineOptionalUProperty(int32_t, CurrentConcurrentUsage)

    // Epic's binds the game state's OnCurrentPlaylistLoaded (stripped: the class has the slot of its base), whose handler
    // (14.00 0x1E6F080) tells the living world manager of the path. The manager takes those there as its events start by
    // itself, so the handler is run here for the ones whose level streams in later, as a Quinjet's landing site does.
    void BeginPlay();
    // The one call in Function of the stripped UFortServerBotManagerAthena::GetServerBotManager (`xor eax, eax; ret`); null
    // unless there is exactly one.
    static uint8_t* FindServerBotManagerCall(uintptr_t Function);

    static void HookVTables();

private:
    static void BeginPlayHK(AFortAthenaPatrolPath* This);
};
