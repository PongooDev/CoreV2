#pragma once

// The host's own commands to a running server, typed in Core Launcher's Logs page. Core's, not Epic's.
namespace FortHostCommands
{
    // Opens \\.\pipe\CoreV2.Server.<process id>, which takes one UTF-8 command per connection. Only the account that runs
    // the server (and this PC's administrators) can write to it, and Windows refuses it to other PCs, so a command never
    // comes over the network: Core-Backend and its remote admin panel have no part in it.
    void Listen();
}
