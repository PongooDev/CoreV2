#include "pch.h"
#include "AI/Navigation/NavigationData.h"
#include "Natives.h"
#include "ObjectLayout.h"

bool ANavigationData::CancelBuild()
{
    if (Natives::ANavigationData_CancelBuildIndex < 0)
    {
        return false;
    }
    CallVirtual<void>(this, Natives::ANavigationData_CancelBuildIndex);
    return true;
}
