#pragma once

#include "FortGameState.h"
#include "UObject/Stack.h"

class AController;
class AFortMission;
struct FFortMissionEvent;

// The boss zone's game state (7.00+, Boss_GameMode: the Storm King's Zone_DUDEBRO_Lake), whose reporting functions
// Mission_DUDEBRO calls. Nothing in the game reads them back: 21.40's class adds only bSentAnalytics and FightStats.
class AFortGameStateBoss : public AFortGameStateZone
{
    DefineUnrealClass(AFortGameStateBoss, FortniteGame)
    DefineUFunction(BossSpawned)
    DefineUFunction(BossKilled)
    DefineUFunction(AllPlayersDied)

public:
    void BossSpawned();
    void BossKilled(const AController* InstigatingController = nullptr);
    void AllPlayersDied();
    DECLARE_FUNCTION(execBossSpawned);
    DECLARE_FUNCTION(execBossKilled);
    DECLARE_FUNCTION(execAllPlayersDied);

    // Core's: logs a mission event of the boss zone, so one server log shows how far the fight went, and with the weak
    // points' and horns' events what health each has left.
    static void LogMissionEvent(const AFortMission* Mission, const FFortMissionEvent& MissionEvent);

    static void HookNatives();

private:
    // Before 7.00 there is no such class: every mission event asks, and a missing class is looked up each time.
    static inline bool bHasBossGameState = false;

    void SendAnalytics(const wchar_t* Outcome);
    FString DescribeBossParts() const;
    void CountPlayers(int32_t& OutPlayersAlive, int32_t& OutTotalPlayers) const;
};
