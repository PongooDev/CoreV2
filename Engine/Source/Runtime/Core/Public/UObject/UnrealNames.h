#pragma once

enum EName
{
    NAME_None = 0,
    // The channels' names from 6.10 (UE 4.22's named channels): Actor is 66h in the game's own CreateChannelByName calls.
    NAME_Actor = 102,
    NAME_Control = 255,
    NAME_Voice = 256,
    NAME_GameNetDriver = 282,
    NAME_BeaconNetDriver = 284,
    NAME_DemoNetDriver = 286,
    // The controller states (11.00's EName-to-string switch, 0x22EE370: 320 "Playing", 322 "Spectating", 325
    // "Inactive"). 10.40's AFortPlayerController::ServerAttemptAircraftJump_Implementation stores NAME_Inactive in
    // StateName before the restart, which APlayerController::ServerRestartPlayer_Implementation requires.
    NAME_Playing = 320,
    NAME_Spectating = 322,
    NAME_Inactive = 325,
};
