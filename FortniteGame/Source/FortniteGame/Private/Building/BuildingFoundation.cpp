#include "pch.h"
#include "Building/BuildingFoundation.h"
#include "Athena/FortPoiVolume.h"
#include "Finder.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Natives.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogFortBuilding, Log, All);

// Core's native for OnDynamicLevelShown, null on builds that don't need it.
static UFunction* LevelShownHandler = nullptr;

void ABuildingFoundation::SetDynamicFoundationTransform(const FTransform& NewTransform)
{
#if WITH_SERVER_CODE
    // The client builds keep the UFunction and strip its body (6.00's exec, CL-4395664 0x13CD9D0, steps the transform and
    // calls an empty stub). What is left around it shows what it did:
    // - The transform is replicated with an OnRep (OnRep_DynamicFoundationTransform, 0xD0D660), which moves the plot's
    //   root and the streamed level's actors to it on each client. The server runs no OnRep of its own, so it calls it
    //   here: the plot and its level stand where the clients see them.
    // - The plot's PostUpdate (0xD11960), run when the world manager updates the world's building actors, streams a
    //   Static plot's level in at once and a dynamic one's only once bTransformSet is set, which nothing in the build
    //   sets: this did. So a dynamic plot's level streams in where it is first placed.
    // - That needs a stream-in here too when PostUpdate has been and gone (bPostUpdateCalled): the floating island's
    //   level Blueprint calls this from the island's calendar events, after the world is up.
    // Without that, the floating island's plot (Athena_POI_Foundations' LF_Athena_StreamingTest13, Dynamic_StartEnabled,
    // the Lake Island: Athena_POI_LakeIsland_002) never streamed in on the server, while each client streams it in itself
    // as it comes near (the plot's start-up, 0xCF1670, registers it with the client's own streaming). The client then says
    // the island's /Temp/ level is visible (APlayerController::ServerUpdateLevelVisibility), the server has no such
    // package, and "ServerUpdateLevelVisibility() ignored non-existant package" closes its connection: near the island,
    // players were kicked (#401).
    if (Role != ROLE_Authority || Natives::ABuildingFoundation_bTransformSet < 0)
    {
        return;
    }

    FlushNetDormancy();
    DynamicFoundationTransform = NewTransform;
    bTransformSet = true;
    OnRep_DynamicFoundationTransform();

    const bool bStreamIn = bPostUpdateCalled && !bConditionalFoundation && !LevelStreamInfo;
    if (bStreamIn)
    {
        SelectAndSetupMyBuildingLevel(nullptr);
    }
    const FVector Location = NewTransform.GetLocation();
    UE_LOG(LogFortBuilding, Log, TEXT("SetDynamicFoundationTransform: %s is at (%.0f, %.0f, %.0f)%s"), *GetName(), Location.X, Location.Y, Location.Z,
        bStreamIn ? (LevelStreamInfo ? TEXT(", its level streaming in") : TEXT(", its level not streamed (no level picked)")) : TEXT(""));
#endif
}

void FDynamicBuildingFoundationRepData::SetRotation(const FQuat& NewRotation)
{
    if (Member_RotationRotator.IsAvailable())
    {
        Reflection::AccessMember<FRotator>(this, Member_RotationRotator) = NewRotation.Rotator();
        return;
    }
    Reflection::AccessMember<FQuat>(this, Member_Rotation) = NewRotation;
}

void ABuildingFoundation::OnRep_DynamicFoundationTransform()
{
    // 9.30 replicates the transform in DynamicFoundationRepData, whose OnRep moves the plot.
    if (HasDynamicFoundationRepData())
    {
        FDynamicBuildingFoundationRepData& RepData = DynamicFoundationRepData;
        const FTransform& Transform = DynamicFoundationTransform;
        RepData.Translation = Transform.Translation;
        RepData.SetRotation(Transform.Rotation);
        OnRep_DynamicFoundationRepData();
        return;
    }
    Reflection::FParams Params(StaticFunction_OnRep_DynamicFoundationTransform());
    Params.Call(this);
}

void ABuildingFoundation::OnRep_DynamicFoundationRepData()
{
    // On an enabled plot with bServerStreamedInLevel set, the OnRep also registers the plot with the client's own streaming by
    // distance (13.00: 0x1FEA540 -> 0x1FE4B40 tests 0xB88 & 2 -> 0x2160990; the same test on 9.41, 11.31, 12.00, 12.21, 12.50,
    // 12.61 and 13.20). A server must not: its plots stay whoever is near. The first placement comes before the level is in,
    // so the flag is still clear; a second one in the same world registered the plot. 13.00's Apollo_WaterSetup_Foundations
    // places its 47 plots again whenever the calendar is fetched again, and from the match's start Fortilla, the Yacht, Sunny
    // Shores, Pleasant Park's floating half and the oil rigs left the server (108 levels with floor loot) and never came back.
    // So the OnRep runs here with the flag clear, and it is put back before anything replicates.
    const bool bKeepsStreaming = Role == ROLE_Authority && Member_bServerStreamedInLevel.IsAvailable() && bServerStreamedInLevel;
    if (bKeepsStreaming)
    {
        bServerStreamedInLevel = false;
    }
    Reflection::FParams Params(StaticFunction_OnRep_DynamicFoundationRepData());
    Params.Call(this);
    if (bKeepsStreaming)
    {
        bServerStreamedInLevel = true;
    }
}

bool ABuildingFoundation::SelectAndSetupMyBuildingLevel(FFortBuildingRandomList* RandomList)
{
    return Natives::ABuildingFoundation_SelectAndSetupMyBuildingLevel && Natives::ABuildingFoundation_SelectAndSetupMyBuildingLevel(this, RandomList);
}

DEFINE_FUNCTION(ABuildingFoundation::execSetDynamicFoundationTransform)
{
    // 6.00's exec takes the transform by reference (P_GET_STRUCT_REF); the native only reads it.
    P_GET_STRUCT(FTransform, Z_Param_NewTransform);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingFoundation*>(Context)->SetDynamicFoundationTransform(Z_Param_NewTransform);
    P_NATIVE_END;
}

// Whether the plot's PostUpdate streams its level in whatever its enabled state: every dynamic type but the one that starts
// disabled (6.20's Dynamic_StartDisabled, 8.20's StartDisabled), which PostUpdate streams only once it is on. Unknown names:
// false, so nothing is changed.
static bool PostUpdateStreamsWhileDisabled(uint8_t DynamicFoundationType)
{
    static Reflection::FEnumInfo DynamicFoundationTypeEnum(TEXT("FortniteGame"), TEXT("EDynamicFoundationType"));
    uint8_t StartDisabled = DynamicFoundationTypeEnum.FindValue(TEXT("StartDisabled"));
    if (StartDisabled == Reflection::InvalidEnumValue)
    {
        StartDisabled = DynamicFoundationTypeEnum.FindValue(TEXT("Dynamic_StartDisabled"));
    }
    return StartDisabled != Reflection::InvalidEnumValue && DynamicFoundationType != StartDisabled;
}

void ABuildingFoundation::SetDynamicFoundationEnabled(bool bEnabled)
{
#if WITH_SERVER_CODE
    // 6.20 (CL-4497486) adds it and the client builds strip its body: 6.21's exec (0x1458650, code shared with
    // USkeletalMeshComponent::execSetUpdateAnimationInEditor) steps the bool and calls the shared empty function. Loot Lake
    // hangs on it: Athena_POI_Foundations' level Blueprint turns its three Dynamic_StartDisabled plots on and off from
    // BP_IslandScripting (SetupPOI on onPOISetup, the first POI calendar event of a match; SwapPOI on onPOISwap, the
    // Butterfly's end): POI0 LF_Lake1 (Athena_POI_Lake_002) and LF_FloatingIsland (Athena_POI_LakeIsland_003), POI1 and
    // the swap LF_Lake2 (Athena_POI_Lake_003), the swap the first two off. Stripped, none ever streamed: Loot Lake was a dry
    // crater before and after the Butterfly (CoreV2 #430).
    // What is left around it shows what it did (🟡 the body is inferred from it, as SetDynamicFoundationTransform's is):
    // - bFoundationEnabled is replicated with an OnRep (OnRep_FoundationEnabled(bOldEnabled), 0xD645E0) that, on a
    //   dynamic plot that has begun play and whose state changed, shows the plot's level and LOD actors (0xD7D050) or
    //   streams them out (0xD65660, then the world manager). The server runs no OnRep of its own, so it calls it here.
    // - The plot's PostUpdate (6.20 0xD66F80) streams a Dynamic_StartDisabled plot's level only while bFoundationEnabled
    //   is set, and the island scripting turns it on after that (its calendar events come after the world is up), so the
    //   stream-in happens here too when PostUpdate has been and gone: as SetDynamicFoundationTransform does, without
    //   which a client near the plot streams a level the server doesn't have and is kicked (#401).
    // - 8.20 (CL-5625478) replaces the bool with FoundationEnabledState (Unknown, Enabled, Disabled) and its OnRep
    //   (0xF88DE0) takes no old value; its PostUpdate (0xF91CC0) streams a StartDisabled plot only while it is Enabled.
    if (Role != ROLE_Authority || !HasFoundationEnabled() || DynamicFoundationType == static_cast<uint8_t>(EDynamicFoundationType::Static))
    {
        return;
    }
    if (HasFoundationEnabledState())
    {
        const EDynamicFoundationEnabledState NewState = bEnabled ? EDynamicFoundationEnabledState::GetEnabled() : EDynamicFoundationEnabledState::GetDisabled();
        if (FoundationEnabledState == NewState)
        {
            return;
        }
        FlushNetDormancy();
        FoundationEnabledState = NewState;
        OnRep_FoundationEnabledState();
    }
    else
    {
        const bool bOldEnabled = bFoundationEnabled;
        if (bOldEnabled == bEnabled)
        {
            return;
        }
        FlushNetDormancy();
        bFoundationEnabled = bEnabled;
        OnRep_FoundationEnabled(bOldEnabled);
    }

    const bool bStreamIn = bEnabled && Natives::ABuildingFoundation_bPostUpdateCalled >= 0 && bPostUpdateCalled && !bConditionalFoundation && !LevelStreamInfo;
    if (bStreamIn)
    {
        SelectAndSetupMyBuildingLevel(nullptr);
    }
    if (ULevelStreaming* const PlotStreaming = LevelShownHandler ? static_cast<ULevelStreaming*>(LevelStreamInfo) : nullptr)
    {
        if (bEnabled)
        {
            PlotStreaming->OnLevelShown.AddUniqueDynamic(this, LevelShownHandler->GetFName());
            // On again before its level has left the world: nothing is shown a second time.
            ULevel* const Level = PlotStreaming->LoadedLevel;
            if (Level && ULevel::HasIsVisible() && Level->bIsVisible)
            {
                AFortPoiVolume::HandleLevelShown(Level);
            }
        }
        else
        {
            AFortPoiVolume::HandleLevelHidden(PlotStreaming->LoadedLevel);
        }
    }
    // Turned off before its PostUpdate, a plot that doesn't start disabled must not stream its level then. 12.30's PostUpdate
    // (slot 0x104, 0x1B191D0) streams a StartEnabled_Stationary plot (and a StartEnabled_Dynamic one once bTransformSet is set)
    // whatever its FoundationEnabledState; only StartDisabled waits for Enabled. Epic's servers ran one match each, so the
    // calendar's swap (BP_CalendarDynamicPOISelect) came once the world was up, after PostUpdate. Core's server loads the map
    // again after a match with the calendar already cached, and the swap comes at BeginPlay, ~20 s before the world manager
    // PostUpdates the plots: the Yacht (LF_Athena_POI_15x31_2) was turned off, then streamed Apollo_POI_Yacht_001 and its
    // Apollo_POI_Yacht_Security anyway, on the server only (clients follow the replicated state), under Deadpool's yacht
    // (LF_Athena_POI_15x35, Apollo_POI_Yacht_002). Players stood on collision the server had and they didn't (corrected 31 u
    // up, floating in the vault) and the server's sentries, cameras and disguise booths were the other yacht's (CoreV2 #1116).
    // So the plot is marked as PostUpdated without a level, as PostUpdate leaves a plot it doesn't stream: its only other
    // work is the Super call, the stripped ABuildingSMActor::PostUpdate (12.30 0x1B56C50, 12.21 0x1B08810, 11.00 0x15039D0,
    // 9.41 0x1313240: a verbose log) that Core restores, which only picks a destruction loot mesh set no plot has. Turned on
    // again, bStreamIn above streams it.
    // Only where PostUpdate returns once the bit is set (9.30 0x12B3920 on; 9.30's TOB01 select turns the Pressure Plant
    // crater, LF_Athena_POI_15x23, StartEnabled_Stationary, off the same way). 6.21's (0xD733D0) and 9.00's (0x1182100) don't test it:
    // they stream the plot anyway and set the bit after, so a mark there keeps nothing out, and a plot turned on again
    // before PostUpdate would be streamed twice (bStreamIn, then SelectAndSetupMyBuildingLevel, which doesn't check
    // LevelStreamInfo: 6.21 0xD75EA0).
    const bool bKeptOut = !bEnabled && Natives::ABuildingFoundation_bPostUpdateReturnsIfCalled && Natives::ABuildingFoundation_bPostUpdateCalled >= 0
        && !bPostUpdateCalled && !bConditionalFoundation && !LevelStreamInfo && PostUpdateStreamsWhileDisabled(DynamicFoundationType);
    if (bKeptOut)
    {
        bPostUpdateCalled = true;
    }
    // The server's own level follows too. OnRep_FoundationEnabled(true) only shows the plot's LOD actors and registers the
    // plot with each client's streaming, and its false branch (0xD65660, then the world's foundation streaming) only
    // hides them and unregisters it: a client streams the level out itself, the server kept it. Checked on 6.21 with
    // the island scripting's swap played by hand: LF_Lake1's Athena_POI_Lake_002 and LF_FloatingIsland's
    // Athena_POI_LakeIsland_003 were still loaded on the server 20 s after they were turned off, and with them the
    // island's land and the vortex's funnel (BGA_DudeBro_Area_Effect, placed in LakeIsland_003): after the Butterfly
    // players still bumped into the island and were lifted where the vortex had been (CoreV2 #439). So the plot's level
    // streaming (ULevelStreaming::SetShouldBeLoaded and SetShouldBeVisible, the engine's) follows the plot: out when it
    // is turned off, back in when a plot that had it is turned on again.
    ULevelStreaming* const Streaming = LevelStreamInfo;
    const bool bStreamFollows = Streaming && !bStreamIn && (!bEnabled || (Natives::ABuildingFoundation_bPostUpdateCalled >= 0 && bPostUpdateCalled));
    if (bStreamFollows)
    {
        for (const wchar_t* FunctionName : { L"/Script/Engine.LevelStreaming:SetShouldBeVisible", L"/Script/Engine.LevelStreaming:SetShouldBeLoaded" })
        {
            UFunction* Function = FindObject<UFunction>(nullptr, FunctionName);
            Reflection::FParams Params(Function);
            if (Function && Params.Set(Function->GetName().Equals(L"SetShouldBeVisible") ? L"bInShouldBeVisible" : L"bInShouldBeLoaded", bEnabled))
            {
                Params.Call(reinterpret_cast<UObject*>(Streaming));
            }
        }
        // 12.30 (CL-12624643): the server no longer has the level, so its replicated bServerStreamedInLevel goes too.
        // OnLevelStreamedIn (0x1B15620) set it when the level loaded, and a client's OnRep_ServerStreamedInLevel
        // (0x1B16FA0) adds a dynamic plot with it to its own foundation streaming without looking at the enabled state;
        // only the DynamicFoundationRepData OnRep's handler (0x1B10F30) takes it out again, and only once the plot has
        // begun play on that client. The Yacht (Apollo_POI_Foundations' LF_Athena_POI_15x31_2, StartEnabled_Stationary)
        // streams in at PostUpdate before BP_CalendarDynamicPOISelect turns it off for DPY01 (Deadpool's
        // LF_Athena_POI_15x35): left set, players saw both yachts (CoreV2 #1110). Turned on again, OnLevelStreamedIn
        // sets it again when the level has loaded.
        if (!bEnabled && Member_bServerStreamedInLevel.IsAvailable() && bServerStreamedInLevel)
        {
            bServerStreamedInLevel = false;
        }
        // The level goes now, not over the next frames: the plot swapped in for it can share its space, and while both are
        // loaded the new level's building actors are destroyed as they are added. 12.30's DPY01 swap turns the Yacht
        // (LF_Athena_POI_15x31_2) off and Deadpool's (LF_Athena_POI_15x35, the same spot) on in one call; with the Yacht's
        // Apollo_POI_Yacht_001 still being removed, the server destroyed ~230 of Apollo_POI_Yacht_002's lower-deck actors
        // (the engines, the vault's faction chests, the DJ booth) as it streamed in, and their destruction infos made every
        // client drop its own copies (CoreV2 #1116). The engine's own level streaming flush (UWorld::FlushLevelStreaming,
        // through UGameplayStatics) removes it before that; Epic's body is stripped, so where it did this is a best guess.
        if (!bEnabled)
        {
            UGameplayStatics::FlushLevelStreaming(this);
        }
    }
    UE_LOG(LogFortBuilding, Log, TEXT("SetDynamicFoundationEnabled: %s is %s%s"), *GetName(), bEnabled ? TEXT("on") : TEXT("off"),
        bStreamIn ? (LevelStreamInfo ? TEXT(", its level streaming in") : TEXT(", its level not streamed (no level picked)"))
        : bStreamFollows ? (bEnabled ? TEXT(", its level streaming in again") : TEXT(", its level streaming out"))
        : bKeptOut ? TEXT(", before its PostUpdate: its level isn't streamed") : TEXT(""));
#endif
}

void ABuildingFoundation::OnDynamicLevelShown()
{
    if (ULevelStreaming* const Streaming = LevelStreamInfo)
    {
        AFortPoiVolume::HandleLevelShown(Streaming->LoadedLevel);
    }
}

DEFINE_FUNCTION(ABuildingFoundation::execOnDynamicLevelShown)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingFoundation*>(Context)->OnDynamicLevelShown();
    P_NATIVE_END;
}

void ABuildingFoundation::OnRep_FoundationEnabled(bool bOldEnabled)
{
    Reflection::FParams Params(StaticFunction_OnRep_FoundationEnabled());
    Params.Set(L"bOldEnabled", bOldEnabled);
    Params.Call(this);
}

void ABuildingFoundation::OnRep_FoundationEnabledState()
{
    // 9.30 replicates the state in DynamicFoundationRepData, whose OnRep streams the plot's level.
    if (HasDynamicFoundationRepData())
    {
        FDynamicBuildingFoundationRepData& RepData = DynamicFoundationRepData;
        RepData.EnabledState = static_cast<uint8_t>(FoundationEnabledState);
        OnRep_DynamicFoundationRepData();
        return;
    }
    Reflection::FParams Params(StaticFunction_OnRep_FoundationEnabledState());
    Params.Call(this);
}

DEFINE_FUNCTION(ABuildingFoundation::execSetDynamicFoundationEnabled)
{
    P_GET_UBOOL(Z_Param_bEnabled);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<ABuildingFoundation*>(Context)->SetDynamicFoundationEnabled(Z_Param_bEnabled);
    P_NATIVE_END;
}

static UFunction::FNativeFuncPtr OnLevelStreamedInOG = nullptr;

// 12.21 to 16.10 (15.30 0x23F4AA3) read each ChildSpawnedLODActors entry's ActorFName without a null check, and garbage
// collection nulls the entry of a destroyed stand-in: the client crashes (#1298). 21.40 (0x149535DA0) skips a null entry.
DEFINE_FUNCTION(ABuildingFoundation::execOnLevelStreamedIn)
{
    static_cast<ABuildingFoundation*>(Context)->ChildSpawnedLODActors.RemoveAll([](const AFortHLODSMActor* StandIn) { return !StandIn; });
    OnLevelStreamedInOG(Context, TheStack, RESULT_PARAM);
}

void ABuildingFoundation::HookClientNatives()
{
    UFunction* const Function = FindStaticFunction_OnLevelStreamedIn();
    if (!OnLevelStreamedInOG && Function && Member_ChildSpawnedLODActors.IsAvailable())
    {
        OnLevelStreamedInOG = Function->GetNativeFunc();
        Function->SetNativeFunc(&execOnLevelStreamedIn);
        UE_LOG(LogFortBuilding, Log, TEXT("Hook ABuildingFoundation::OnLevelStreamedIn: native"));
    }
}

void ABuildingFoundation::HookNatives()
{
#if WITH_SERVER_CODE
    // Dynamic foundations are 6.00's (the floating island); older builds have no SetDynamicFoundationTransform. 6.20 adds
    // SetDynamicFoundationEnabled (Loot Lake's plots). Each is restored where the build's exec calls a stub.
    // Once, before the first map's actors begin play (UWorld::ListenHK, LoadMap's Listen): 7.30 (CL-4834550)'s
    // Athena_POI_Foundations level Blueprint calls SetDynamicFoundationTransform from its ReceiveBeginPlay, on
    // LF_Athena_POI_25x36 (Dynamic_StartEnabled, Athena_POI_IceBergBottom: the ice under Polar Peak's castle). Restored
    // only by the boot's game-thread queue, which runs after the map has begun play, that call reached the stub: the
    // plot's transform was never set, its PostUpdate never streamed the level, and players walked under the castle
    // (CoreV2 #519). The later call from the queue does nothing once this has run past its checks.
    static bool bHooked = false;
    if (bHooked)
    {
        return;
    }
    UClass* Class = StaticClass();
    UObject* Default = Class ? Class->GetDefaultObject(false) : nullptr;
    if (!FindStaticFunction_SetDynamicFoundationTransform() || !Default || (!Natives::FFrame_Step && !Finder::ResolveScriptFrame()))
    {
        return;
    }
    bHooked = true;
    const auto IsStripped = [](UFunction* Function)
    {
        uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
        return Finder::ExecHasNoBody(Function) || (NativeCall && Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)));
    };
    UFunction* const Transform = FindStaticFunction_SetDynamicFoundationTransform();
    UFunction* const Enabled = FindStaticFunction_SetDynamicFoundationEnabled();
    const bool bTransformStripped = IsStripped(Transform);
    const bool bEnabledStripped = Enabled && IsStripped(Enabled);
    if (!bTransformStripped)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: ABuildingFoundation::SetDynamicFoundationTransform is native in this build"));
    }
    if (Enabled && !bEnabledStripped)
    {
        UE_LOG(LogFort, Log, TEXT("Finder: ABuildingFoundation::SetDynamicFoundationEnabled is native in this build"));
    }
    if (!bTransformStripped && !bEnabledStripped)
    {
        return;
    }
    if (!Member_DynamicFoundationType.IsAvailable() || !Member_DynamicFoundationTransform.IsAvailable() || !Member_LevelStreamInfo.IsAvailable()
        || !Finder::ResolveBuildingFoundationLive(*reinterpret_cast<void***>(Default), Member_DynamicFoundationType.GetOffsetChecked()))
    {
        UE_LOG(LogFort, Error, TEXT("Hook ABuildingFoundation::SetDynamicFoundationTransform%s: not restored, so a dynamic foundation's level (the floating island's%s) never streams in on the server"),
            bEnabledStripped ? L" and SetDynamicFoundationEnabled" : L"", bEnabledStripped ? L", Loot Lake's" : L"");
        return;
    }
    if (bTransformStripped)
    {
        Transform->SetNativeFunc(&execSetDynamicFoundationTransform);
        UE_LOG(LogFort, Log, TEXT("Hook ABuildingFoundation::SetDynamicFoundationTransform: native"));
    }
    if (bEnabledStripped)
    {
        if (!HasFoundationEnabled())
        {
            UE_LOG(LogFort, Error, TEXT("Hook ABuildingFoundation::SetDynamicFoundationEnabled: not restored (bFoundationEnabled and OnRep_FoundationEnabled, or FoundationEnabledState and its OnRep, not found), so Loot Lake's plots never stream in"));
            return;
        }
        Enabled->SetNativeFunc(&execSetDynamicFoundationEnabled);
        // Only builds whose volumes can come in such a level: their own late registration is the calendar's (13.00+).
        if (AFortPoiVolume::HasEventsEnabledDuring())
        {
            LevelShownHandler = StaticClass()->AddNativeFunction(L"OnDynamicLevelShown", &execOnDynamicLevelShown);
        }
        UE_LOG(LogFort, Log, TEXT("Hook ABuildingFoundation::SetDynamicFoundationEnabled: native"));
    }
#endif
}
