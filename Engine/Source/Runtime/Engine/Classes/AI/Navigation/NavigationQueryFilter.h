#pragma once

#include "AI/Navigation/NavArea.h"
#include "Reflection.h"
#include "StructArray.h"
#include "Templates/SubclassOf.h"
#include "UObject/Object.h"

struct FNavigationFilterArea
{
    DefineMovedUnrealStruct(FNavigationFilterArea, NavigationSystem, Engine)
    DefineUProperty(TSubclassOf<UNavArea>, AreaClass)
    DefineUProperty(float, TravelCostOverride)
    DefineBitfieldUProperty(bOverrideTravelCost)
    static bool CanOverrideTravelCost() { return StaticStruct() && Member_AreaClass.IsAvailable() && Member_TravelCostOverride.IsAvailable() && Member_bOverrideTravelCost.IsAvailable(); }
};

// What a path request makes of the navigation areas (its FilterClass). GetQueryFilter reads the class default object's
// Areas and keeps the filter it makes of them on the navigation data, by class (ANavigationData::QueryFilters).
class UNavigationQueryFilter : public UObject
{
    DefineMovedUnrealClass(UNavigationQueryFilter, NavigationSystem, Engine)

public:
    DefineUStructArrayProperty(FNavigationFilterArea, Areas)

    static bool HasAreas() { return StaticClass() && Member_Areas.IsAvailable() && FNavigationFilterArea::CanOverrideTravelCost(); }
    void AddTravelCostOverride(TSubclassOf<UNavArea> AreaClass, float TravelCost);
};
