#include "pch.h"
#include "FortMissionTimerComponent.h"
#include "Finder.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Missions/FortMission.h"
#include "Missions/FortMissionInfo.h"
#include "Player/FortPlayerController.h"
#include "Quests/FortQuestManager.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

#include <cstring>

DEFINE_LOG_CATEGORY_STATIC(LogFortMission, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFortMission)

DEFINE_LOG_CATEGORY_STATIC(LogFortMissionTimer, Log, All);

// SetMissionTimeElapsedTimer's own exec, which the restored one calls first.
static FNativeFuncPtr SetMissionTimeElapsedTimerNative = nullptr;
// The timers that send their quests' events (21.40's QuestTimeElapsedTimerHandle is a member; unreflected here).
static TArray<TWeakObjectPtr<UFortMissionTimerComponent>> QuestTimeElapsedTimers;

void UFortMissionTimerComponent::PauseMissionTimer()
{
    Reflection::FParams Params(StaticFunction_PauseMissionTimer());
    Params.Call(this);
}

void UFortMissionTimerComponent::UnpauseMissionTimer()
{
    Reflection::FParams Params(StaticFunction_UnpauseMissionTimer());
    Params.Call(this);
}

bool UFortMissionTimerComponent::IsMissionTimerSet() const
{
    Reflection::FParams Params(StaticFunction_IsMissionTimerSet());
    return Params.Call(const_cast<UFortMissionTimerComponent*>(this)) && Params.Take<bool>(L"ReturnValue");
}

bool UFortMissionTimerComponent::IsMissionTimerPaused() const
{
    Reflection::FParams Params(StaticFunction_IsMissionTimerPaused());
    return Params.Call(const_cast<UFortMissionTimerComponent*>(this)) && Params.Take<bool>(L"ReturnValue");
}

float UFortMissionTimerComponent::GetMissionTimerTimeRemaining() const
{
    Reflection::FParams Params(StaticFunction_GetMissionTimerTimeRemaining());
    return Params.Call(const_cast<UFortMissionTimerComponent*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

float UFortMissionTimerComponent::GetMissionTimerTimeElapsed() const
{
    UFunction* const Function = FindStaticFunction_GetMissionTimerTimeElapsed();
    Reflection::FParams Params(Function, true);
    return Function && Params.Call(const_cast<UFortMissionTimerComponent*>(this)) ? Params.Take<float>(L"ReturnValue") : 0.0f;
}

void UFortMissionTimerComponent::StartQuestTimeElapsedTimer()
{
#if WITH_SERVER_CODE
    AActor* const Owner = GetOwner();
    UWorld* const World = Owner && Owner->Role == ROLE_Authority && static_cast<bool>(bUpdateQuestsTimeElapsed) ? Owner->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    for (int32_t Index = QuestTimeElapsedTimers.Num() - 1; Index >= 0; --Index)
    {
        UFortMissionTimerComponent* const Other = QuestTimeElapsedTimers[Index].Get();
        if (Other == this)
        {
            return;
        }
        if (!Other)
        {
            QuestTimeElapsedTimers.RemoveAtSwap(Index);
        }
    }
    QuestTimeElapsedTimers.Add(TWeakObjectPtr<UFortMissionTimerComponent>(this));

    // 🟡 No data of the build names the interval. The rows ask for at least 15, 30 and 45 minutes, so a minute is exact enough.
    constexpr float QuestTimeElapsedInterval = 60.0f;
    FTimerHandle QuestTimeElapsedTimerHandle;
    World->GetTimerManager().SetTimer(QuestTimeElapsedTimerHandle, FTimerDelegate::CreateLambda([WeakThis = TWeakObjectPtr<UFortMissionTimerComponent>(this)]()
    {
        if (UFortMissionTimerComponent* const Timer = WeakThis.Get())
        {
            Timer->SendQuestTimeElapsed();
        }
    }), QuestTimeElapsedInterval, true);
    UE_LOG(LogFortMission, Log, TEXT("Quests: %s's elapsed time moves its players' quests, one TimeElapsed event each %g s"), *Owner->GetName(), QuestTimeElapsedInterval);
#endif
}

void UFortMissionTimerComponent::SendQuestTimeElapsed()
{
#if WITH_SERVER_CODE
    AFortMission* const Mission = Cast<AFortMission>(reinterpret_cast<UObject*>(GetOwner()));
    UFortMissionInfo* const Info = Mission ? static_cast<UFortMissionInfo*>(Mission->MissionInfo) : nullptr;
    const EFortQuestObjectiveStatEvent Type{ EFortQuestObjectiveStatEvent::StaticEnumInfo().FindValue(L"TimeElapsed") };
    if (!Info || static_cast<uint8_t>(Type) == Reflection::InvalidEnumValue || Mission->MissionStatus != EFortMissionStatus::GetInProgress() || !IsMissionTimerSet() || IsMissionTimerPaused())
    {
        return;
    }
    // As the mission's other event, OnWaveCompleted's WaveComplete (11.20 CL-10297577 0x19AF9B0): the mission, its info's tags, and
    // each player's own source and context tags.
    for (AFortPlayerController* const PlayerController : Mission->GetParticipatingMissionControllers())
    {
        if (UFortQuestManager* const QuestManager = PlayerController ? PlayerController->GetQuestManager(ESubGame::GetCampaign()) : nullptr)
        {
            FGameplayTagContainer SourceTags;
            FGameplayTagContainer ContextTags;
            QuestManager->GetSourceAndContextTags(SourceTags, ContextTags);
            QuestManager->SendStatEvent(Type, reinterpret_cast<UObject*>(Mission), Info->MissionTags, SourceTags, ContextTags, 1, false);
        }
    }
#endif
}

DEFINE_FUNCTION(UFortMissionTimerComponent::execSetMissionTimeElapsedTimer)
{
    SetMissionTimeElapsedTimerNative(Context, TheStack, Z_Param__Result);
    static_cast<UFortMissionTimerComponent*>(Context)->StartQuestTimeElapsedTimer();
}

int32_t FMissionTimerData::TimerDelegateOffset()
{
    UScriptStruct* Struct = StaticStruct();
    if (!Struct || !Member_ClientRemainingTime.IsAvailable())
    {
        return -1;
    }
    const int32_t Offset = (Member_ClientRemainingTime.GetOffsetChecked() + static_cast<int32_t>(sizeof(float)) + 7) & ~7;
    // FTimerDynamicDelegate (0x10), then the FTimerHandle, and nothing else.
    return Struct->GetStructureSize() == Offset + 0x18 ? Offset : -1;
}

int32_t FMissionTimerData::TimerHandleOffset()
{
    const int32_t Delegate = TimerDelegateOffset();
    return Delegate >= 0 ? Delegate + 0x10 : -1;
}

void UFortMissionTimerComponent::AddOrRemoveTime(float TimeToAdd)
{
#if WITH_SERVER_CODE
    // As PauseMissionTimer (9.00 0x142F310): only the owner's authority, and only while a timer is set.
    AActor* Owner = GetOwner();
    if (!Owner || Owner->Role != ROLE_Authority || !IsMissionTimerSet())
    {
        return;
    }
    FMissionTimerData& Data = TimerData;
    uint8_t* DataBytes = reinterpret_cast<uint8_t*>(&Data);
    FTimerHandle& Handle = *reinterpret_cast<FTimerHandle*>(DataBytes + FMissionTimerData::TimerHandleOffset());

    // The timer runs out TimeToAdd later (earlier when negative). Core's: an end at or before now is put a moment
    // ahead, since a timer set to 0 is cleared without running and the objective would never end.
    const float Remaining = GetMissionTimerTimeRemaining();
    const float NewRemaining = FMath::Max(Remaining + TimeToAdd, 0.01f);

    // K2_SetTimerDelegate finds the delegate's timer (K2_FindDynamicTimerHandle) and sets it again in place.
    Reflection::FParams SetTimer(UKismetSystemLibrary::FindStaticFunction_K2_SetTimerDelegate(), true);
    void* DelegateSlot = SetTimer.GetAddress(L"Delegate");
    UObject* SystemLibrary = UKismetSystemLibrary::StaticClass()->GetDefaultObject();
    if (!DelegateSlot || !SystemLibrary)
    {
        UE_LOG(LogFortMissionTimer, Warning, TEXT("AddOrRemoveTime: %s: K2_SetTimerDelegate not found"), *GetName());
        return;
    }
    FMemory::Memcpy(DelegateSlot, DataBytes + FMissionTimerData::TimerDelegateOffset(), 0x10);
    if (!SetTimer.Set(L"Time", NewRemaining) || !SetTimer.Set(L"bLooping", false) || !SetTimer.Call(SystemLibrary))
    {
        UE_LOG(LogFortMissionTimer, Warning, TEXT("AddOrRemoveTime: %s: the timer couldn't be set again"), *GetName());
        return;
    }
    Handle = SetTimer.Take<FTimerHandle>(L"ReturnValue");
    if (Data.bTimerIsPaused)
    {
        Reflection::FParams Pause(UKismetSystemLibrary::FindStaticFunction_K2_PauseTimerHandle(), true);
        if (!Pause.Set(L"WorldContextObject", static_cast<UObject*>(Owner)) || !Pause.Set(L"Handle", Handle) || !Pause.Call(SystemLibrary))
        {
            UE_LOG(LogFortMissionTimer, Warning, TEXT("AddOrRemoveTime: %s: the paused timer couldn't be paused again"), *GetName());
        }
    }

    // The timer's update (9.00 0x1432680): the replicated remaining time from the timer manager.
    Owner->FlushNetDormancy();
    Data.ReplicatedRemainingTime = GetMissionTimerTimeRemaining();
    // GetMissionTimerTimeElapsed adds TimeAddedOrRemoved, so the elapsed time runs on unbroken. A client's
    // OnRep_TimerData (9.00 0x142E400) broadcasts OnMissionTimerTimeAddedOrRemoved with LastTimeAddedOrRemoved, which
    // the timer's next update sets back to 0.
    Data.TimeAddedOrRemoved = Data.TimeAddedOrRemoved + TimeToAdd;
    Data.LastTimeAddedOrRemoved = TimeToAdd;
    struct
    {
        UFortMissionTimerComponent* TimerComponent;
        float TimeAdded;
    } Parameters{ this, TimeToAdd };
    OnMissionTimerTimeAddedOrRemoved.ProcessMulticastDelegate(&Parameters);
    UE_LOG(LogFortMissionTimer, Log, TEXT("AddOrRemoveTime: %s %+.1f s, %.1f s left (was %.1f s)"), *GetName(), TimeToAdd, Data.ReplicatedRemainingTime, Remaining);
#endif
}

DEFINE_FUNCTION(UFortMissionTimerComponent::execAddOrRemoveTime)
{
    P_GET_PROPERTY(UFloatProperty, Z_Param_TimeToAdd);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<UFortMissionTimerComponent*>(Context)->AddOrRemoveTime(Z_Param_TimeToAdd);
    P_NATIVE_END;
}

bool UFortMissionTimerComponent::CanAddOrRemoveTime()
{
    return FindStaticFunction_AddOrRemoveTime() && Member_OnMissionTimerTimeAddedOrRemoved.IsAvailable() && Member_TimerData.IsAvailable()
        && FMissionTimerData::HasLayout() && UKismetSystemLibrary::FindStaticFunction_K2_SetTimerDelegate()
        && UKismetSystemLibrary::FindStaticFunction_K2_PauseTimerHandle();
}

void UFortMissionTimerComponent::HookNatives()
{
    // 7.10 (CL-4667333) on: SetMissionTimeElapsedTimer starts the timer (7.10 0xFBF530, 11.20 CL-10297577 0x1847260) and stops
    // there. 21.40 has a lambda in it and a QuestTimeElapsedTimerHandle, which PauseMissionTimer and UnpauseMissionTimer still
    // pause and resume here with bUpdateQuestsTimeElapsed (11.20 0x1842094, 0x184C7C5) though nothing starts it: the quests'
    // timer went with the server code. Only the exec calls the function.
    UFunction* const ElapsedTimer = HasUpdateQuestsTimeElapsed() && FindStaticFunction_GetMissionTimerTimeElapsed() ? FindStaticFunction_SetMissionTimeElapsedTimer() : nullptr;
    if (ElapsedTimer && !SetMissionTimeElapsedTimerNative)
    {
        SetMissionTimeElapsedTimerNative = ElapsedTimer->GetNativeFunc();
        ElapsedTimer->SetNativeFunc(&execSetMissionTimeElapsedTimer);
        UE_LOG(LogFortMission, Log, TEXT("Hook UFortMissionTimerComponent::SetMissionTimeElapsedTimer: its quests' TimeElapsed events are restored"));
    }

    // 9.00 (CL-6337466): AddOrRemoveTime's exec (0x1A68420, folded with UFortCheatManager::execEncounterSetDifficultyLevel)
    // steps the float and calls an empty function (0x32B4B0), so Wargames' Time Cheats (TimeCollectible_C) took no time
    // off the wave's defense timer.
    UFunction* Function = FindStaticFunction_AddOrRemoveTime();
    if (!Function || !CanAddOrRemoveTime())
    {
        return;
    }
    uint8_t* NativeCall = Finder::ImplementationCall(Function);
    if (!NativeCall || !Finder::IsStubFunction(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5)))
    {
        UE_LOG(LogFortMission, Log, TEXT("Finder: UFortMissionTimerComponent::AddOrRemoveTime is native in this build"));
        return;
    }
    Function->SetNativeFunc(&execAddOrRemoveTime);
    UE_LOG(LogFortMission, Log, TEXT("Hook UFortMissionTimerComponent::AddOrRemoveTime: native (timer delegate +0x%X, handle +0x%X of TimerData)"),
        FMissionTimerData::TimerDelegateOffset(), FMissionTimerData::TimerHandleOffset());
}
