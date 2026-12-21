#pragma once

#include "GameFramework/Actor.h"
#include "GameFramework/OnlineReplStructs.h"

// The lobby beacon's host. Its OnWorldRecordLoadedChanged (21.40 0x14A63E070, 12.61 +0x219EAA0, 1.7.2 0x6DD650; host
// bit, then EvaluatePermissionToProceedToLobby) has no direct caller: SetupLobbyState binds it to the lobby state's
// WorldRecordLoadedChanged in every build from 1.7.2 to 21.40, so the game lets reserved clients proceed by itself.
class AFortLobbyBeaconHost : public AActor
{
    DefineUnrealClass(AFortLobbyBeaconHost, FortniteGame)
};

// The lobby beacon's replicated state (AFortLobbyBeaconState). From 12.x the client's lobby only travels once
// bWorldRecordLoaded is set (12.21 0x2033740), which the client derives from MissionGeneratorDetailsRequirement and
// MissionGeneratorClassPath; the server fills those in AFortLobbyBeaconState::SetZoneInstanceDetails (12.21 0x208ADD0,
// 21.40 0x14A6525A0), called only from AFortGameMode::OnInitWorldRecordComplete on GameState->LobbyGameState; the
// setter also broadcasts WorldRecordLoadedChanged to the host.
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
