#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Reflection.h"
#include "UObject/Stack.h"

class AFortAIPawn;
class UFortAIEncounterInfo;

// Horde Rush (Playlist_Mash_Squads, MashMutator_C; offered from 9.21). The mutator is the build's own but for the calls of
// server functions in it.
class AFortAthenaMutator_Mash : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_Mash, FortniteGame)
    DefineUFunction(HandleAISpawned)

public:
    // The loot tier group of the area the match is at: each new phase (CL-10082788 0x1455500) takes it from LootTierOverrides by
    // the safe zone's index, Loot_Deimos_POI_01 in the first area (3) to _03 in the last two (9 and 11), and none while the
    // players move. Nothing else in the build uses it.
    DefineUProperty(FName, CurrentLootTierGroupOverride)

    // The area's encounter spawned SpawnedEnemy. The build (CL-10082788 0x1442C00) keeps the binding of its OnDamaged, for the
    // score, and runs first; what it lost is the enemy's loot tier group.
    void HandleAISpawned(UFortAIEncounterInfo* Encounter, AFortAIPawn* SpawnedEnemy);
    DECLARE_FUNCTION(execHandleAISpawned);

    static void HookNatives();

private:
    static inline void (*HandleAISpawnedOG)(AFortAthenaMutator_Mash* This, UFortAIEncounterInfo* Encounter, AFortAIPawn* SpawnedEnemy) = nullptr;
};
