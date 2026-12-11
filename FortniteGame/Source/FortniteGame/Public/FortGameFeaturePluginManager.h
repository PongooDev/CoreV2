#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

// From 12.00 (UGameFeaturesProjectPolicies in 21.40): loads the GameFeatures plugins (FortniteGame/Plugins/GameFeatures,
// 12.21's Hoagie, PhysicsProto and Template), which mounts their content roots (/Hoagie/).
class UFortGameFeaturePluginManager : public UObject
{
    DefineUnrealClass(UFortGameFeaturePluginManager, FortniteGame)

public:
    // The server's wait for its own game feature, before the manager's init (UEngine::Init's engine subsystems).
    static void Hook();
};
