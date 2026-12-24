#include "pch.h"
#include "Athena/AI/AthenaAISense_Hearing.h"
#include "AI/FortAIDirector.h"
#include "Finder.h"
#include "Hooks.h"

#if WITH_SERVER_CODE
extern int32_t GHearState; // TEST ONLY
static AFortAIDirector* HearProbe(const UObject* W) { return GHearState ? AFortAIDirector::GetCurrent(W) : nullptr; }
#endif
void UAthenaAISense_Hearing::HookCallSites()
{
#if WITH_SERVER_CODE
    // Update reads Cast<AAthenaAIDirector>(AFortAIDirector::GetCurrent(GetWorld())) and, without a director, empties the
    // noise queue unheard: every player's footsteps are dropped, and a dormant Fiend (200 cm sight) only reacts once it is
    // hit or walked into (#730).
    // From 13.20 Core's stand-in director is an AAthenaAIDirector, which Update's cast takes. The noises of a shot are the
    // game's own (14.00: UFortGameplayAbility_RangedWeapon's OnTargetDataReadyCallback 0x1B8A3D0 WeaponFiring, the hit's
    // 0x1B71080 ProjectileImpact), and a henchman who hears one is alerted. 12.00 to 13.00's stand-in is a plain
    // AFortAIDirector: nobody hears there.
    if (uint8_t* Call = Finder::AthenaHearingDirectorGetCurrentCall())
    {
        Hooks::RedirectCall(L"UAthenaAISense_Hearing::Update AFortAIDirector::GetCurrent", Call, reinterpret_cast<void*>(&HearProbe));
    }
#endif
}
