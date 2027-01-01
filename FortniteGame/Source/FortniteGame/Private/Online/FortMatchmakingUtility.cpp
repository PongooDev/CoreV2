#include "pch.h"
#include "Online/FortMatchmakingUtility.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Natives.h"

DEFINE_LOG_CATEGORY_STATIC(LogMatchmakingUtility, Log, All);

// 16.00 (0x48A6C10): the update manager answers its check half a second after it is done, on a timer (0x14BF114, "External
// CheckComplete"), and the handler goes on to QoSSettings_UpdateManager_Success whatever the state is by then. When the ended match sent
// the player to the lobby in that half second, FailMatchmakingFlow (0x489495C) had ended the matchmaking already: Idle became
// _Success and stayed, so the lobby showed a queue that wasn't there and took no Ready Up. Another step's handler (0x489AB8C) has the
// test: `if (State == ...) ChangeState(...)`.
void FFortMatchmakingUtility::ChangeStateAfterUpdateCheck(FFortMatchmakingUtility* This, uint8_t NewState)
{
    const uint8_t State = *(reinterpret_cast<const uint8_t*>(This) + Natives::FFortMatchmakingUtility_StateOffset);
    if (State != Natives::FFortMatchmakingUtility_WaitsForUpdateManagerState)
    {
        UE_LOG(LogMatchmakingUtility, Log, TEXT("The update manager's check is done, but the matchmaking that asked for it isn't waiting any more (state %d)"), static_cast<int32_t>(State));
        return;
    }
    Natives::FFortMatchmakingUtility_ChangeState(This, NewState);
}

void FFortMatchmakingUtility::HookCallSites()
{
    if (uint8_t* const Call = Finder::UpdateManagerCheckCompleteCall())
    {
        Hooks::RedirectCall(L"FFortMatchmakingUtility -> ChangeState (the update manager's check)", Call, reinterpret_cast<void*>(&ChangeStateAfterUpdateCheck));
    }
}
