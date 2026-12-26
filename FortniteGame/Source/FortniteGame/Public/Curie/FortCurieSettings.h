#pragma once

#include "Math/Vector.h"
#include "UObject/Object.h"

// 14.60+ (CL-14786821): what the fire manager's config members were.
struct FFortCurieFirePropagationManagerConfig
{
    DefineUnrealStruct(FFortCurieFirePropagationManagerConfig, FortniteGame)

public:
    DefineUProperty(FVector, DefaultFireBoundsExpansion)
    static bool IsAvailable() { return StaticStruct() && Member_DefaultFireBoundsExpansion.IsAvailable(); }
};

// 14.60+: what the Curie.Fire console variables were. The spatial manager keeps a copy of it (+0x28, unreflected).
struct FFortCurieSpatialManagerConfig
{
    DefineUnrealStruct(FFortCurieSpatialManagerConfig, FortniteGame)

public:
    DefineUProperty(float, FireLandscapePropagationApplicationMagnitude)
    DefineUProperty(float, GrassFireInitialPropagationDelay)
    static bool IsAvailable() { return StaticStruct() && Member_FireLandscapePropagationApplicationMagnitude.IsAvailable() && Member_GrassFireInitialPropagationDelay.IsAvailable(); }
};

// 13.00+: the fire system's settings asset. The two configs are new on 14.60.
class UFortCurieSettings : public UObject
{
    DefineUnrealClass(UFortCurieSettings, FortniteGame)

public:
    DefineUStructProperty(FFortCurieFirePropagationManagerConfig, FirePropagationManagerConfig)
    DefineUStructProperty(FFortCurieSpatialManagerConfig, SpatialManagerConfig)

    static bool HasManagerConfigs()
    {
        return StaticClass() && Member_FirePropagationManagerConfig.IsAvailable() && Member_SpatialManagerConfig.IsAvailable() && FFortCurieFirePropagationManagerConfig::IsAvailable()
            && FFortCurieSpatialManagerConfig::IsAvailable();
    }
};
