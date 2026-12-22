#include "pch.h"
#include "Athena/AI/FortAthenaAILODComponent.h"
#include "AI/FortAIDirector.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"

AFortAIDirector* UFortAthenaAILODComponent::GetCurrentAIDirector(const UObject* WorldContextObject)
{
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(WorldContextObject);
    if (AIDirector)
    {
        // Before the first pawn is on the list, so UpdateAILOD never runs without them.
        AIDirector->InitPlayerLODViewConeSettings();
    }
    return AIDirector;
}

void UFortAthenaAILODComponent::HookCallSites()
{
#if WITH_SERVER_CODE
    // Without the director no pawn is on its list, so a level that drops never rises again. An ability with a
    // MinimumRequiredAILODLevel drops it: OnChangedPawnMinimumAILODLevel (13.00 0x1C902D0) takes the pawn down to that
    // minimum and leaves the rest to the next UpdateAILOD. GA_NPC_Parent_Tethered's is Lowest, which puts the pawn to sleep
    // (OnAILODLevelLowest, 13.00 0x2712930: DORM_DormantAll, SetIsSleeping): a Loot Shark hooked with a fishing rod froze
    // for good and let its rider go.
    uint8_t* BeginPlayCall = nullptr;
    uint8_t* EndPlayCall = nullptr;
    if (!Finder::AILODComponentGetCurrentCalls(BeginPlayCall, EndPlayCall) || !AFortAIDirector::CanInitPlayerLODViewConeSettings())
    {
        return;
    }
    // EndPlay first: a pawn that is put on the list has to come off it, the director keeps a raw pointer.
    if (Hooks::RedirectCall(L"UFortAthenaAILODComponent::EndPlay AFortAIDirector::GetCurrent", EndPlayCall, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent)))
    {
        Hooks::RedirectCall(L"UFortAthenaAILODComponent::BeginPlay AFortAIDirector::GetCurrent", BeginPlayCall, reinterpret_cast<void*>(&GetCurrentAIDirector));
    }
#endif
}
