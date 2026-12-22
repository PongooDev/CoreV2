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

bool ANavigationData::RebuildDirtyAreas(const TArray<FNavigationDirtyArea>& DirtyAreas)
{
    // CancelBuild, TickAsyncBuild, RebuildDirtyAreas (13.00 0x4E836B0, slot 0xD7: the generator's sixth virtual, or
    // SuspendedDirtyAreas while the generation is suspended).
    if (Natives::ANavigationData_CancelBuildIndex < 0)
    {
        return false;
    }
    CallVirtual<void>(this, Natives::ANavigationData_CancelBuildIndex + 2, &DirtyAreas);
    return true;
}
