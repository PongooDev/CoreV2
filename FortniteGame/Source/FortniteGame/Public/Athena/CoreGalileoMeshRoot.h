#pragma once

#include "Containers/Array.h"
#include "GameplayTagContainer.h"
#include "UObject/NameTypes.h"
#include "UObject/Stack.h"

class AFortGameModeAthena;
class UObject;

// 11.30's Star Wars event ("Live at Risky Reels", 14 December 2019, code name Galileo) is a live show over Epic's mesh
// network, like 8.51's Unvaulting (Athena/CoreSnowMeshRoot.h). Its match servers ran the playlists tagged
// Athena.Playlist.Galileo (Playlist_Music_High, _Higher, _Lower, _Lowest) as Edge nodes:
//   - BP_GalileoLoader (/Game/Athena/Prototype/Blueprints/Galileo) answers MeshNetworkReady: on an Edge, once the playlist
//     has the tag, it sets LoadGalileoMap (RepNotify), so the server and its clients stream Galileo_scripting;
//   - BP_Galileo_Script there keeps the show's state as replicated members (EventPhase -1..7, Sequence1/2/3StartTime,
//     VideoStartTime, VoteState) and the mesh's metadata key Galileo1. Its Edge branches stream the show's levels and
//     play the sequences from those times (OnRep_Sequence1StartTime in phase 1, OnRep_Sequence2StartTime in 5,
//     OnRep_Sequence3StartTime in 6); its ServerShowPrep times the lead-up from the calendar's GALCD.
// One Root server held that state for every edge and Epic's operator moved the show on there (RootSetPhase: no Blueprint
// calls phases 1, 2, 3, 5 or 6; the Root's own branches set the start times, ProgressToPhase4 after VideoLength and
// ProgressToPhase7 after 120 s). A Core server has no mesh and no Root, so on the event's playlist it is the Edge and
// stands in for the Root and its operator: from the calendar's GAL (the show; Core-Backend's events/galileo2019.js) it
// steps the Blueprint through the phases on the show's timeline with the engine's timers.
// Not done: the hosts (Geoff Keighley, J.J. Abrams and FN-143 were VIP players on the Root, replicated through the mesh;
// BP_Galileo_Script's VIPList stays empty), and the trailer, which each client streams itself (FortStreamMediaSource).
class FCoreGalileoMeshRoot
{
public:
    // From AFortGameModeZone::FinishWorldInitialization, before the server takes its usual "leaf" node: a world after a
    // Galileo match on the same process starts Unknown again, so its calendar POIs (Inner only) select as usual.
    static void ResetMeshNode(AFortGameModeAthena* GameMode);
    // From AFortGameModeAthena::HandleCurrentPlaylistLoaded: on a playlist tagged Athena.Playlist.Galileo, the server
    // becomes the show's Edge and starts watching GALCD and GAL. Nothing on builds without BP_GalileoLoader.
    static void SetUp(AFortGameModeAthena* GameMode, const FGameplayTagContainer& PlaylistContextTags);
    // At boot (AFortGameModeAthena::HookVTables): the calendar watchers' handler on the game mode.
    static void AddNatives();

private:
    // One of the operator's steps, Offset seconds from GAL's start.
    struct FShowStep
    {
        double Offset = 0.0;
        // The phase RootSetPhase moves to (and the start time it sets), or -1 for a step inside a phase.
        int32_t Phase = -1;
        const wchar_t* Function = nullptr;
    };

    static TArray<FShowStep> Steps;

    static void HandleCalendarEvent(const FString& EventName, double TimeSinceBegin, double TimeUntilEnd);
    static void BuildShowSteps(UObject* Script);
    // Applies what the show has reached ElapsedSeconds after GAL's start and sets the timer for the next step.
    static void AdvanceShow(double ElapsedSeconds);
    static void ApplyStep(UObject* Script, const FShowStep& Step, double SecondsSinceStep);
    static UObject* FindScript();

    DECLARE_FUNCTION(execHandleCalendarEvent);
    DECLARE_FUNCTION(execHandleScriptingShown);
};
