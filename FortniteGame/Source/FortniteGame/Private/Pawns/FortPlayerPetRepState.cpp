#include "pch.h"
#include "Pawns/FortPlayerPetRepState.h"
#include "Engine/World.h"

// 11.01 (CL-9728272) 0x13A59F0, which only petting the pet (0x13A5330) still calls. 6.00 (CL-4402180) has no petting and so
// no such function, only its log string (0x3932660), so this is Core's copy on every build.
void AFortPlayerPetRepState::ServerTriggerResponse(const FPetResponseFromQuestSystem& Response)
{
#if WITH_SERVER_CODE
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }
    // Epic's asks the game state for GetServerWorldTimeSeconds, the world's own time on the server.
    FPetStimuliRepData& Stimuli = StimuliTag;
    Stimuli.Stimuli = static_cast<const FGameplayTag&>(Response.ResponseTag);
    Stimuli.GameTimeEnd = World->GetTimeSeconds() + static_cast<float>(Response.ResponseDuration);
    ForceNetUpdate();
#endif
}
