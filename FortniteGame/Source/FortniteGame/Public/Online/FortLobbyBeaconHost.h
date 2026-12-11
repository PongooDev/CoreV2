#pragma once

#include "GameFramework/Actor.h"
#include "GameFramework/OnlineReplStructs.h"

class AFortLobbyBeaconHost : public AActor
{
    DefineUnrealClass(AFortLobbyBeaconHost, FortniteGame)

public:
    void SetWorldRecordLoaded(bool bInWorldRecordLoaded);
};

// The lobby beacon's replicated state (AFortLobbyBeaconState). From 12.x the client's lobby only travels once
// bWorldRecordLoaded is set (12.21 0x2033740), which the client derives from MissionGeneratorDetailsRequirement and
// MissionGeneratorClassPath; the server fills those in AFortLobbyBeaconState's mission generator setter (12.21
// 0x208ADD0), called only from AFortGameMode::OnInitWorldRecordComplete on GameState->LobbyGameState.
class AFortLobbyBeaconState : public AActor
{
    DefineUnrealClass(AFortLobbyBeaconState, FortniteGame)

public:
    DefineOptionalUProperty(uint8_t, MissionGeneratorDetailsRequirement)
    DefineOptionalUProperty(bool, bWorldRecordLoaded)

    static bool HasWorldRecordLoaded() { return Member_bWorldRecordLoaded.IsAvailable(); }
};

// A player's state on the lobby beacon, which the client joins before the game (AFortLobbyBeaconPlayerState). Its
// ServerSetPartyOwner (1.7.2 0x6E2EB0) stores the client's party leader in PartyOwnerUniqueId.
class ALobbyBeaconPlayerState : public AActor
{
    DefineUnrealClass(ALobbyBeaconPlayerState, Lobby)

public:
    DefineUStructProperty(FUniqueNetIdRepl, UniqueId)
    DefineUStructProperty(FUniqueNetIdRepl, PartyOwnerUniqueId)
};
