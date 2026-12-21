#include "pch.h"
#include "AI/FortNavSystem.h"
#include "Building/BuildingStructuralSupportSystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"

// Finder's results (std::vector of addresses and call pairs), kept by rule.
#include <vector>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFortNavigation, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortNavigation)

void UFortNavSystem::OnNavDataRegistered(ANavigationData* NavData)
{
    Reflection::FParams Params(StaticFunction_OnNavDataRegistered());
    Params.Set(L"NavData", reinterpret_cast<UObject*>(NavData));
    Params.Call(this);
}

// PrepareBoundsAndUnlock's slot in UFortNavSystem's vtable (6.31 0x65, 12.21 0x7E). The function that logs its bounds,
// taken only when it calls ConditionalPopulateNavOctree itself (a body that is there, not a stub left with its string).
static int32_t PrepareBoundsAndUnlockIndex()
{
    static const int32_t Index = []
    {
        const std::vector<uintptr_t> Refs = Finder::StringRefs(L"Auto generating navigation bounds: %s");
        const uintptr_t Function = Refs.size() == 1 ? Finder::FunctionStart(Refs[0]) : 0;
        const uintptr_t FunctionEnd = Function ? Finder::FunctionEnd(Function) : 0;
        const uintptr_t PopulateOctree = reinterpret_cast<uintptr_t>(Natives::UNavigationSystem_ConditionalPopulateNavOctree);
        bool bIntact = false;
        for (const auto& [Site, Target] : FunctionEnd && PopulateOctree ? Finder::DirectCalls(Function, FunctionEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>())
        {
            bIntact = bIntact || Target == PopulateOctree;
        }
        UObject* Default = FunctionEnd && PopulateOctree && UFortNavSystem::StaticClass() ? UFortNavSystem::StaticClass()->GetDefaultObject() : nullptr;
        void* const* VTable = Default ? *reinterpret_cast<void* const* const*>(Default) : nullptr;
        // 10.10+ make ConditionalPopulateNavOctree virtual, so the intact body calls it through the vtable (call
        // [rax+320h], UNavigationSystemV1 slot 0x64: 12.10 0x15F1BA0 -> 0x467F4A0, 12.21 0x162FF90 -> 0x472A6D0).
        for (const int32_t Displacement : !bIntact && VTable ? Finder::DecodedVirtualCallDisplacements(Function) : std::vector<int32_t>())
        {
            bIntact = bIntact || (Displacement > 0 && Displacement % 8 == 0 && Displacement / 8 < 0x200 && reinterpret_cast<uintptr_t>(VTable[Displacement / 8]) == PopulateOctree);
        }
        for (int32_t Slot = 0; bIntact && VTable && Slot < 0x200; ++Slot)
        {
            if (reinterpret_cast<uintptr_t>(VTable[Slot]) == Function)
            {
                UE_LOG(LogFortNavigation, Log, TEXT("Finder: UFortNavSystem::PrepareBoundsAndUnlock is slot 0x%X (+0x%llX)"), Slot, Function - Finder::ImageBase());
                return Slot;
            }
        }
        UE_LOG(LogFortNavigation, Log, TEXT("Finder: UFortNavSystem::PrepareBoundsAndUnlock not found (%llu log string refs, body %s)"), Refs.size(), bIntact ? L"intact" : L"not found or stripped");
        return -1;
    }();
    return Index;
}

bool UFortNavSystem::PrepareBoundsAndUnlock(const FNavigationBounds& Bounds)
{
    const int32_t Index = PrepareBoundsAndUnlockIndex();
    if (Index < 0)
    {
        return false;
    }
    CallVirtual<void>(this, Index, &Bounds);
    return true;
}

bool UFortNavSystem::ConfigureAndUnlockBuilding(UWorld& World, bool bWaitForBuild)
{
    UBuildingStructuralSupportSystem* const SupportSystem = UBuildingStructuralSupportSystem::GetCurrent(reinterpret_cast<UObject*>(&World));
    UNavigationSystem* const NavSys = World.GetNavigationSystem();
    UFortNavSystem* const FortNavSys = NavSys ? Cast<UFortNavSystem>(reinterpret_cast<UObject*>(NavSys)) : nullptr;
    FNavigationBounds Bounds;
    // Epic copies GridBounds straight from the support system; Core reads it where its offset is found (GetGridBounds).
    if (!SupportSystem || !FortNavSys || !SupportSystem->GetGridBounds(Bounds.AreaBox))
    {
        return false;
    }
    Bounds.UniqueID = 42;
    Bounds.Level = FWeakObjectPtr(reinterpret_cast<UObject*>(static_cast<ULevel*>(World.PersistentLevel)));
    if (bWaitForBuild)
    {
        UE_LOG(LogFortNavigation, Warning, TEXT("UFortNavSystem::ConfigureAndUnlockBuilding: bWaitForBuild is not done (EnsureBuildCompletion isn't resolved)"));
    }
    return FortNavSys->PrepareBoundsAndUnlock(Bounds);
}
