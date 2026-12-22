#pragma once

#include "UObject/Object.h"

class AFortPlayerController;
class UFortWorldItemDefinition;

class UFortItemDroppedParams : public UObject
{
    DefineUnrealClass(UFortItemDroppedParams, FortniteGame)
    DefineUFunction(SetParams)

public:
    // False where the build names the parameters otherwise.
    bool SetParams(UFortWorldItemDefinition* DroppedItemDefinition, AFortPlayerController* DroppedBy, int32_t AmountDropped);

    static void SendItemDropped(AFortPlayerController* DroppedBy, UFortWorldItemDefinition* DroppedItemDefinition, int32_t AmountDropped);
};
