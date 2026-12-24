#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

class APawn;

// The skill part of an AI spawner data (seen from 13.20 on): the skill sets by reflection (GetSkillSets), the skill they are read at
// and whether the match's average MMR takes its place. 12.61 has no such class.
class UFortAthenaAISpawnerDataComponent_SkillsetBase : public UObject
{
    DefineUnrealClass(UFortAthenaAISpawnerDataComponent_SkillsetBase, FortniteGame)
    DefineUFunction(GetSkill)
    DefineUFunction(GetSkillSets)
    DefineUFunction(ShouldUseMatchMMRToOverrideSkillLevel)
};

class UFortAthenaAISpawnerDataComponent_AIBotSkillset : public UFortAthenaAISpawnerDataComponent_SkillsetBase
{
    DefineUnrealClass(UFortAthenaAISpawnerDataComponent_AIBotSkillset, FortniteGame)

public:
    // SpawnAI's step that gives the spawned bot its skill sets and skill. Intact on 13.20 and 13.40 (CL-14113327 0x1DFAD40),
    // the shared empty function on 14.00 (CL-14211474, slot 0x4D), where every other component keeps its own: henchmen,
    // Stark robots, Doom and the neutral men ran on the skill sets' class defaults (no stealth meter, wrong sight and
    // forget times). Restored from 13.40's body.
    void OnSpawned(APawn& PawnAI) const;
    // Swaps the slot in the vtables of this class and its native children where it is the stripped stub.
    static void HookVTables();

private:
    static void OnSpawnedHK(const UFortAthenaAISpawnerDataComponent_AIBotSkillset* This, APawn& PawnAI);
};
