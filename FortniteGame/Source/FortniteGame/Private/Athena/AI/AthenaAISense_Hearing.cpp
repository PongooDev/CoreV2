#include "pch.h"
#include "Athena/AI/AthenaAISense_Hearing.h"
#include "AI/FortAIDirector.h"
#include "Finder.h"
#include "Hooks.h"

void UAthenaAISense_Hearing::HookCallSites()
{
#if WITH_SERVER_CODE
    // Update reads Cast<AAthenaAIDirector>(AFortAIDirector::GetCurrent(GetWorld())) and, without a director, empties the
    // noise queue unheard: every player's footsteps are dropped, and a dormant Fiend (200 cm sight) only reacts once it is
    // hit or walked into (#730).
    if (uint8_t* Call = Finder::AthenaHearingDirectorGetCurrentCall())
    {
        Hooks::RedirectCall(L"UAthenaAISense_Hearing::Update AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&AFortAIDirector::GetCurrent));
    }
#endif
}
