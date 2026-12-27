#pragma once

#include "GameFramework/Actor.h"

class AFortSafeZoneIndicatorFuture;

// Battle Royale's storm circle (from 1.7.2): the game mode moves it phase by phase, shrinking Radius from LastRadius to
// NextRadius between SafeZoneStartShrinkTime and SafeZoneFinishShrinkTime.
class AFortSafeZoneIndicator : public AActor
{
    DefineUnrealClass(AFortSafeZoneIndicator, FortniteGame)
    DefineUFunction(GetSafeZoneCenter)

public:
    DefineUProperty(float, Radius)
    // From 1.11: the circle's mesh, at its centre.
    DefineUProperty(USceneComponent*, SafeZoneMesh)
    static bool HasSafeZoneMesh() { return Member_SafeZoneMesh.IsAvailable(); }
    DefineUProperty(float, LastRadius)
    static bool HasLastRadius() { return Member_LastRadius.IsAvailable(); }
    DefineUProperty(float, NextRadius)
    // Where the circle was as it started to move to the next.
    DefineUProperty(FVector, LastCenter)
    static bool HasLastCenter() { return Member_LastCenter.IsAvailable(); }
    // The next circle's centre (an FVector_NetQuantize100, an FVector).
    DefineUProperty(FVector, NextCenter)
    static bool HasNextCenter() { return Member_NextCenter.IsAvailable(); }
    // When the circle starts and finishes shrinking to NextRadius (the server's world time, replicated).
    DefineUProperty(float, SafeZoneStartShrinkTime)
    DefineUProperty(float, SafeZoneFinishShrinkTime)
    static bool HasShrinkTimes() { return Member_SafeZoneStartShrinkTime.IsAvailable() && Member_SafeZoneFinishShrinkTime.IsAvailable(); }
    // From 13.20 (CL-13777676), replicated: SafeZoneFinishShrinkTime less the server's time when the storm's timer was
    // paused, -1 while it runs. GetSafeZoneStartShrinkTime (0x1EBD030) and GetSafeZoneFinishShrinkTime work the times out
    // from it while paused.
    DefineUProperty(float, TimeRemainingWhenPhasePaused)
    // 13.20's setters of the times, all three stripped (13.00 wrote the times inline at each place). The next shrink starts
    // ServerTimeOffset seconds from now and takes as long as it did.
    void OffsetShrinkTimesFromServerTime(float ServerTimeOffset);
    // The shrink takes ShrinkDuration seconds from its start.
    void SetShrinkDuration(float ShrinkDuration);
    // The game state's SafeZonePauseTime was set (bPaused) or cleared.
    void OnSafeZoneTimerPauseChanged(bool bPaused);
    // The circle after the next. Replicated to everyone up to 14.30; on 14.40 (CL-14550713) only FutureReplicator's copies are,
    // to AFortSafeZoneIndicatorFuture's WhitelistedPlayers. The build's BeginPlay (0x21665D0) spawns it, EndPlay destroys it.
    DefineUProperty(FVector, NextNextCenter)
    DefineUProperty(float, NextNextRadius)
    DefineUProperty(AFortSafeZoneIndicatorFuture*, FutureReplicator)
    static bool HasFutureReplicator() { return Member_FutureReplicator.IsAvailable() && Member_NextNextCenter.IsAvailable() && Member_NextNextRadius.IsAvailable(); }
    static ptrdiff_t FutureReplicatorOffset() { return Member_FutureReplicator.IsAvailable() ? Member_FutureReplicator.GetOffsetChecked() : -1; }
    // The game mode set NextNextCenter and NextNextRadius for a new phase (stripped).
    void RequestFutureReplication();
    static void HookCallSites();
    // 12.61 (CL-13498980): whether the storm is water. SafeZoneIndicator_C's replicated OceanActive, which its server side
    // sets to 1 when the calendar's FSGA01 is on (not in a special event or Creative). False where the Blueprint has none.
    bool IsOceanActive() const;
    // From 3.2, replicated: the circle only shows itself, on a playlist whose storm comes with the warmup or the bus
    // (ESafeZoneStartUp). The game mode's safe zone update sets it in those phases and clears it in the safe zones
    // phase (6.00 0xC3DDD0), and the indicator's Tick moves nothing while it is set (0xC9E450).
    DefineUProperty(bool, bPausedForPreview)
    static bool HasPausedForPreview() { return Member_bPausedForPreview.IsAvailable(); }
    // The storm circle's centre now (it moves while the circle shrinks); Radius is its radius now.
    FVector GetSafeZoneCenter() const;
};
