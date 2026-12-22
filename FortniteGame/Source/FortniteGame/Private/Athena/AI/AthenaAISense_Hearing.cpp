#include "pch.h"
#include "Athena/AI/AthenaAISense_Hearing.h"
#include "AI/FortAIDirector.h"
#include "Athena/AI/AthenaAIDirector.h"
#include "Finder.h"
#include "Hooks.h"

// From 13.20 Core's stand-in director is an AAthenaAIDirector (AFortGameModeZone::CreateAIDirector), which Update's cast takes,
// so every AI pawn and bot would start to hear. What that costs isn't settled: with 99 bots in 13.20's warmup the game thread's
// median was 27.6 ms with it and 23.0 ms without, on a PC that wasn't quiet. Until it is, the stand-in stays unheard, as the
// plain AFortAIDirector was. Epic's own Blueprint director is heard.
static AFortAIDirector* GetHearingDirector(const UObject* WorldContextObject)
{
    AFortAIDirector* const AIDirector = AFortAIDirector::GetCurrent(WorldContextObject);
    const bool bStandIn = AIDirector && AFortAIDirector::HasPendingAlivePawns() && AIDirector->GetClass() == AAthenaAIDirector::StaticClass();
    return bStandIn ? nullptr : AIDirector;
}

void UAthenaAISense_Hearing::HookCallSites()
{
#if WITH_SERVER_CODE
    // Update reads Cast<AAthenaAIDirector>(AFortAIDirector::GetCurrent(GetWorld())) and, without a director, empties the
    // noise queue unheard: every player's footsteps are dropped, and a dormant Fiend (200 cm sight) only reacts once it is
    // hit or walked into (#730).
    if (uint8_t* Call = Finder::AthenaHearingDirectorGetCurrentCall())
    {
        Hooks::RedirectCall(L"UAthenaAISense_Hearing::Update AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&GetHearingDirector));
    }
#endif
}
