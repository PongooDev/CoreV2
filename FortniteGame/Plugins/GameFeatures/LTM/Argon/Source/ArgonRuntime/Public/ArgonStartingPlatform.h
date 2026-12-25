#pragma once

#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Reflection.h"

// What the racers of one route start from. The levels place every route's.
class AArgonStartingPlatform : public AActor
{
    DefineUnrealClass(AArgonStartingPlatform, ArgonRuntime)
    DefineUFunction(OnRep_IsEnabled)

public:
    DefineUProperty(FGameplayTagContainer, GameplayTags)
    DefineUProperty(bool, bIsEnabled)

    static bool IsAvailable() { return StaticClass() && Member_GameplayTags.IsAvailable() && Member_bIsEnabled.IsAvailable() && FindStaticFunction_OnRep_IsEnabled(); }

    // Best guess at the name of the stripped setter.
    void SetIsEnabled(bool bEnabled);
};
