#pragma once

#include "Building/BuildingActor.h"
#include "GameplayEffect.h"
#include "Reflection.h"

class AFortAthenaMutator_Fill;

// One entry holds every step: a curve has a key per step (Height's key at level StepIndex, reached in MoveTime's seconds).
struct FFillFloorPositionData
{
    DefineUnrealStruct(FFillFloorPositionData, FortniteGame)
    DefineUStructProperty(FScalableFloat, MoveTime)
    DefineUStructProperty(FScalableFloat, Height)
    static bool IsAvailable() { return Member_MoveTime.IsAvailable() && Member_Height.IsAvailable(); }
};

// The rising floor of the Fill mutator (from 8.40; LavaFloor_C, Food Fight: Deep Fried's LavaFloor_Child_C), an
// ABuildingFillFloor in 21.40 (Core declares no ABuildingGameplayActor, so this derives from its ABuildingActor). Its
// natives are all in 8.40 (CL-6005771): the Fill mutator's OnGamePhaseChanged starts it (0xEAB080), each step moves it
// to its FloorPositionData's Height over MoveTime (UpdateToNextStep 0xEB2B80, MoveTo 0xEAB2A0), and its tick (0xEACB50)
// stops it once it is over CapHeight. Nothing in the build sets CapHeight but the Fill mutator's OnPlaylistLoaded
// (0xFE9F00) from its LavaCapHeight as it spawns the floor: the Barrier mutator's stripped server code set it.
class AAthenaFillFloor : public ABuildingActor
{
    DefineUnrealClass(AAthenaFillFloor, FortniteGame)

public:
    DefineUProperty(float, FloorZ)
    DefineUStructProperty(FFillFloorPositionData, FloorPositionData)
    DefineUProperty(int32_t, StepIndex)
    DefineUStructProperty(FScalableFloat, ZKillOffset)
    DefineUProperty(float, InitialDelay)
    DefineBitfieldUProperty(bIsMoving)
    // Reflected from 11.21 or somewhat before; FindNumStepsToUse has it on the builds before (8.51 +0x738, 10.40 +0x7B8).
    DefineUProperty(int32_t, NumStepsToUse)
    // Null where the build neither reflects it nor has it found (Finder::ResolveFillFloorNumStepsToUseLive).
    int32_t* FindNumStepsToUse();

    // A floor whose data is a plain height gets the one step it describes (Core's name). The build's BeginPlay (11.31
    // 0x1731650, 15.20 0x2379500, 21.40 the same) sets NumStepsToUse from the keys of Height's curve and leaves 0
    // without one, and UpdateToNextStep (11.31 0x174FC80, 15.20 0x2397A80) then ends before the first step: "Out of
    // Steps! Done moving!". 15.20's LavaFloor_C (the Fill playlists, Team Rumble: Lava) and its child LavaFloor_Child_C
    // (Food Fight: Deep Fried) are such floors, 18000 in 1020 s; only Melt's have Fill.Height's curve. A client follows
    // the replicated FloorZ (OnRep_FloorZ), which needs no steps.
    void SetStepOfPlainHeight();

    // Core's name. The Fill mutator's OnPlaylistLoaded (15.20 0x22946A0) spawns every floor at X and Y 0 in its own size,
    // and LavaFloor_C's mesh (SM_LavaGround, its collision -92400, -148078 to 149070, 97860) is Chapter 1's island: on Apollo
    // it ends well inside the coasts to -X and +Y. Epic's floor for Apollo came with 15.20 (LavaFloor_Apollo_C, Melt's
    // parent), the same mesh moved and scaled under a root of its own; the older modes still name LavaFloor_C there. So
    // LavaFloor_C and its children get that place and size on an Apollo map, the tick after they spawn: a client gets both
    // with the floor's first bunch, once it has loaded the map, and never again (the floor doesn't replicate its movement).
    // Its own movement keeps X and Y (MoveTo 0x2392D80, OnRep_FloorZ 0x238B520).
    void PlaceOnApollo();

    // Core's name. The floor's tick (15.20 0x2396A40) calls FellOutOfWorld on every player pawn more than ZKillOffset below
    // it, before it moves too. That spares Chapter 1's starter island; Apollo's lies lower (its warmup starts at Z -3352 on
    // 15.20, the floor waits at the Fill mutator's SpawnHeight, -2000), so most of the match's bots died as they spawned
    // there (11.00: 29 of 39, 15.20: 21 of 32). Held, no pawn is that far below it; released, the offset is Fill's again,
    // which the mutator's OnPlaylistLoaded (15.20 0x22946A0) gave the floor.
    void HoldKillHeight(const AFortAthenaMutator_Fill* Fill, bool bHold);

    // Core's name, for the cheats: the build's StartMovement without its InitialDelay (at 0 or less it calls
    // UpdateToNextStep itself). StartMovement never clears the timer a call before it set (a local handle, 15.20 0x2392B20),
    // and one that fires on a floor on its last step ends bIsMoving, after which the tick (0x2393B70) leaves FloorZ as it
    // is: so the floor's timers are cleared first. InitialDelay stays 0, so the aircraft's own start sends a floor on its
    // way on from where it is instead of having it wait there. Only a floor before its first step is started. Fill: the
    // floor's mutator, whose OnGamePhaseChanged starts it where StartMovement isn't a UFunction yet (8.51). Returns what
    // the floor does now, for the reply.
    FString StartMovementNow(AFortAthenaMutator_Fill* Fill);

    // The build's CapHeight setter (8.40 0xEA91B0; Core's name, 21.40's PDB names only the member, ABuildingFillFloor::
    // CapHeight): the height the floor stops at (the unreflected CapHeight, right after FloorZ). With bUpdateMovement a moving floor is sent to it, a waiting one's next step ends there.
    // False where the build's function isn't found (Finder::ResolveFillFloorSetCapHeightLive).
    bool SetCapHeight(float NewCapHeight, bool bUpdateMovement);
    // Whether the build's SetCapHeight is found; resolved once (the server's boot asks, so its finder line is logged).
    static bool HasSetCapHeight();
};
