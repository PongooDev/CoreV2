#pragma once

#include "Containers/UnrealString.h"

class AFortGameModeAthena;

// Party Royale's screens (12.50 to 14.10, code name Papaya). Each screen of Apollo_Papaya has a replicated
// BP_VideoMeshTrigger with its ScreenName, "Papaya1" (the theatre's Big Screen) or "Papaya2" (the main stage). The mesh's
// Root called its events (RootPlayVideo, RootStopVideo, RootEnableLoopVideo...) and every match server, an Edge
// (AFortGameMode::SetServerMeshNode), replicated the result to its players. An empty VideoUID is the screen's own
// programme; the ids of Epic's concerts came from the Root and aren't in any build.
// Up to 14.00 an Edge also plays the screens' own programmes by itself, from the calendar's GalPromo
// (CheckCalendarForTime, PlayVideoFromCalendar). 14.10's trigger has lost both, and its ReceiveBeginPlay does nothing, so
// without a Root no screen ever starts: Core stands in for it, as for 11.30's event (Athena/CoreGalileoMeshRoot.h).
class FCorePapayaMeshRoot
{
public:
    // From AFortGameModeZone::FinishWorldInitialization, once the server is the pool's Edge: on 14.10 the screens start
    // their own programmes, looped. Nothing on builds without the trigger or on other maps.
    static void SetUp(AFortGameModeAthena* GameMode);
    // Json: the backend's calendar revision answer (AFortGameModeAthena::AskEventCalendarRevision), which for these builds
    // has a value per ScreenName that changes with what the admin panel puts on that screen. What a screen shows is the
    // backend's answer to the player's request for its programme (master.blurl), made each time the screen opens, so a
    // new choice only has to close the screen and open it again for everyone.
    static void HandleShows(AFortGameModeAthena* GameMode, const FString& Json);

private:
    static void RestartScreen(AFortGameModeAthena* GameMode, int32_t Screen);
};
