#pragma once

#include "Containers/UnrealString.h"
#include "GameFramework/GameSession.h"

class AFortLobbyBeaconHost;
class APartyBeaconHost;
struct FAuthTokenMcp;

class AFortGameSession : public AGameSession
{
    DefineUnrealClass(AFortGameSession, FortniteGame)

public:
    DefineUProperty(AFortLobbyBeaconHost*, LobbyBeaconHost)
    // An AFortPartyBeaconHost (Online/FortPartyBeaconHost.h).
    DefineUProperty(APartyBeaconHost*, ReservationBeaconHost)

    static bool HasReservationBeacon() { return Member_ReservationBeaconHost.IsAvailable(); }

    static void HookVTables();

    // Server, Creative: turns invites and join in progress back on after the match assignment turned them off
    // (OnServerMatchAssignment, 8.20 0x13DCC70, keeps them only on a mesh node), with the game's own
    // UpdateSessionJoinability, which updates the session and sends the flags to the players. Without invites the
    // players' presence has no GameSessionJoinKey (7.00: "SessionKey", SendPresenceUpdate 0x62C120), so friends get no
    // server tile (Core-Backend #411, #375).
    void AllowFriendsToJoin();

    // Epic's (10.10 0x183DA30, AFortGameSessionDedicated's slot 0x7C8, from the MeshNode= command line at 0x1819EA0):
    // "root" is the Root node, "inner" and "leaf" Inner, "edge" Edge, and UMeshNetworkSubsystem::SetMeshNetworkNodeType
    // (0xA4E6F0) sets it and broadcasts OnMeshNodeTypeChanged. Epic's sets nothing without -EnableMeshNetwork ("mesh
    // networking is disabled") and then creates the host mesh beacon; a Core server has no mesh, so this is only the
    // node type, and only while it is still Unknown.
    void SetMeshNodeType(const FString& NodeType);

private:
    // The identity's OnVerifyAuthComplete delegate, bound in the constructor: the result of ValidateAuth's
    // VerifyAuth(AuthTicket) for each joining player. VerifyResponse is the parsed verify payload (its type isn't in
    // the 21.40 PDB).
    static void OnVerifyAuthCompleteHK(AFortGameSession* This, bool bWasSuccessful, const FAuthTokenMcp& AuthToken, const void* VerifyResponse, const FString& Error);
};
