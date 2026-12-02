#pragma once

#include "Containers/Array.h"
#include "Reflection.h"
#include "UObject/Object.h"

// A player bot's setup (a UDataAsset, 11.00+): the pawn and what of the bot controller's defaults it overrides.
// UFortServerBotManagerAthena::SpawnBot (11.00 CL-9562734 0x13CDD20) spawns PawnClass and passes each overridden field to
// the bot's configuration, the one the spawning policy's items give their bots (Skill, SkillSets, StartupInventory).
class UFortAthenaAIBotCustomizationData : public UObject
{
    DefineUnrealClass(UFortAthenaAIBotCustomizationData, FortniteGame)

public:
    DefineUProperty(UClass*, PawnClass)
    DefineBitfieldUProperty(bOverrideSkillLevel)
    DefineBitfieldUProperty(bOverrideSkillSets)
    DefineBitfieldUProperty(bOverrideStartupInventory)
    DefineUProperty(float, SkillLevel)
    DefineUProperty(TArray<UObject*>, SkillSets)
    DefineUProperty(UObject*, StartupInventory)
    static bool IsAvailable()
    {
        return StaticClass() && Member_PawnClass.IsAvailable() && Member_bOverrideSkillLevel.IsAvailable() && Member_bOverrideSkillSets.IsAvailable()
            && Member_bOverrideStartupInventory.IsAvailable() && Member_SkillLevel.IsAvailable() && Member_SkillSets.IsAvailable() && Member_StartupInventory.IsAvailable();
    }
};
