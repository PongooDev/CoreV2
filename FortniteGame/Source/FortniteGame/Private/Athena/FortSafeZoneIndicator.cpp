#include "pch.h"
#include "Athena/FortSafeZoneIndicator.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortSafeZoneIndicatorFuture.h"
#include "Athena/Mutators/FortAthenaMutator_SpecialEvent.h"
#include "Engine/World.h"
#include "Finder.h"
#include "Hooks.h"
#include "Natives.h"
#include "ReflectionParams.h"

FVector AFortSafeZoneIndicator::GetSafeZoneCenter() const
{
    if (UFunction* Function = FindStaticFunction_GetSafeZoneCenter())
    {
        Reflection::FParams Params(Function, true);
        return Params.Call(const_cast<AFortSafeZoneIndicator*>(this)) ? Params.Take<FVector>(L"ReturnValue") : FVector();
    }
    // Up to 1.10 there is no such UFunction (1.11 adds it, with SafeZoneMesh): the indicator's Tick (1.9 0x480320)
    // moves the actor to the circle's centre as it sets Radius: LastCenter before the shrink, the lerp to NextCenter
    // during it, NextCenter after. 7.30's GetSafeZoneCenter (0xDD4EC0) likewise returns its mesh's location.
    return GetTransform().GetLocation();
}

TMulticastDelegate<uint8_t>* AFortSafeZoneIndicator::GetOnSafeZoneStateChangedDelegate()
{
    return Finder::ResolveSafeZoneStateChangedDelegateLive() ? static_cast<TMulticastDelegate<uint8_t>*>(Natives::AFortSafeZoneIndicator_OnSafeZoneStateChanged) : nullptr;
}

bool AFortSafeZoneIndicator::IsOceanActive() const
{
    const UProperty* const OceanActive = GetClass()->FindPropertyByName(FName(L"OceanActive", FNAME_Find));
    return OceanActive && OceanActive->GetSize() == sizeof(int32_t) && *OceanActive->ContainerPtrToValuePtr<int32_t>(this) == 1;
}

static float GetServerWorldTimeSeconds(const AFortSafeZoneIndicator* Indicator)
{
    UWorld* const World = Indicator->GetWorld();
    AGameStateBase* const GameState = World ? static_cast<AGameStateBase*>(World->GameState) : nullptr;
    return GameState ? GameState->GetServerWorldTimeSeconds() : 0.0f;
}

void AFortSafeZoneIndicator::OffsetShrinkTimesFromServerTime(float ServerTimeOffset)
{
    // 13.00's STARTSHRINKSAFEZONE (0x1D342E6) keeps the length; its phase times (0x1D68AF7) set the length right after.
    const float ShrinkDuration = FMath::Max(SafeZoneFinishShrinkTime - SafeZoneStartShrinkTime, 0.0f);
    SafeZoneStartShrinkTime = GetServerWorldTimeSeconds(this) + ServerTimeOffset;
    SafeZoneFinishShrinkTime = SafeZoneStartShrinkTime + ShrinkDuration;
    if (TimeRemainingWhenPhasePaused >= 0.0f)
    {
        TimeRemainingWhenPhasePaused = FMath::Max(ServerTimeOffset + ShrinkDuration, 0.0f);
    }
}

void AFortSafeZoneIndicator::SetShrinkDuration(float ShrinkDuration)
{
    if (TimeRemainingWhenPhasePaused >= 0.0f)
    {
        const float OldDuration = FMath::Max(SafeZoneFinishShrinkTime - SafeZoneStartShrinkTime, 0.0f);
        TimeRemainingWhenPhasePaused = FMath::Max(TimeRemainingWhenPhasePaused - OldDuration + ShrinkDuration, 0.0f);
    }
    SafeZoneFinishShrinkTime = SafeZoneStartShrinkTime + ShrinkDuration;
}

void AFortSafeZoneIndicator::OnSafeZoneTimerPauseChanged(bool bPaused)
{
    // 13.00's game state moved both times on by each frame's length while paused (0x1DA1466).
    if (bPaused == (TimeRemainingWhenPhasePaused >= 0.0f))
    {
        return;
    }
    const float Now = GetServerWorldTimeSeconds(this);
    if (bPaused)
    {
        TimeRemainingWhenPhasePaused = FMath::Max(SafeZoneFinishShrinkTime - Now, 0.0f);
        return;
    }
    const float ShrinkDuration = FMath::Max(SafeZoneFinishShrinkTime - SafeZoneStartShrinkTime, 0.0f);
    SafeZoneFinishShrinkTime = Now + TimeRemainingWhenPhasePaused;
    SafeZoneStartShrinkTime = SafeZoneFinishShrinkTime - ShrinkDuration;
    TimeRemainingWhenPhasePaused = -1.0f;
}

void AFortSafeZoneIndicator::SetPhaseTimes(float WaitTime, float ShrinkTime)
{
    if (WaitTime < 0.0f)
    {
        return;
    }
    OffsetShrinkTimesFromServerTime(WaitTime);
    SetShrinkDuration(ShrinkTime);
}

void AFortSafeZoneIndicator::StartShrinkNow(float ShrinkDuration)
{
    OffsetShrinkTimesFromServerTime(0.0f);
    SetShrinkDuration(ShrinkDuration);
}

// Epic's body is in no build Core has. The client's half (AFortSafeZoneIndicatorFuture's PostNetReceive, 14.40 0x2183870)
// copies the same two members back into the indicator.
void AFortSafeZoneIndicator::RequestFutureReplication()
{
#if WITH_SERVER_CODE
    AFortSafeZoneIndicatorFuture* const Future = HasFutureReplicator() && AFortSafeZoneIndicatorFuture::HasNextNextCircle() ? static_cast<AFortSafeZoneIndicatorFuture*>(FutureReplicator) : nullptr;
    if (!Future)
    {
        return;
    }
    Future->NextNextCenter = static_cast<FVector>(NextNextCenter);
    Future->NextNextRadius = static_cast<float>(NextNextRadius);
    Future->ForceNetUpdate();
#endif
}

static void OffsetShrinkTimesFromServerTimeCall(AFortSafeZoneIndicator* Indicator, float ServerTimeOffset)
{
    Indicator->OffsetShrinkTimesFromServerTime(ServerTimeOffset);
}

static void SetShrinkDurationCall(AFortSafeZoneIndicator* Indicator, float ShrinkDuration)
{
    Indicator->SetShrinkDuration(ShrinkDuration);
}

static void OnSafeZoneTimerPauseChangedCall(AFortSafeZoneIndicator* Indicator, bool bPaused)
{
    Indicator->OnSafeZoneTimerPauseChanged(bPaused);
}

static void RequestFutureReplicationCall(AFortSafeZoneIndicator* Indicator)
{
    Indicator->RequestFutureReplication();
}

void AFortSafeZoneIndicator::HookCallSites()
{
#if WITH_SERVER_CODE
    // Only builds with 13.20's pause member have the setters; the ones before write the times themselves.
    if (!StaticClass() || !Member_TimeRemainingWhenPhasePaused.IsAvailable() || !HasShrinkTimes())
    {
        return;
    }
    Finder::FFortSafeZoneIndicatorCalls Calls;
    const bool bFutureReplicator = HasFutureReplicator();
    if (!Finder::ResolveFortSafeZoneIndicatorLive(AFortGameModeAthena::SafeZoneIndicatorOffset(), AFortGameStateAthena::SafeZoneIndicatorOffset(),
        bFutureReplicator ? Member_NextNextCenter.GetOffsetChecked() : -1, bFutureReplicator ? Member_NextNextRadius.GetOffsetChecked() : -1, Calls))
    {
        bPhaseTimesMissing = true;
        AFortGameModeAthena::HookSafeZoneCommands();
        AFortGameStateAthena::HookSafeZoneTimerPause();
        AFortAthenaMutator_SpecialEvent::HookShrinkSafeZone();
        return;
    }
    for (uint8_t* const Call : Calls.OffsetShrinkTimesFromServerTime)
    {
        Hooks::RedirectCall(L"AFortSafeZoneIndicator::OffsetShrinkTimesFromServerTime", Call, reinterpret_cast<void*>(&OffsetShrinkTimesFromServerTimeCall));
    }
    for (uint8_t* const Call : Calls.SetShrinkDuration)
    {
        Hooks::RedirectCall(L"AFortSafeZoneIndicator::SetShrinkDuration", Call, reinterpret_cast<void*>(&SetShrinkDurationCall));
    }
    for (uint8_t* const Call : Calls.OnSafeZoneTimerPauseChanged)
    {
        Hooks::RedirectCall(L"AFortSafeZoneIndicator::OnSafeZoneTimerPauseChanged", Call, reinterpret_cast<void*>(&OnSafeZoneTimerPauseChangedCall));
    }
    for (uint8_t* const Call : Calls.RequestFutureReplication)
    {
        Hooks::RedirectCall(L"AFortSafeZoneIndicator::RequestFutureReplication", Call, reinterpret_cast<void*>(&RequestFutureReplicationCall));
        bFutureReplicationRequested = true;
    }
#endif
}
