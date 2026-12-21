#pragma once

// Client-only logging (CoreClient.dll). The server has none: its lobby half was a detour on the intact
// AFortLobbyBeaconClient::ServerSetHeroType_Implementation (12.61 CL-13498980 +0x21A9A10), which logs "ServerSetHeroType %s"
// itself (Verbose), and Core doesn't hook intact server code for logging (Area FQ).
namespace Diagnostics
{
    void HookLobbyClient();
    void HookQuestTiles();
}
