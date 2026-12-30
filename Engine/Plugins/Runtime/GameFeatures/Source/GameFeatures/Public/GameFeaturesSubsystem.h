#pragma once

#include "Containers/ScriptMap.h"
#include "Reflection.h"
#include "UObject/Object.h"
#include "UObject/UObjectIterator.h"

// From 15.30: the engine's GameFeatures plugin has the plugins' state machines, FortniteGame's UFortGameFeaturePluginManager
// is its policies.
class UGameFeaturesSubsystem : public UObject
{
    DefineUnrealClass(UGameFeaturesSubsystem, GameFeatures)

public:
    // TMap<FString, UGameFeaturePluginStateMachine*>, by the plugin's URL.
    DefineUProperty(FScriptMap, GameFeaturePluginStateMachines)
    // UGameFeaturesProjectPolicies.
    DefineUProperty(UObject*, GameSpecificPolicies)

    // GEngine's one (an engine subsystem); null before the engine has made it and on builds without the class.
    static UGameFeaturesSubsystem* Get()
    {
        const TObjectIterator<UGameFeaturesSubsystem> It;
        return *It;
    }
};
