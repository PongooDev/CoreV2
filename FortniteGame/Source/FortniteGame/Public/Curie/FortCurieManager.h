#pragma once

#include "Curie/FortCurieSettings.h"
#include "UObject/Object.h"

class UFortCurieFirePropagationManager;
class UFortCurieSpatialManager;

// 13.00+: the game state's fire system, which holds the fire's managers. CurieSettings is new on 14.60 (CL-14786821).
class UFortCurieManager : public UObject
{
    DefineUnrealClass(UFortCurieManager, FortniteGame)

public:
    DefineUProperty(UFortCurieSettings*, CurieSettings)
    DefineUProperty(UFortCurieFirePropagationManager*, FirePropagationManager)
    DefineUProperty(UFortCurieSpatialManager*, SpatialManager)
    static bool HasFireManagers() { return HasCurieSettings() && Member_FirePropagationManager.IsAvailable() && Member_SpatialManager.IsAvailable(); }
    static bool HasCurieSettings() { return StaticClass() && Member_CurieSettings.IsAvailable(); }
};
