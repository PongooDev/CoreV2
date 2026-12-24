#include "pch.h"
#include "Athena/CorePapayaMeshRoot.h"
#include "Athena/FortGameModeAthena.h"
#include "BackendRequest.h"
#include "Containers/Array.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "ReflectionParams.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

static const wchar_t* const TriggerClassPath = L"/Game/Movies/Season5/Blueprints/BP_VideoMeshTrigger.BP_VideoMeshTrigger_C";
// 14.10's map also has "Papaya3", the main stage's side screens (BP_Papaya_Screen_03). It stays off: a client plays two
// streams at most (Athena_Prop_Video_Stream_Trigger1's MaxPlayers, counted in CheckForOtherPlayers however far the screens
// are), so a third would keep the theatre or the stage dark for whoever got it first.
static const wchar_t* const ScreenNames[] = { L"Papaya1", L"Papaya2" };
static constexpr int32_t NumScreens = 2;
// The stop has to reach the players before the next play overwrites the same replicated members.
static constexpr float RestartDelay = 3.0f;

namespace
{
    struct FPapayaScreens
    {
        FWeakObjectPtr GameMode;
        // What the backend last said is on each screen (empty until its first answer).
        FString Shows[NumScreens];
        FTimerHandle RestartTimers[NumScreens];
    };
}

static FPapayaScreens Screens;

template <typename T>
static const T* TriggerMember(const AActor* Trigger, const wchar_t* Name)
{
    UProperty* Property = Trigger->GetClass()->FindPropertyByName(FName(Name, FNAME_Find));
    if (!Property || static_cast<size_t>(Property->ElementSize) != sizeof(T))
    {
        return nullptr;
    }
    return reinterpret_cast<const T*>(reinterpret_cast<const uint8_t*>(Trigger) + Property->GetOffset_ForInternal());
}

static AActor* FindTrigger(AFortGameModeAthena* GameMode, const wchar_t* ScreenName)
{
    UClass* TriggerClass = FindObject<UClass>(nullptr, TriggerClassPath);
    if (!TriggerClass)
    {
        return nullptr;
    }
    for (AActor* Trigger : UGameplayStatics::GetAllActorsOfClass(GameMode, TriggerClass))
    {
        const FString* Name = TriggerMember<FString>(Trigger, L"ScreenName");
        if (Name && Name->Equals(ScreenName))
        {
            return Trigger;
        }
    }
    return nullptr;
}

// One of the Root's events. Their other parameters (RootPlayVideo's VideoUID and WithPiP, 14.10's RootStopVideo's
// LeaveScreen) stay empty: the screen's own programme, no picture in picture, the screen's "intermission" look.
static bool CallRootEvent(AActor* Trigger, const wchar_t* Event, const wchar_t* ScreenName)
{
    UFunction* Function = Trigger->FindFunction(FName(Event, FNAME_Find));
    if (!Function)
    {
        return false;
    }
    Reflection::FParams Params(Function, true);
    return Params.Set(L"ScreenName", FString(ScreenName)) && Params.Call(Trigger);
}

// Whether the build's Edge plays the screens from the calendar by itself (up to 14.00).
static bool PlaysFromCalendar(const AActor* Trigger)
{
    return Trigger->GetClass()->FindFunctionByName(FName(L"PlayVideoFromCalendar", FNAME_Find)) != nullptr;
}

static void PlayScreen(AActor* Trigger, const wchar_t* ScreenName)
{
    if (!CallRootEvent(Trigger, L"RootPlayVideo", ScreenName))
    {
        UE_LOG(LogFort, Warning, TEXT("Party Royale: %s has no RootPlayVideo, so the screen \"%s\" stays dark"), *Trigger->GetName(), ScreenName);
        return;
    }
    // Best guess: Epic's Root looped the programmes between concerts. Nothing plays them again here, and a client's screen
    // goes dark at the end of its video.
    CallRootEvent(Trigger, L"RootEnableLoopVideo", ScreenName);
    const float* Start = TriggerMember<float>(Trigger, L"PlayServerTimeSeconds");
    const bool* bLoop = TriggerMember<bool>(Trigger, L"LoopVideo");
    UE_LOG(LogFort, Log, TEXT("Party Royale: the screen \"%s\" plays (PlayServerTimeSeconds %.2f, %s)"), ScreenName, Start ? *Start : 0.0f,
        bLoop && *bLoop ? L"looped" : L"once");
}

void FCorePapayaMeshRoot::SetUp(AFortGameModeAthena* GameMode)
{
#if WITH_SERVER_CODE
    Screens = FPapayaScreens();
    Screens.GameMode = FWeakObjectPtr(GameMode);
    for (const wchar_t* ScreenName : ScreenNames)
    {
        AActor* Trigger = FindTrigger(GameMode, ScreenName);
        if (Trigger && !PlaysFromCalendar(Trigger))
        {
            PlayScreen(Trigger, ScreenName);
        }
    }
#endif
}

void FCorePapayaMeshRoot::HandleShows(AFortGameModeAthena* GameMode, const FString& Json)
{
#if WITH_SERVER_CODE
    if (Screens.GameMode.Get() != GameMode)
    {
        return;
    }
    for (int32_t Screen = 0; Screen < NumScreens; ++Screen)
    {
        const FString Show = BackendRequest::JsonField(Json, ScreenNames[Screen]);
        if (Show.IsEmpty() || Show.Equals(Screens.Shows[Screen]))
        {
            continue;
        }
        // The first answer is what the screen opened with.
        const bool bChanged = !Screens.Shows[Screen].IsEmpty();
        Screens.Shows[Screen] = Show;
        if (bChanged)
        {
            RestartScreen(GameMode, Screen);
        }
    }
#endif
}

void FCorePapayaMeshRoot::RestartScreen(AFortGameModeAthena* GameMode, int32_t Screen)
{
#if WITH_SERVER_CODE
    const wchar_t* const ScreenName = ScreenNames[Screen];
    AActor* Trigger = FindTrigger(GameMode, ScreenName);
    // 14.10 spells it RootStopVideo; FNames ignore the case.
    if (!Trigger || !CallRootEvent(Trigger, L"RootStopvideo", ScreenName))
    {
        return;
    }
    const bool bPlaysFromCalendar = PlaysFromCalendar(Trigger);
    UE_LOG(LogFort, Log, TEXT("Party Royale: the admin panel changed what is on the screen \"%s\"; it closes for everyone and %s"), ScreenName,
        bPlaysFromCalendar ? L"the calendar's next play opens it again" : L"opens again");
    if (bPlaysFromCalendar)
    {
        return;
    }
    const FWeakObjectPtr WeakGameMode(GameMode);
    GameMode->GetWorld()->GetTimerManager().SetTimer(Screens.RestartTimers[Screen], FTimerDelegate::CreateLambda([WeakGameMode, ScreenName]()
    {
        AFortGameModeAthena* Athena = static_cast<AFortGameModeAthena*>(WeakGameMode.Get());
        if (AActor* Stopped = Athena ? FindTrigger(Athena, ScreenName) : nullptr)
        {
            PlayScreen(Stopped, ScreenName);
        }
    }), RestartDelay, false);
#endif
}
