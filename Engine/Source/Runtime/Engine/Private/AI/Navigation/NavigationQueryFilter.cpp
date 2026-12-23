#include "pch.h"
#include "AI/Navigation/NavigationQueryFilter.h"

void UNavigationQueryFilter::AddTravelCostOverride(TSubclassOf<UNavArea> AreaClass, float TravelCost)
{
    FNavigationFilterArea& Area = Areas.AddDefaulted();
    Area.AreaClass = AreaClass;
    Area.bOverrideTravelCost = true;
    Area.TravelCostOverride = TravelCost;
}
