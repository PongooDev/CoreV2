#pragma once

#include "UObject/Object.h"

class AFortPlayerController;
class UFortWorldItemDefinition;

class UFortItemCollectedParams : public UObject
{
    DefineUnrealClass(UFortItemCollectedParams, FortniteGame)
    DefineUFunction(SetParams)

public:
    UFortItemCollectedParams* SetParams(UFortWorldItemDefinition* CollectedItemDefinition, AFortPlayerController* CollectedBy, int32_t AmountCollected);

    // bCountForCollectionQuest: false keeps it from the Collect quests (an item a player had before).
    static void SendItemCollected(AFortPlayerController* CollectedBy, UFortWorldItemDefinition* CollectedItemDefinition, int32_t AmountCollected, bool bCountForCollectionQuest = true);
};
