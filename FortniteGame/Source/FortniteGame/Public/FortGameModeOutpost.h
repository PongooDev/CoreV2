#pragma once

#include "FortGameModeZone.h"
#include "UObject/Stack.h"

class UFunction;

class AFortGameModeOutpost : public AFortGameModeZone
{
    DefineUnrealClass(AFortGameModeOutpost, FortniteGame)
    DefineUFunction(DoesOutpostStatusAllowMissionStart)

public:
    // The owner's Leave with Party (AFortPlayerControllerOutpost::ServerLeaveOutpostAsParty): everyone goes back to the
    // main menu and stays in the party.
    void OnLeaveOutpostAsParty();

    // Keeps the Storm Shield's structure limit at the one the backend has for it (the admin panel's, Core-Backend #115)
    // while the zone runs: set when the backend answers (asked again every 30 s) and after the game's own store of it at
    // the match's start.
    void KeepStructureLimit();

    // Core's: the limit again once the game has stored its own (ApplyStructureLimit, right after this game mode's
    // OnHandleMatchHasStarted), on the next tick. That broadcast calls it through Core's native of the same name, once.
    void KeepStructureLimitAtMatchStart();

    // Adds KeepStructureLimitAtMatchStart's native to the class at boot, for OnHandleMatchHasStarted to call.
    static void HookNatives();

    // Epic's: Super::Tick, then the game state's bOutpostStatusAllowsMissionStart from DoesOutpostStatusAllowMissionStart.
    void Tick(float DeltaSeconds);
    bool DoesOutpostStatusAllowMissionStart();
    bool BuildingActorRecordUpdatesEnabled();
    bool IsLargeScaleDisassemblyForcedSaveUpcoming();

    // Puts Tick's stripped store back (CoreV2 #1048), where the game state has the flag (10.x on).
    static void HookVTables();

private:
    static void TickHK(AFortGameModeOutpost* This, float DeltaSeconds);
    static inline void (*TickOG)(AFortGameModeOutpost* This, float DeltaSeconds) = nullptr;
    static inline int32_t BuildingActorRecordUpdatesEnabledIndex = -1;
    static inline int32_t IsLargeScaleDisassemblyForcedSaveUpcomingIndex = -1;

    DECLARE_FUNCTION(execKeepStructureLimitAtMatchStart);
    static inline UFunction* KeepStructureLimitAtMatchStartFunction = nullptr;
};
