#include "pch.h"
#include "Engine/Engine.h"
#include "Delegates/Delegate.h"
#include "GameThread.h"
#include "HAL/ThreadHeartBeat.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "Packed.h"
#include "UObject/UObjectGlobals.h"

#if WITH_SERVER_CODE
// The map loads under way whose heartbeat suspension hasn't been given back (game thread only).
static int32_t LoadMapSuspensions = 0;

static void ResumeHeartBeatAfterLoadMap()
{
    if (LoadMapSuspensions > 0)
    {
        --LoadMapSuspensions;
        if (FThreadHeartBeat* HB = FThreadHeartBeat::GetNoInit())
        {
            HB->ResumeHeartBeat();
        }
    }
}

static void OnPreLoadMap(const FString& MapName)
{
    FThreadHeartBeat* HB = FThreadHeartBeat::GetNoInit();
    if (!HB)
    {
        return;
    }
    HB->SuspendHeartBeat();
    if (++LoadMapSuspensions == 1)
    {
        // LoadMap's FPostLoadMapCaller broadcasts PostLoadMapWithWorld on every way out, so the next tick finds none left.
        // Should one be missed, the detector must not stay off.
        GameThread::Enqueue([]
        {
            if (LoadMapSuspensions > 0)
            {
                Log::Warning(L"UEngine::LoadMap: {} loads ended without PostLoadMapWithWorld, the hang detector's heartbeat resumes now", LoadMapSuspensions);
            }
            while (LoadMapSuspensions > 0)
            {
                ResumeHeartBeatAfterLoadMap();
            }
        });
    }
}

static void OnPostLoadMapWithWorld(UWorld* World)
{
    ResumeHeartBeatAfterLoadMap();
}
#endif

void UEngine::SuspendHeartBeatDuringLoadMap()
{
#if WITH_SERVER_CODE
    // A match's travel takes the old island apart and loads the next in one frame. That took 20 s on 14.00 and over 30 s on
    // 14.10, most of it net mode queries (UWorld::InternalGetNetMode), and FThreadHeartBeat ended the server
    // (FHeartBeatThread, "Hang detected on GameThread"). Epic's LoadMap (21.40 0x152352320) suspends
    // FGameThreadHitchHeartBeatThreaded for the load, but not this detector.
    static bool bBound = false;
    if (bBound || !FThreadHeartBeat::IsAvailable())
    {
        return;
    }
    bBound = true;
    TMulticastDelegate<const FString&>* const PreLoadMap = FCoreUObjectDelegates::GetPreLoadMap();
    TMulticastDelegate<UWorld*>* const PostLoadMapWithWorld = FCoreUObjectDelegates::GetPostLoadMapWithWorld();
    // The resume first: without it nothing may suspend.
    if (PreLoadMap && PostLoadMapWithWorld && PostLoadMapWithWorld->AddStatic(&OnPostLoadMapWithWorld).IsValid() && PreLoadMap->AddStatic(&OnPreLoadMap).IsValid())
    {
        Log::Info(L"UEngine::LoadMap: the hang detector's heartbeat is suspended while a map loads");
    }
#endif
}

#if WITH_SERVER_CODE
static void OnNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString)
{
    // Without the connection's description at its end, which has the player's address: players share these logs.
    const int32_t Description = ErrorString.Find(L"RemoteAddr");
    const FString Reason = Description == -1 ? ErrorString : ErrorString.Left(Description);
    Log::Warning(L"Network Failure: type {} (ENetworkFailure, {} is ConnectionTimeout): {}", static_cast<int32_t>(FailureType), static_cast<int32_t>(ENetworkFailure::ConnectionTimeout), *Reason);
}
#endif

void UEngine::BindNetworkFailureLog()
{
#if WITH_SERVER_CODE
    // A connection that times out broadcasts ConnectionTimeout (UNetConnection::Tick, 15.00 0x4E9CF30, through slot 0x52); a client that
    // leaves by itself doesn't, so the log tells the two apart (#1244). From 15.00, where the event's offset was checked.
    static bool bBound = false;
    if (bBound || Packed::Changelist() < 14835335 || Natives::UEngine_NetworkFailureEvent <= 0 || !GEngine.operator->())
    {
        return;
    }
    bBound = true;
    reinterpret_cast<TMulticastDelegate<UWorld*, UNetDriver*, ENetworkFailure::Type, const FString&>*>(&GEngine->OnNetworkFailure())->AddStatic(&::OnNetworkFailure);
#endif
}

void FOnNetworkFailure::Broadcast(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString) const
{
    if (Natives::FOnNetworkFailure_Broadcast)
    {
        Natives::FOnNetworkFailure_Broadcast(const_cast<FOnNetworkFailure*>(this), World, NetDriver, FailureType, ErrorString);
        return;
    }
    // 5.0 (UE 4.21) inlines it everywhere: FOnNetworkFailure is a TMulticastDelegate<void(UWorld*, UNetDriver*,
    // ENetworkFailure::Type, const FString&)>, broadcast the engine's way.
    reinterpret_cast<const TMulticastDelegate<UWorld*, UNetDriver*, ENetworkFailure::Type, const FString&>*>(this)->Broadcast(World, NetDriver, FailureType, ErrorString);
}

void UEngine::BroadcastNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString)
{
    // 8.30 (CL-5793395) has Epic's out-of-line UEngine::BroadcastNetworkFailure (it logs, then broadcasts
    // NetworkFailureEvent); older builds inline it into a bare NetworkFailureEvent.Broadcast.
    if (Natives::UEngine_BroadcastNetworkFailure)
    {
        Natives::UEngine_BroadcastNetworkFailure(this, World, NetDriver, FailureType, ErrorString);
        return;
    }
    NetworkFailureEvent.Broadcast(World, NetDriver, FailureType, ErrorString);
}

bool UEngine::CreateNamedNetDriver(UWorld* InWorld, FName NetDriverName, FName NetDriverDefinition)
{
    return Natives::UEngine_CreateNamedNetDriver(this, InWorld, NetDriverName, NetDriverDefinition);
}

UNetDriver* UEngine::FindNamedNetDriver(const UWorld* InWorld, FName NetDriverName)
{
    return Natives::UEngine_FindNamedNetDriver(this, InWorld, NetDriverName);
}

float UEngine::GetMaxTickRate(float DeltaTime, bool bAllowFrameRateSmoothing) const
{
    return CallVirtual<float>(this, Natives::UEngine_GetMaxTickRateIndex, DeltaTime, bAllowFrameRateSmoothing);
}

void UEngine::Hook()
{
    for (uint8_t* Check : Sites::EngineInitDedicatedServerChecks)
    {
        Hooks::SkipBranch(L"UEngine::Init IsRunningDedicatedServer", Check);
    }

    if (Sites::MaxTickRateWait.SpinLoop)
    {
        const uint8_t AlwaysSleep[] = { 0x90, 0x90 };
        const uint8_t FullWait[] = { 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 };
        const uint8_t NoSpin[] = { 0xEB };
        const uint8_t NoSpinBack[] = { 0x90, 0x90 };
        Hooks::WriteBytes(L"UEngine::UpdateTimeAndHandleMaxTickRate IsRunningDedicatedServer", Sites::MaxTickRateWait.SleepThreshold, AlwaysSleep);
        Hooks::WriteBytes(L"UEngine::UpdateTimeAndHandleMaxTickRate IsRunningDedicatedServer", Sites::MaxTickRateWait.SleepSlack, FullWait);
        if (Sites::MaxTickRateWait.SpinLoop[0] == 0x72)
        {
            // 16.00 (0x10135A8) tests at the loop's end: jb back to its body.
            Hooks::WriteBytes(L"UEngine::UpdateTimeAndHandleMaxTickRate IsRunningDedicatedServer", Sites::MaxTickRateWait.SpinLoop, NoSpinBack);
        }
        else if (Sites::MaxTickRateWait.SpinLoop[0] == 0x0F)
        {
            // 16.20 (0xE75DCF) leaves the loop with jae rel32: nop; jmp rel32.
            const uint8_t AlwaysLeave[] = { 0x90, 0xE9 };
            Hooks::WriteBytes(L"UEngine::UpdateTimeAndHandleMaxTickRate IsRunningDedicatedServer", Sites::MaxTickRateWait.SpinLoop, AlwaysLeave);
        }
        else
        {
            Hooks::WriteBytes(L"UEngine::UpdateTimeAndHandleMaxTickRate IsRunningDedicatedServer", Sites::MaxTickRateWait.SpinLoop, NoSpin);
        }
    }
}
