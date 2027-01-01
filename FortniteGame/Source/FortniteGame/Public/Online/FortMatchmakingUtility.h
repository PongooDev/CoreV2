#pragma once

#include <cstdint>

// The client's matchmaking, step by step (EMatchmakingUtilityState). Unreflected: what Core needs of it is found in the build.
class FFortMatchmakingUtility
{
public:
    // Client, 16.00+: the answer to the update manager's check changes the state only while the state still waits for it.
    static void HookCallSites();

private:
    static void ChangeStateAfterUpdateCheck(FFortMatchmakingUtility* This, uint8_t NewState);
};
