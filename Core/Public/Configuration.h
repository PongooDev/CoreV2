#pragma once

#include <string>

struct FCoreConfiguration
{
    std::wstring Backend = L"http://127.0.0.1:5595";
    // -CoreMap=<map URL>: the map a server starts on, with its options (Battle Royale:
    // /Game/Athena/Maps/Athena_Terrain?playlistId=2). The game turns a first argument without a dash into a switch
    // ("-Athena_Terrain"), so StartGameInstance never sees a map URL there.
    std::wstring Map;
    // -CoreMode=BattleRoyale: the server hosts Battle Royale, on the map and playlist the build's own data names, and
    // registers with the matchmaking service (Core-Docs Athena-Plan.md). Without it the server is Save the World's.
    std::wstring Mode;
    // -CoreBotMatch (testing only): a Battle Royale server with "Force player AIs" on starts its match with no players
    // at all, bots only, so a headless server can play a whole match (CoreV2 #233).
    bool bBotMatch = false;
    // -CoreBotNoNavigation (testing only): the bots steer without the invoker navmesh.
    bool bBotNoNavigation = false;
    // -CoreBotHotDrop (testing only): every bot lands around the same spot, so a short headless match has fights.
    bool bBotHotDrop = false;
    // -CoreTraceQuestDamage logs the Damage events that reach Battle Royale's restored quest sender.
    bool bTraceQuestDamage = false;
    // -CoreEditOnRelease and -CoreResetOnRelease (client only, the launcher's options): letting go of the building edit's
    // select or reset button confirms the edit (AFortPlayerController::HookEditActions).
    bool bEditOnRelease = false;
    bool bResetOnRelease = false;
    // -CoreCreativeBattleRoyaleIsland: a server on the Battle Royale map serves Creative alone, with the whole map as one
    // Creative island (AFortCreativePortalManager::SpawnBattleRoyaleIsland).
    bool bCreativeBattleRoyaleIsland = false;
    // -CoreBotTeamSize=N (testing only): a bots-only match plays teams of N (2 duos, 4 squads) whatever its playlist.
    int32_t BotTeamSize = 0;

    bool IsBattleRoyale() const;
};

namespace Configuration
{
    void Load();
    const FCoreConfiguration& Get();
}
