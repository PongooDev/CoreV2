#pragma once

#include "Building/BuildingSMActor.h"
#include "Math/Box.h"
#include "Math/Transform.h"
#include "ObjectLayout.h"
#include "Reflection.h"
#include "UObject/AssetPtr.h"
#include "UObject/Stack.h"

class ULevelStreaming;

// 6.00's EDynamicFoundationType: a Static plot stays where it was placed; a Dynamic_StartEnabled one (the floating
// island's, Athena_POI_Foundations' LF_Athena_StreamingTest13) is moved by its DynamicFoundationTransform. 6.20 adds
// Dynamic_StartDisabled: the plot streams its level only once SetDynamicFoundationEnabled(true) (6.20's and 6.21's Loot
// Lake: LF_Lake1, LF_Lake2 and LF_FloatingIsland). Core compares only Static, which stays 0; 8.20 renumbers the rest
// (StartEnabled_Stationary 1, StartEnabled_Dynamic 2, StartDisabled 3).
enum class EDynamicFoundationType : uint8_t
{
    Static = 0,
    Dynamic_StartEnabled = 1,
    Dynamic_StartDisabled = 2,
};

// 8.20's (CL-5625478) dynamic plot state, which replaces bFoundationEnabled: Unknown until it is first set.
class EDynamicFoundationEnabledState
{
    DefineUnrealEnum(EDynamicFoundationEnabledState, FortniteGame)
    DefineUEnumValue(Enabled)
    DefineUEnumValue(Disabled)
};

// 9.30's (CL-7095426) replicated dynamic plot state: DynamicFoundationTransform's translation and rotation and
// FoundationEnabledState, which are no longer replicated themselves.
struct FDynamicBuildingFoundationRepData
{
    DefineUnrealStruct(FDynamicBuildingFoundationRepData, FortniteGame)

public:
    DefineUProperty(FVector, Translation)
    DefineUProperty(uint8_t, EnabledState)

    void SetRotation(const FQuat& NewRotation);

private:
    // Rotation: an FQuat until 13.20 (CL-13777676) makes it an FRotator (0x30 -> 0x1C bytes, Rotation first).
    static inline Reflection::FMemberInfo Member_Rotation{ &StaticReflectionOwner, TEXT("Rotation"), sizeof(FQuat), Reflection::EMemberKind::Value };
    static inline Reflection::FMemberInfo Member_RotationRotator{ &StaticReflectionOwner, TEXT("Rotation"), sizeof(FRotator), Reflection::EMemberKind::Value };
};

// A building's or a POI's plot: its static mesh is the plot, and the level it streams in (a building or POI sublevel,
// /Temp/Game/... once loaded) sits on it.
class ABuildingFoundation : public ABuildingSMActor
{
    DefineUnrealClass(ABuildingFoundation, FortniteGame)
    DefineUFunction(OnRep_DynamicFoundationTransform)
    DefineUFunction(SetDynamicFoundationTransform)
    DefineUFunction(SetDynamicFoundationEnabled)
    DefineUFunction(OnRep_FoundationEnabled)
    DefineUFunction(OnRep_FoundationEnabledState)
    DefineUFunction(OnRep_DynamicFoundationRepData)
    DefineUFunction(OnLevelStreamedIn)

public:
    // The streamed level's package (/Temp/Game/Athena/Maps/POI/Athena_POI_City_001_43); None until it streams.
    DefineUProperty(FName, LevelToStream)
    // The levels the plot picks from, set even while the plot is off.
    DefineUProperty(TArray<FSoftObjectPtr>, AdditionalWorlds)
    static bool HasAdditionalWorlds() { return Member_AdditionalWorlds.IsAvailable(); }
    // The plot's box in the foundation's space. Present on every build; it is the only bounds Core reads. (The
    // editor-built FoundationBasedBoundingBox it sat beside until 3.0 became the transient
    // StreamingData.BoundingBox (FBuildingFoundationStreamingData) in 3.1, so Core declares neither.)
    DefineUProperty(FBox, StreamingBoundingBox)
    // The world manager's conditional foundation quota picks which of these stream; the plot's own PostUpdate skips them.
    DefineBitfieldUProperty(bConditionalFoundation)
    static ptrdiff_t ConditionalFoundationOffset() { return Member_bConditionalFoundation.GetOffsetChecked(); }
    static uint8_t ConditionalFoundationMask() { return Member_bConditionalFoundation.GetFieldMask(); }
    // From 9.41 at the latest (replicated, OnRep_ServerStreamedInLevel): the server has the plot's level. OnLevelStreamedIn
    // sets it and nothing in the build clears it. Absent on older builds: check Member_bServerStreamedInLevel.IsAvailable().
    DefineBitfieldUProperty(bServerStreamedInLevel)
    // From 6.00 (EDynamicFoundationType).
    DefineUProperty(uint8_t, DynamicFoundationType)
    // From 6.00: where a dynamic plot is (replicated; its OnRep moves the plot and its level on each client).
    DefineUProperty(FTransform, DynamicFoundationTransform)
    // From 6.20: whether a dynamic plot is on (replicated; OnRep_FoundationEnabled streams its level in or out on each
    // client). A Dynamic_StartDisabled plot is off until SetDynamicFoundationEnabled(true).
    DefineBitfieldUProperty(bFoundationEnabled)
    // 8.20: the same as an EDynamicFoundationEnabledState, with OnRep_FoundationEnabledState (no parameter).
    DefineUProperty(EDynamicFoundationEnabledState, FoundationEnabledState)
    // 9.30: what replicates the transform and the state, with OnRep_DynamicFoundationRepData (0x1B6EED0 -> 0x12B16E0),
    // which takes the place of both OnReps.
    DefineUStructProperty(FDynamicBuildingFoundationRepData, DynamicFoundationRepData)
    static bool HasDynamicFoundationRepData() { return Member_DynamicFoundationRepData.IsAvailable() && FindStaticFunction_OnRep_DynamicFoundationRepData(); }
    static bool HasFoundationEnabledState()
    {
        return Member_FoundationEnabledState.IsAvailable() && (FindStaticFunction_OnRep_FoundationEnabledState() || HasDynamicFoundationRepData())
            && EDynamicFoundationEnabledState::StaticEnum();
    }
    static bool HasFoundationEnabled()
    {
        return (Member_bFoundationEnabled.IsAvailable() && FindStaticFunction_OnRep_FoundationEnabled()) || HasFoundationEnabledState();
    }
    // The level streaming object for the plot's level, once StreamInMyBuilding has made it. 1.7.2 and 1.8 don't have it.
    DefineUProperty(ULevelStreaming*, LevelStreamInfo)
    static bool HasLevelStreamInfo() { return Member_LevelStreamInfo.IsAvailable(); }
    // Unreflected (21.40's names; Finder::ResolveBuildingFoundationLive): the transform has been set, and the plot's
    // PostUpdate has run.
    DefineNativeBitfield(bTransformSet, ABuildingFoundation_bTransformSet, Natives::ABuildingFoundation_bTransformSetMask)
    DefineNativeBitfield(bPostUpdateCalled, ABuildingFoundation_bPostUpdateCalled, Natives::ABuildingFoundation_bPostUpdateCalledMask)

    // From 6.00: moves a dynamic plot, and on the server streams its level in once it has a place. The floating island's
    // level Blueprint (Athena_POI_Foundations' SetLevelPosition, bound to BP_IslandScripting's IslandPositionUpdate)
    // calls it with the island's position each time the calendar moves the island. The client builds strip its body.
    void SetDynamicFoundationTransform(const FTransform& NewTransform);
    // The build's own OnRep (6.00 0xD0D660): sets the plot's root to DynamicFoundationTransform and moves the streamed
    // level's actors with it.
    void OnRep_DynamicFoundationTransform();
    // From 6.20: turns a dynamic plot on or off. 6.20's and 6.21's Athena_POI_Foundations level Blueprint calls it from
    // BP_IslandScripting's onPOISetup and onPOISwap: Loot Lake's plots by the calendar's POI0 and POI1. The client
    // builds strip its body (BuildingFoundation.cpp).
    void SetDynamicFoundationEnabled(bool bEnabled);
    // The build's own OnRep (6.21 0xD645E0): with the plot begun play and the state changed, streams its level in (shows
    // it and its LOD actors) or out.
    void OnRep_FoundationEnabled(bool bOldEnabled);
    // 8.20's (0xF88DE0, through its exec's jmp): on a dynamic plot that has begun play, shows its level and LOD actors for
    // Enabled or streams them out.
    void OnRep_FoundationEnabledState();
    // 9.30's: on a dynamic plot, moves it to DynamicFoundationTransform when the replicated translation is set, then shows
    // its level and LOD actors for Enabled or streams them out.
    void OnRep_DynamicFoundationRepData();
    // Picks the plot's level (the world manager's saved one, else its own pick) and streams it in (6.00 0xD142E0).
    bool SelectAndSetupMyBuildingLevel(FFortBuildingRandomList* RandomList);

    DECLARE_FUNCTION(execSetDynamicFoundationTransform);
    DECLARE_FUNCTION(execSetDynamicFoundationEnabled);

    // Core's: the level of a plot turned on in the match is shown (its ULevelStreaming's OnLevelShown, bound in
    // SetDynamicFoundationEnabled).
    void OnDynamicLevelShown();
    DECLARE_FUNCTION(execOnDynamicLevelShown);

    // From 6.00: SetDynamicFoundationTransform's native, and from 6.20 SetDynamicFoundationEnabled's, where the build's
    // is the empty stub. Nothing on older builds.
    static void HookNatives();

    // The HLOD stand-ins of the plots in this plot's level.
    DefineUProperty(TArray<class AFortHLODSMActor*>, ChildSpawnedLODActors)
    // Client only: OnLevelStreamedIn's missing null check.
    static void HookClientNatives();
    DECLARE_FUNCTION(execOnLevelStreamedIn);
};
