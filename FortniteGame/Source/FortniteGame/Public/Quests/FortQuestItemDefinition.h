#pragma once

#include "Items/FortItemDefinition.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"

class UFortTandemCharacterData;

// A quest, with what the ones given in a match have (from 15.00).
class UFortQuestItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortQuestItemDefinition, FortniteGame)

public:
    // The character who gives it.
    DefineUProperty(TAssetPtr<UObject>, TandemCharacterData)
    DefineUProperty(TArray<TAssetPtr<UFortItemDefinition>>, TransientPrerequisiteQuests)
    DefineUProperty(bool, bGrantTransientQuestToSquad)
};
