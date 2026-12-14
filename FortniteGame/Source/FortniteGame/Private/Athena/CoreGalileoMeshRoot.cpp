#include "pch.h"
#include "Athena/CoreGalileoMeshRoot.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerControllerAthena.h"
#include "Containers/Array.h"
#include "Engine/GameInstance.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMathLibrary.h"
#include "Log.h"
#include "MeshNetworkSubsystem.h"
#include "Misc/DateTime.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static const wchar_t* const LoaderClassPath = L"/Game/Athena/Prototype/Blueprints/Galileo/BP_GalileoLoader.BP_GalileoLoader_C";
static const wchar_t* const ScriptClassPath = L"/Game/Athena/Prototype/Blueprints/Galileo/BP_Galileo_Script.BP_Galileo_Script_C";
static const wchar_t* const WatcherClassPath = L"/Script/FortniteGame.FortAsyncAction_CalendarEventWatcher";
static const wchar_t* const WatcherBaseClassPath = L"/Script/FortniteGame.FortAsyncAction_CalendarEventWatcherBase";
static const wchar_t* const CalendarHandlerName = L"CoreHandleGalileoCalendarEvent";
static const wchar_t* const ScriptingShownHandlerName = L"CoreHandleGalileoScriptingShown";
static const wchar_t* const GalileoTag = L"Athena.Playlist.Galileo";
// The show (the calendar's GAL, Core-Backend's events/galileo2019.js) and the lead-up BP_Galileo_Script's ServerShowPrep
// reads itself (GALCD, ending as the show starts).
static const wchar_t* const ShowEventName = L"GAL";
static const wchar_t* const LeadUpEventName = L"GALCD";
static constexpr double TicksPerSecond = 10000000.0;

static UFunction* CalendarHandler = nullptr;
// UMeshNetworkSubsystem is the game instance's: the Edge Core gave a Galileo match outlives its world.
static bool bCoreMadeEdge = false;
namespace
{

    struct FGalileoShow
    {
        TWeakObjectPtr<UObject> GameMode;
        // GAL's start (UTC), once the calendar has it.
        FDateTime Start;
        bool bStartKnown = false;
        int32_t NextStep = 0;
        bool bLeadUpDone = false;
        FTimerHandle StepTimer;
        FTimerHandle LeadUpTimer;
        // The GALCD and GAL watchers, held by the game instance's ReferencedObjects while the match runs.
        TArray<TWeakObjectPtr<UObject>> Watchers;
        TWeakObjectPtr<UObject> WatcherOwner;
    };
}

static FGalileoShow Show;

template <typename T>
static T* BlueprintMember(UObject* Object, const wchar_t* Name)
{
    UProperty* Property = Object ? Object->GetClass()->FindPropertyByName(FName(Name, FNAME_Find)) : nullptr;
    if (!Property || static_cast<size_t>(Property->ElementSize) != sizeof(T))
    {
        return nullptr;
    }
    return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(Object) + Property->GetOffset_ForInternal());
}

static bool CallBlueprintFunction(UObject* Object, const wchar_t* Name)
{
    Reflection::FParams Params(Object ? Object->FindFunction(FName(Name, FNAME_Find)) : nullptr, true);
    if (!Params.Call(Object))
    {
        UE_LOG(LogFort, Warning, TEXT("Galileo: %s has no %s"), Object ? *Object->GetName() : TEXT("(none)"), Name);
        return false;
    }
    return true;
}

static const UFunction* DelegateSignature(UClass* Class, const wchar_t* PropertyName)
{
    const UProperty* Property = Class ? Class->FindPropertyByName(FName(PropertyName, FNAME_Find)) : nullptr;
    return Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
}

static ULevelStreaming* FindStreamingLevel(UWorld* World, const wchar_t* ShortName)
{
    for (ULevelStreaming* Streaming : static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels))
    {
        const FString Package = Streaming ? Streaming->GetWorldAssetPackageFName().ToString() : FString();
        if (!Package.IsEmpty() && Package.EndsWith(*(FString(L"/") + ShortName), ESearchCase::CaseSensitive))
        {
            return Streaming;
        }
    }
    return nullptr;
}

static float BlueprintFloat(UObject* Object, const wchar_t* Name, float Default)
{
    const float* Value = BlueprintMember<float>(Object, Name);
    return Value && *Value > 0.0f ? *Value : Default;
}

// A replicated FDateTime of the Blueprint set as the Root's branch sets it (UtcNow when the step came) and its OnRep.
static void SetStartTime(UObject* Script, const wchar_t* Member, const wchar_t* OnRep, double SecondsSinceStep)
{
    FDateTime* Time = BlueprintMember<FDateTime>(Script, Member);
    if (!Time)
    {
        UE_LOG(LogFort, Warning, TEXT("Galileo: BP_Galileo_Script has no %s"), Member);
        return;
    }
    static_cast<AActor*>(Script)->FlushNetDormancy();
    Time->Ticks = UKismetMathLibrary::UtcNow().Ticks - static_cast<int64_t>(SecondsSinceStep * TicksPerSecond);
    CallBlueprintFunction(Script, OnRep);
}

static void SetReplicatedBool(UObject* Script, const wchar_t* Member, const wchar_t* OnRep, bool bValue)
{
    if (bool* Value = BlueprintMember<bool>(Script, Member))
    {
        static_cast<AActor*>(Script)->FlushNetDormancy();
        *Value = bValue;
        CallBlueprintFunction(Script, OnRep);
    }
}

static bool SetPhase(UObject* Script, int32_t Phase)
{
    Reflection::FParams Params(Script->FindFunction(FName(L"RootSetPhase", FNAME_Find)), true);
    return Params.Set(L"EventPhase", Phase) && Params.Call(Script);
}

TArray<FCoreGalileoMeshRoot::FShowStep> FCoreGalileoMeshRoot::Steps;

void FCoreGalileoMeshRoot::ResetMeshNode(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    if (!bCoreMadeEdge && !Show.GameMode.Get() && Show.Watchers.Num() == 0)
    {
        return;
    }
    // What the watchers' SetReadyToDestroy does: the game instance lets them go.
    if (UGameInstance* GameInstance = reinterpret_cast<UGameInstance*>(Show.WatcherOwner.Get()))
    {
        for (const TWeakObjectPtr<UObject>& Watcher : Show.Watchers)
        {
            GameInstance->UnregisterReferencedObject(Watcher.Get());
        }
    }
    UMeshNetworkSubsystem* Mesh = bCoreMadeEdge && GameMode ? UMeshNetworkSubsystem::Get(GameMode) : nullptr;
    if (Mesh && Mesh->GetMeshNetworkNodeType() == EMeshNetworkNodeType::Edge)
    {
        Mesh->NodeType = static_cast<uint8_t>(EMeshNetworkNodeType::Unknown);
    }
    bCoreMadeEdge = false;
    if (UWorld* World = GameMode ? GameMode->GetWorld() : nullptr)
    {
        World->GetTimerManager().ClearTimer(Show.StepTimer);
        World->GetTimerManager().ClearTimer(Show.LeadUpTimer);
    }
    Show = FGalileoShow();
#endif
}

void FCoreGalileoMeshRoot::SetUp(AFortGameModeAthena* GameMode, const FGameplayTagContainer& PlaylistContextTags)
{
#if WITH_SERVER_CODE
    UClass* LoaderClass = GameMode ? FindObject<UClass>(nullptr, LoaderClassPath) : nullptr;
    if (!LoaderClass || !PlaylistContextTags.HasTag(FGameplayTag{ FName(GalileoTag, FNAME_Find) }) || AFortPlayerControllerAthena::IsCreativeMatch(GameMode))
    {
        return;
    }
    UMeshNetworkSubsystem* Mesh = UMeshNetworkSubsystem::HasNodeType() ? UMeshNetworkSubsystem::Get(GameMode) : nullptr;
    if (!Mesh)
    {
        UE_LOG(LogFort, Warning, TEXT("Galileo: no mesh network subsystem, so the Star Wars event doesn't run"));
        return;
    }
    // Core's own "leaf" (FinishWorldInitialization) is the only node type a Core server takes before this.
    if (Mesh->GetMeshNetworkNodeType() != EMeshNetworkNodeType::Inner && Mesh->GetMeshNetworkNodeType() != EMeshNetworkNodeType::Unknown)
    {
        UE_LOG(LogFort, Log, TEXT("Galileo: the server already is a mesh node (%d), so Core doesn't stand in for the root"), static_cast<int32_t>(Mesh->NodeType));
        return;
    }
    Show.GameMode = reinterpret_cast<UObject*>(GameMode);

    // Epic's event servers were Edges from their start (MeshNode=). Core's took "leaf" at world init for the calendar
    // POIs (BP_CalendarDynamicPOISelect goes on only for Root or Inner, as Epic's root picked Risky Reels' stage and
    // replicated it to the edges), so the loader and the script already answered Inner: the loader streamed
    // Galileo_scripting on the server only. Here they get what the Edge branch does once the playlist is in.
    Mesh->SetConnectedToRoot(true);
    Mesh->SetMeshNetworkNodeType(EMeshNetworkNodeType::Edge);
    bCoreMadeEdge = true;
    AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(GameMode->GetWorld()->GetGameState()));
    if (GameState && AFortGameStateAthena::HasMeshNetworkStatus())
    {
        FMeshNetworkStatus& Status = GameState->MeshNetworkStatus;
        Status.bEnabled = true;
        Status.bConnectedToRoot = true;
        Status.GameServerNodeType = static_cast<uint8_t>(EMeshNetworkNodeType::Edge);
    }
    // The loader's Edge branch on a Galileo playlist: LoadGalileoMap and its OnRep, so the clients stream the level too.
    int32_t Loaders = 0;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(GameMode, LoaderClass))
    {
        UObject* Loader = reinterpret_cast<UObject*>(Actor);
        if (bool* LoadGalileoMap = BlueprintMember<bool>(Loader, L"LoadGalileoMap"))
        {
            Actor->FlushNetDormancy();
            *LoadGalileoMap = true;
            CallBlueprintFunction(Loader, L"OnRep_LoadGalileoMap");
            ++Loaders;
        }
    }
    // A script that began play under Inner took no branch (its MeshNetworkReady switch has none for Inner): it gets
    // the Edge answer. One that begins play later finds the Edge itself.
    UObject* Script = FindScript();
    UFunction* MeshReady = nullptr;
    for (UField* Field = Script ? static_cast<UField*>(Script->GetClass()->Children) : nullptr; Field && !MeshReady; Field = Field->Next)
    {
        UFunction* Function = Field->GetClass()->HasAnyCastFlag(CASTCLASS_UFunction) ? reinterpret_cast<UFunction*>(Field) : nullptr;
        if (Function && Field->GetName().StartsWith(L"OnReady_", ESearchCase::CaseSensitive) && Function->FindPropertyByName(FName(L"NodeType", FNAME_Find)))
        {
            MeshReady = Function;
        }
    }
    if (MeshReady)
    {
        Reflection::FParams Params(MeshReady, true);
        if (Params.Set(L"NodeType", static_cast<uint8_t>(EMeshNetworkNodeType::Edge)))
        {
            Params.Call(Script);
        }
    }
    ULevelStreaming* Scripting = Script ? nullptr : FindStreamingLevel(GameMode->GetWorld(), L"Galileo_scripting");
    UFunction* ShownHandler = reinterpret_cast<UObject*>(GameMode)->FindFunction(FName(ScriptingShownHandlerName, FNAME_Find));
    if (Scripting && ShownHandler)
    {
        Scripting->OnLevelShown.AddUnique(FScriptDelegate(reinterpret_cast<UObject*>(GameMode), ShownHandler->GetFName()));
    }

    // The calendar's lead-up and show, through the game's own watcher (UFortAsyncAction_CalendarEventWatcher, which
    // broadcasts again whenever the calendar is fetched: a running match hears an admin's "Start now" within seconds,
    // AFortGameModeAthena::AskEventCalendarRevision).
    // WatchCalendarEvent (11.30 0x1CA1380) makes the watcher in the transient package and nothing references it: a
    // Blueprint's async node keeps it in its frame. Unreferenced, the first garbage collection took both (the 2026-12-06
    // match: GALCD's lead-up ran from Activate, GAL's start 3 minutes later never came through), and Activate binds
    // the seasonal event manager's delegate weakly, so silently. UBlueprintAsyncActionBase::RegisterWithGameInstance
    // keeps them the way Epic's C++ callers do.
    UGameInstance* GameInstance = static_cast<UGameInstance*>(GameMode->GetWorld()->OwningGameInstance);
    Show.WatcherOwner = reinterpret_cast<UObject*>(GameInstance);
    UClass* WatcherClass = FindObject<UClass>(nullptr, WatcherClassPath);
    UObject* WatcherDefault = WatcherClass ? WatcherClass->GetDefaultObject() : nullptr;
    int32_t Watched = 0;
    for (const wchar_t* EventName : { LeadUpEventName, ShowEventName })
    {
        Reflection::FParams Params(WatcherDefault ? WatcherDefault->FindFunction(FName(L"WatchCalendarEvent", FNAME_Find)) : nullptr, true);
        if (!CalendarHandler || !Params.Set(L"WorldContextObject", reinterpret_cast<UObject*>(GameMode)) || !Params.Set(L"EventToWatch", FString(EventName)) || !Params.Call(WatcherDefault))
        {
            continue;
        }
        UObject* Watcher = Params.Take<UObject*>(L"ReturnValue");
        if (Watcher && GameInstance)
        {
            GameInstance->RegisterReferencedObject(Watcher);
            Show.Watchers.Add(TWeakObjectPtr<UObject>(Watcher));
        }
        for (const wchar_t* DelegateName : { L"OnEventActive", L"OnEventUpdated" })
        {
            if (FMulticastScriptDelegate* Delegate = BlueprintMember<FMulticastScriptDelegate>(Watcher, DelegateName))
            {
                Delegate->AddUnique(FScriptDelegate(reinterpret_cast<UObject*>(GameMode), CalendarHandler->GetFName()));
            }
        }
        if (Watcher && CallBlueprintFunction(Watcher, L"Activate"))
        {
            ++Watched;
        }
    }
    UE_LOG(LogFort, Log, TEXT("Galileo: Core stands in for the mesh root of the Star Wars event: the server is an Edge node (%d loader%s streams Galileo_scripting for the clients), ")
        TEXT("the script %s, %d of the calendar's GALCD and GAL watched"), Loaders, Loaders == 1 ? L"" : L"s",
        Script ? (MeshReady ? L"took the Edge branch" : L"has no MeshNetworkReady handler") : L"takes the Edge branch as it begins play", Watched);
#endif
}

void FCoreGalileoMeshRoot::AddNatives()
{
    UClass* AthenaClass = AFortGameModeAthena::StaticClass();
    UClass* WatcherBase = AthenaClass ? FindObject<UClass>(nullptr, WatcherBaseClassPath) : nullptr;
    const UFunction* Signature = DelegateSignature(WatcherBase, L"OnEventActive");
    if (!Signature)
    {
        return;
    }
    CalendarHandler = AthenaClass->AddNativeFunction(CalendarHandlerName, &execHandleCalendarEvent, Signature);
    AthenaClass->AddNativeFunction(ScriptingShownHandlerName, &execHandleScriptingShown);
}

UObject* FCoreGalileoMeshRoot::FindScript()
{
    UObject* GameMode = Show.GameMode.Get();
    UClass* ScriptClass = GameMode ? FindObject<UClass>(nullptr, ScriptClassPath) : nullptr;
    const TArray<AActor*> Scripts = ScriptClass ? UGameplayStatics::GetAllActorsOfClass(GameMode, ScriptClass) : TArray<AActor*>();
    return Scripts.Num() > 0 ? reinterpret_cast<UObject*>(Scripts[0]) : nullptr;
}

void FCoreGalileoMeshRoot::HandleCalendarEvent(const FString& EventName, double TimeSinceBegin, double TimeUntilEnd)
{
#if WITH_SERVER_CODE
    UObject* GameMode = Show.GameMode.Get();
    UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
    if (!World || !bCoreMadeEdge)
    {
        return;
    }
    const FDateTime Now = UKismetMathLibrary::UtcNow();
    if (EventName == FString(LeadUpEventName))
    {
        // The Root's phase 0 (the Edge branch streams the intro and FX levels and starts the event mutator), LeadUpTime
        // before the show as ServerShowPrep's own StartEventMutator. Best guess: When the operator set it isn't known.
        const double Delay = TimeUntilEnd - BlueprintFloat(FindScript(), L"LeadUpTime", 120.0f);
        if (Show.bLeadUpDone || Show.NextStep > 0)
        {
            return;
        }
        World->GetTimerManager().SetTimer(Show.LeadUpTimer, FTimerDelegate::CreateLambda([]()
        {
            UObject* Script = FindScript();
            const int32_t* Phase = BlueprintMember<int32_t>(Script, L"EventPhase");
            if (Script && Phase && *Phase < 0 && Show.NextStep == 0 && SetPhase(Script, 0))
            {
                Show.bLeadUpDone = true;
                UE_LOG(LogFort, Log, TEXT("Galileo: the lead-up (phase 0)"));
            }
        }), static_cast<float>(Delay > 0.0 ? Delay : 0.01), false);
        return;
    }
    if (EventName != FString(ShowEventName))
    {
        return;
    }
    const FDateTime Start{ Now.Ticks - static_cast<int64_t>(TimeSinceBegin * TicksPerSecond) };
    // An admin's new time moves a show this match hasn't started; one under way plays on.
    if (Show.bStartKnown && (Show.NextStep > 0 || FMath::Abs(Start.SecondsSince(Show.Start)) < 5.0))
    {
        return;
    }
    Show.Start = Start;
    Show.bStartKnown = true;
    AdvanceShow(TimeSinceBegin);
#endif
}

void FCoreGalileoMeshRoot::BuildShowSteps(UObject* Script)
{
    // Epic's operator moved the show on by hand; the Blueprint's own lengths are used where it has them (VideoLength
    // before the Root's ProgressToPhase4, QuestionDuration, Sequence2's 50 s before OnRep_Sequence2StartTime stops
    // playing it, the Root's ProgressToPhase7 120 s after phase 6, the 126 s intro OnRep_Sequence1StartTime counts).
    // Best guess: The talk show's minutes around the questions are Core's best guess. The polls (the Fortnite Wiki's "Live at
    // Risky Reels"): what the scene is about, then the favourite lightsaber colour, which the TIE fighters interrupted
    // before its answer (phase 5's ShowInteruptedCountdown).
    const double Question = BlueprintFloat(Script, L"QuestionDuration", 30.0f);
    const double Video = BlueprintFloat(Script, L"VideoLength", 70.0f);
    const double Talk = 130.0;
    const double Trailer = Talk + 20.0 + Question + 20.0;
    const double Interrupt = Trailer + Video + 15.0 + Question - 10.0;
    Steps = {
        { 0.0, 1, nullptr },
        { Talk, 2, L"QuestionsIntro" },
        { Talk + 20.0, -1, L"ShowQuestion1" },
        { Talk + 20.0 + Question, -1, L"StartQuestionCountdown" },
        { Trailer, 3, L"HideScreen" },
        { Trailer + Video, 4, L"ForceScreenFade" },
        { Trailer + Video + 15.0, -1, L"ShowQuestion2" },
        { Interrupt, 5, L"ShowInteruptedCountdown" },
        { Interrupt + 50.0, 6, nullptr },
        { Interrupt + 50.0 + 120.0, 7, nullptr },
    };
}

void FCoreGalileoMeshRoot::AdvanceShow(double ElapsedSeconds)
{
#if WITH_SERVER_CODE
    UObject* GameMode = Show.GameMode.Get();
    UObject* Script = FindScript();
    if (!GameMode || !Script || !Show.bStartKnown)
    {
        // Without the script yet: Galileo_scripting's OnLevelShown comes back here.
        return;
    }
    if (Steps.Num() == 0)
    {
        BuildShowSteps(Script);
    }
    int32_t Due = Show.NextStep;
    while (Due < Steps.Num() && Steps[Due].Offset <= ElapsedSeconds)
    {
        ++Due;
    }
    // A match that joins the show late takes only the phase it is in (its OnReps scrub to the start times) and the
    // steps inside that phase.
    int32_t LastPhase = -1;
    for (int32_t Index = Show.NextStep; Index < Due; ++Index)
    {
        LastPhase = Steps[Index].Phase >= 0 ? Index : LastPhase;
    }
    for (int32_t Index = Show.NextStep; Index < Due; ++Index)
    {
        if (Index == LastPhase || (Steps[Index].Phase < 0 && Index > LastPhase))
        {
            ApplyStep(Script, Steps[Index], ElapsedSeconds - Steps[Index].Offset);
        }
    }
    Show.NextStep = Due;
    if (Due < Steps.Num())
    {
        const float Delay = static_cast<float>(Steps[Due].Offset - ElapsedSeconds);
        GameMode->GetWorld()->GetTimerManager().SetTimer(Show.StepTimer, FTimerDelegate::CreateLambda([]()
        {
            AdvanceShow(UKismetMathLibrary::UtcNow().SecondsSince(Show.Start));
        }), Delay > 0.01f ? Delay : 0.01f, false);
    }
#endif
}

void FCoreGalileoMeshRoot::ApplyStep(UObject* Script, const FShowStep& Step, double SecondsSinceStep)
{
#if WITH_SERVER_CODE
    if (Step.Phase >= 0)
    {
        // The operator's RootSetPhase: EventPhase, its OnRep (the Edge branch) and the mesh metadata.
        if (!SetPhase(Script, Step.Phase))
        {
            UE_LOG(LogFort, Warning, TEXT("Galileo: BP_Galileo_Script has no RootSetPhase"));
            return;
        }
        // What the Root's branch of OnRep_EventPhase sets for the edges.
        switch (Step.Phase)
        {
        case 1:
            SetStartTime(Script, L"Sequence1StartTime", L"OnRep_Sequence1StartTime", SecondsSinceStep);
            break;
        case 3:
            SetStartTime(Script, L"VideoStartTime", L"OnRep_VideoStartTime", SecondsSinceStep);
            if (UObject** ScreenTrigger = BlueprintMember<UObject*>(Script, L"ScreenTrigger"); ScreenTrigger && *ScreenTrigger)
            {
                CallBlueprintFunction(*ScreenTrigger, L"RootPlayVideo");
            }
            break;
        case 5:
            SetStartTime(Script, L"Sequence2StartTime", L"OnRep_Sequence2StartTime", SecondsSinceStep);
            break;
        case 6:
            SetStartTime(Script, L"Sequence3StartTime", L"OnRep_Sequence3StartTime", SecondsSinceStep);
            SetReplicatedBool(Script, L"PushShowMix", L"OnRep_PushShowMix", false);
            SetReplicatedBool(Script, L"PushCineMix", L"OnRep_PushCineMix", true);
            break;
        default:
            break;
        }
    }
    if (Step.Function)
    {
        CallBlueprintFunction(Script, Step.Function);
    }
    UE_LOG(LogFort, Log, TEXT("Galileo: %s%s%s (%.0f s into the show)"), Step.Phase >= 0 ? *FString::Printf(TEXT("phase %d"), Step.Phase) : TEXT(""), Step.Phase >= 0 && Step.Function ? L", " : L"",
        Step.Function ? Step.Function : L"", Step.Offset + SecondsSinceStep);
#endif
}

DEFINE_FUNCTION(FCoreGalileoMeshRoot::execHandleCalendarEvent)
{
    // The watcher's (EventName, TimeUntilEnd, TimeSinceBegin, TimespanRatio), read by name from the frame's Locals.
    FString EventName;
    double TimeSinceBegin = 0.0;
    double TimeUntilEnd = 0.0;
    uint8_t* const Locals = Natives::FFrame_Locals >= 0 ? P_STACK.Locals : nullptr;
    for (const UProperty* Field = Locals && CalendarHandler ? CalendarHandler->GetChildProperties() : nullptr; Field; Field = Field->Next)
    {
        const UProperty* Property = reinterpret_cast<const UProperty*>(Field);
        uint8_t* const Value = Locals + Property->GetOffset_ForInternal();
        const FString Name = Field->GetName();
        if (Name.Equals(L"EventName") && Field->GetClass()->HasAnyCastFlag(CASTCLASS_UStrProperty))
        {
            EventName = *reinterpret_cast<const FString*>(Value);
        }
        else if ((Name.Equals(L"TimeSinceBegin") || Name.Equals(L"TimeUntilEnd")) && Property->GetSize() == static_cast<int32_t>(sizeof(int64_t)))
        {
            (Name.Equals(L"TimeSinceBegin") ? TimeSinceBegin : TimeUntilEnd) = static_cast<double>(*reinterpret_cast<const int64_t*>(Value)) / TicksPerSecond;
        }
    }
    P_FINISH;
    P_NATIVE_BEGIN;
    HandleCalendarEvent(EventName, TimeSinceBegin, TimeUntilEnd);
    P_NATIVE_END;
}

DEFINE_FUNCTION(FCoreGalileoMeshRoot::execHandleScriptingShown)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    if (Show.bStartKnown)
    {
        AdvanceShow(UKismetMathLibrary::UtcNow().SecondsSince(Show.Start));
    }
    P_NATIVE_END;
}
