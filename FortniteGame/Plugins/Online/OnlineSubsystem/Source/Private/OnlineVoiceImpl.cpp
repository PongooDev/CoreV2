#include "pch.h"
#include "OnlineVoiceImpl.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "OnlineSubsystemImpl.h"
#include "Packed.h"
#include "GameFramework/OnlineReplStructs.h"
#include "HAL/PlatformTime.h"

static bool (*InitOG)(FOnlineVoiceImpl* This) = nullptr;
static void* (*SerializeRemotePacketOG)(FOnlineVoiceImpl* This, void* OutPacket, void* Ar) = nullptr;
static void* (*GetLocalPacketOG)(FOnlineVoiceImpl* This, void* OutPacket, uint32_t LocalUserNum) = nullptr;
static void (*TickOG)(FOnlineVoiceImpl* This, float DeltaTime) = nullptr;
static TAtomic<int64_t> RemotePackets = 0;
static TAtomic<int64_t> LocalPacketRequests = 0;
static TAtomic<int64_t> LocalPackets = 0;
// The voice interface that started with a voice engine (the client's).
static FOnlineVoiceImpl* LocalVoice = nullptr;
// Whether Init ran through the hook. On a packed build it can run before the hook is in (TickHK).
static bool bInitSeen = false;
#if !UE_SERVER
static void* (*GetOnlineSubSystemOG)(void* VoiceEngine) = nullptr;
static bool (*RegisterLocalTalkerOG)(FOnlineVoiceImpl* This, uint32_t LocalUserNum) = nullptr;
// The subsystem whose voice interface is starting and the thread that starts it, while FOnlineVoiceImpl::Init runs.
static void* StartingSubsystem = nullptr;
static uint32_t StartingThread = 0;

// FVoiceEngineImpl::GetOnlineSubSystem (14.00 0xBE01A0, 11.31 0x8E96B0) returns the subsystem of GEngine's game world.
// FOnlineSubsystemMcp::Init (14.00 0xF47F40) starts voice before the engine and its world exist, so the voice engine's
// Init got none and failed without a word: nobody's microphone ever started. In the slot only while Init runs.
static void* GetOnlineSubSystemHK(void* VoiceEngine)
{
    void* const Subsystem = GetOnlineSubSystemOG(VoiceEngine);
    return Subsystem || GetCurrentThreadId() != StartingThread ? Subsystem : StartingSubsystem;
}

// FOnlineSessionMcp registers the local players at every session it creates or joins (1.7.2 0x3A20C30, 4.1 0x4E38D0,
// 7.40 0x656740, 14.00 0xF5FED0), and FOnlineVoiceImpl::RegisterLocalTalker (1.7.2 0x3928930, 14.00 0xBF71F0) runs
// StartNetworkedVoice first. The first time that fails, the device has no owner yet; with the player already registered
// (another session still there: only the last one's end unregisters, 1.7.2 0x39F7600) it starts the microphone, whatever
// the voice chat settings. Only the push to talk key and the open microphone setting may have it on
// (AFortPlayerController): it is stopped again at once, or, if one of them has it on, started for the new registration.
bool FOnlineVoiceImpl::RegisterLocalTalkerHK(FOnlineVoiceImpl* This, uint32_t LocalUserNum)
{
    const bool bRegistered = RegisterLocalTalkerOG(This, LocalUserNum);
    if (LocalUserNum == 0)
    {
        static bool bLogged = false;
        if (!bLogged)
        {
            bLogged = true;
            Log::Info(L"Voice chat: {}", bRegistered ? L"the recording device is ready" : L"the recording device could not be opened (Windows' default one; the game's log has LogVoiceCapture lines), so nobody hears this player");
        }
        using FNetworkedVoice = void (*)(FOnlineVoiceImpl*, uint8_t);
        const int32_t Index = bLocalPlayerSpeaking ? Natives::FOnlineVoiceImpl_StartNetworkedVoiceIndex : Natives::FOnlineVoiceImpl_StopNetworkedVoiceIndex;
        reinterpret_cast<FNetworkedVoice>(Natives::FOnlineVoiceImpl_VTable[Index])(This, 0);
    }
    return bRegistered;
}
#endif
namespace
{

    // TSharedPtr<FVoicePacket>: the object, then its reference controller.
    struct FSharedPacket
    {
        void* Object;
        void* ReferenceController;
    };
}

// A player shows as talking this long after their last voice packet. A talking player's client sends one with each
// net update while push to talk is held and the microphone records something, so the icon goes idle a moment after
// they let go (or, if the voice capture drops silence, between sentences).
static constexpr double TalkingHoldSeconds = 0.35;
// Client, on the game thread: when each remote player's voice last arrived, by unique id (lowercase: Vivox's talking
// updates matched the ids ignoring case), and when the microphone last recorded.
static TMap<FString, double> RemoteVoiceTimes;
static double LocalVoiceTime = -TalkingHoldSeconds;

static double Now()
{
    return FPlatformTime::Seconds();
}

// FUniqueNetId's IsValid and ToString slots come from the Battle Royale lobby's finder (Finder::ResolveAthenaMenuHero).
static bool CanReadIds()
{
    return Natives::FUniqueNetId_IsValidIndex >= 0 && Natives::FUniqueNetId_ToStringIndex >= 0;
}

static FString TalkerKey(const FUniqueNetId& Id)
{
    return Id.ToString().ToLower();
}

void FOnlineVoiceImpl::Hook()
{
    // Packed builds swap these slots as soon as the stub hands over, and a second swap would make Init call itself.
    static bool bHooked = false;
    if (bHooked || !Finder::ResolveOnlineVoice())
    {
        return;
    }
    bHooked = true;
#if !UE_SERVER
    // Here and not in InitHK: Init runs on the engine's thread, and the finders are this thread's.
    Finder::ResolveVoiceEngineSubsystem();
#endif
    Hooks::SwapVTable(L"FOnlineVoiceImpl::Init", Natives::FOnlineVoiceImpl_VTable, Natives::FOnlineVoiceImpl_InitIndex, reinterpret_cast<void*>(&InitHK), reinterpret_cast<void**>(&InitOG));
    Hooks::SwapVTable(L"FOnlineVoiceImpl::SerializeRemotePacket", Natives::FOnlineVoiceImpl_VTable, Natives::FOnlineVoiceImpl_SerializeRemotePacketIndex, reinterpret_cast<void*>(&SerializeRemotePacketHK), reinterpret_cast<void**>(&SerializeRemotePacketOG));
    if (Natives::FOnlineVoiceImpl_GetLocalPacketIndex >= 0)
    {
        Hooks::SwapVTable(L"FOnlineVoiceImpl::GetLocalPacket", Natives::FOnlineVoiceImpl_VTable, Natives::FOnlineVoiceImpl_GetLocalPacketIndex, reinterpret_cast<void*>(&GetLocalPacketHK), reinterpret_cast<void**>(&GetLocalPacketOG));
    }
#if !UE_SERVER
    if (Natives::FOnlineVoiceImpl_TickIndex >= 0)
    {
        Hooks::SwapVTable(L"FOnlineVoiceImpl::Tick", Natives::FOnlineVoiceImpl_VTable, Natives::FOnlineVoiceImpl_TickIndex, reinterpret_cast<void*>(&TickHK), reinterpret_cast<void**>(&TickOG));
    }
    if (Natives::FOnlineVoiceImpl_StopNetworkedVoiceIndex >= 0)
    {
        Hooks::SwapVTable(L"FOnlineVoiceImpl::RegisterLocalTalker", Natives::FOnlineVoiceImpl_VTable, Natives::FOnlineVoiceImpl_RegisterLocalTalkerIndex, reinterpret_cast<void*>(&RegisterLocalTalkerHK), reinterpret_cast<void**>(&RegisterLocalTalkerOG));
    }
#endif
}

bool FOnlineVoiceImpl::InitHK(FOnlineVoiceImpl* This)
{
    // A server (dedicated: Core's IsDedicated) only forwards voice and succeeds without a voice engine; a client needs the
    // voice module's capture and Opus encoder ([Voice] bEnabled, a recording device).
    if (void (*Callback)() = BeforeInit.Exchange(nullptr))
    {
        Callback();
    }
#if UE_SERVER
    // Packed builds: the subsystem asks IsDedicated in its own Init before it makes this interface, which runs the server
    // config merge (FOnlineSubsystemImpl::BeforeFirstDedicatedCheck). 13.00 can ask before either thread swapped the
    // slots; Init (+0x1116900) then reads [OnlineSubsystem] bHasVoiceEnabled live from GConfig, false without the merge,
    // and returns before its own IsDedicated call (the subsystem's vtable +0x118). So the slots go in now, and a merge no
    // ask has run yet goes in before Init reads the switch: Init's IsDedicated call, through the swapped slot, then
    // records the subsystem (FFortMcpConfig). Where Core won the race (12.61 and before) the merge has already run.
    if (Packed::IsPacked())
    {
        if (FOnlineSubsystemImpl::HookVTablesOnce())
        {
            Log::Info(L"Voice chat: the online subsystem started its voice interface before Core had swapped IsDedicated, swapped now");
        }
        if (FOnlineSubsystemImpl::RunBeforeFirstDedicatedCheck())
        {
            Log::Info(L"Server config: the online subsystem asked whether it is dedicated before Core's hook, merged as it starts its voice interface");
        }
    }
#endif
#if !UE_SERVER
    const bool bAsksSubsystem = !GetOnlineSubSystemOG && Natives::FVoiceEngineImpl_VTable;
    if (bAsksSubsystem)
    {
        StartingSubsystem = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(This) + Natives::FOnlineVoiceImpl_OnlineSubsystemOffset);
        StartingThread = GetCurrentThreadId();
        Hooks::SwapVTable(L"FVoiceEngineImpl::GetOnlineSubSystem", Natives::FVoiceEngineImpl_VTable, Natives::FVoiceEngineImpl_GetOnlineSubSystemIndex, reinterpret_cast<void*>(&GetOnlineSubSystemHK), reinterpret_cast<void**>(&GetOnlineSubSystemOG));
    }
#endif
    const bool bReady = InitOG(This);
#if !UE_SERVER
    if (bAsksSubsystem && GetOnlineSubSystemOG)
    {
        Hooks::SwapVTable(L"FVoiceEngineImpl::GetOnlineSubSystem (put back)", Natives::FVoiceEngineImpl_VTable, Natives::FVoiceEngineImpl_GetOnlineSubSystemIndex, reinterpret_cast<void*>(GetOnlineSubSystemOG));
        GetOnlineSubSystemOG = nullptr;
    }
    StartingSubsystem = nullptr;
#endif
    bInitSeen = true;
    if (bReady)
    {
        LocalVoice = This;
        Log::Info(L"Voice chat: voice interface ready");
    }
    else
    {
        Log::Warning(L"Voice chat: voice interface failed to start, so there is no voice chat (a LogVoice line in the game's log says why, if the engine knows)");
    }
    return bReady;
}

void* FOnlineVoiceImpl::SerializeRemotePacketHK(FOnlineVoiceImpl* This, void* OutPacket, void* Ar)
{
    void* Result = SerializeRemotePacketOG(This, OutPacket, Ar);
    void* const Packet = static_cast<FSharedPacket*>(OutPacket)->Object;
    if (Packet)
    {
        const int64_t Count = ++RemotePackets;
        if (Count == 1 || Count % 500 == 0)
        {
            Log::Info(L"Voice chat: {} voice packets received", Count);
        }
    }
#if !UE_SERVER
    // The packet carries its talker's unique id, which the server forwards unchanged.
    if (Packet && Natives::FVoicePacket_GetSenderIndex >= 0 && CanReadIds())
    {
        TSharedPtr<const FUniqueNetId> Sender;
        CallVirtual<void*>(Packet, Natives::FVoicePacket_GetSenderIndex, &Sender);
        if (Sender.IsValid() && Sender->IsValid())
        {
            const FString Talker = TalkerKey(*Sender);
            const bool bFirst = !RemoteVoiceTimes.Contains(Talker);
            RemoteVoiceTimes.Add(Talker, Now());
            if (bFirst)
            {
                Log::Info(L"Voice chat: voice from {} received", *Talker);
            }
        }
    }
#endif
    return Result;
}

void* FOnlineVoiceImpl::GetLocalPacketHK(FOnlineVoiceImpl* This, void* OutPacket, uint32_t LocalUserNum)
{
    // The client's net driver takes the microphone's packets from here every frame to send to the server: no requests
    // means it never asks (no voice channel, or no local talkers), requests without packets mean the microphone records
    // nothing.
    void* Result = GetLocalPacketOG(This, OutPacket, LocalUserNum);
    const int64_t Requests = ++LocalPacketRequests;
    if (Requests == 1)
    {
        Log::Info(L"Voice chat: the game asks for the microphone's voice packets");
    }
    if (static_cast<FSharedPacket*>(OutPacket)->Object)
    {
        LocalVoiceTime = Now();
        const int64_t Count = ++LocalPackets;
        if (Count == 1 || Count % 500 == 0)
        {
            Log::Info(L"Voice chat: {} voice packets recorded to send", Count);
        }
    }
    return Result;
}

void FOnlineVoiceImpl::RegisterLocalTalker(uint32_t LocalUserNum)
{
    // Starting the microphone (FVoiceEngineImpl::StartLocalVoiceProcessing, 1.7.2 0x392D1F0) fails with "Device is
    // currently owned by another user" until the player is registered as a local talker, which the session interface
    // does when it creates or joins a session; Battle Royale's matchmaking never did, so pressing push to talk sent
    // nothing (Core-Backend #54: "talking" on both clients, no voice packets on the server). Registering an already
    // registered talker does nothing. Not only once: the end of the last session unregisters them (RegisterLocalTalkerHK).
    if (!LocalVoice || Natives::FOnlineVoiceImpl_RegisterLocalTalkerIndex < 0)
    {
        return;
    }
    // The function is taken from the vtable Core resolved (Natives::FOnlineVoiceImpl_VTable, which starts at Init), not
    // from the object's own vtable pointer with Core's index. Where Init is the vtable's first slot (1.7.2, the build
    // voice chat was made on) the two are the same function. From 7.00 (UE 4.22) the vtable has three slots before Init
    // (0x38F4AD8: Init at +0x18, the scalar deleting destructor right after it at +0x20), so Core's index 4 read through
    // the object's pointer was the destructor (0x426310), with LocalUserNum 0 as its "don't free" flag: the voice
    // interface was destroyed in place, its vtable pointer back to IOnlineVoice's. The engine's next voice call,
    // ToggleSpeaking's StartNetworkedVoice (UOnlineEngineInterfaceImpl 0x44EAC0, slot 5 of the real vtable), then hit a
    // pure virtual function (Core-Backend #375: the client crashed as Core opened the microphone).
    void** const ObjectVTable = *reinterpret_cast<void***>(LocalVoice);
    void** const VoiceVTable = Natives::FOnlineVoiceImpl_VTable;
    // A voice interface Core can call is still an FOnlineVoiceImpl: its vtable pointer is at or a few slots before the
    // one Core resolved. Anything else (one the engine has destroyed) is left alone.
    if (!VoiceVTable || ObjectVTable > VoiceVTable || VoiceVTable - ObjectVTable > 8)
    {
        Log::Warning(L"Voice chat: the voice interface isn't the one Core knows (its vtable 0x{:X}), so the local talker isn't registered",
            reinterpret_cast<uintptr_t>(ObjectVTable) - Finder::ImageBase());
        return;
    }
    using FRegisterLocalTalker = bool (*)(FOnlineVoiceImpl*, uint32_t);
    const bool bRegistered = reinterpret_cast<FRegisterLocalTalker>(VoiceVTable[Natives::FOnlineVoiceImpl_RegisterLocalTalkerIndex])(LocalVoice, LocalUserNum);
    static TOptional<bool> Logged;
    if (!Logged.IsSet() || Logged.GetValue() != bRegistered)
    {
        Logged = bRegistered;
        Log::Info(L"Voice chat: local talker {} {}", LocalUserNum, bRegistered ? L"registered" : L"failed to register (no voice engine, or no account id yet)");
    }
}

void FOnlineVoiceImpl::TickHK(FOnlineVoiceImpl* This, float DeltaTime)
{
    TickOG(This, DeltaTime);
    static bool bTicked = false;
    if (!bTicked)
    {
        bTicked = true;
        Log::Info(L"Voice chat: voice interface ticking");
    }
    // Only a voice interface whose Init succeeded is kept and ticked. On a packed build Core's finders can still be
    // running when the engine starts it, so Init may come before its slot is swapped: take the interface from here then.
    if (!LocalVoice && !bInitSeen)
    {
        LocalVoice = This;
        Log::Info(L"Voice chat: voice interface ready (started before Core's hook)");
    }
    if (OnTick)
    {
        OnTick();
    }
}

bool FOnlineVoiceImpl::IsRemotePlayerTalking(const FUniqueNetIdRepl& PlayerId)
{
    // The engine's own talking state (FOnlineVoiceImpl's RemoteTalkers, OnPlayerTalkingStateChanged) covers only talkers
    // registered with RegisterRemoteTalker (1.7.2 0x39294E0), which the session interface does for its sessions'
    // players when there is a session; Battle Royale's HUD never read it anyway (Vivox set its talking state). The
    // packets' arrival times stand in for it.
    if (RemoteVoiceTimes.Num() == 0 || !CanReadIds() || !PlayerId.IsValid())
    {
        return false;
    }
    const double* Found = RemoteVoiceTimes.Find(TalkerKey(*PlayerId));
    return Found && Now() - *Found < TalkingHoldSeconds;
}

bool FOnlineVoiceImpl::IsLocalPlayerTalking()
{
    return Now() - LocalVoiceTime < TalkingHoldSeconds;
}
