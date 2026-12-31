#include "pch.h"
#include "HttpRedirect.h"
#include "Configuration.h"
#include "Finder.h"
#include "Hooks.h"
#include "Log.h"
#include "Interfaces/IHttpRequest.h"

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <string>
#include <string_view>

static constexpr int32_t SetURLSlot = 10;
static constexpr int32_t SetContentSlot = 11;
static constexpr int32_t ProcessRequestSlot = 15;
static constexpr int32_t RequestSlots = 23;
// 7.00 (CL-4629139) has UE 4.22's request payloads: IHttpRequest gained SetContentAsStreamedFile and
// SetContentFromStream after SetContentAsString, so ProcessRequest is slot 17 while SetURL stays slot 10, and
// SetContent builds an FRequestPayloadInMemory instead of assigning the content array. IHttpBase's GetContentLength
// and GetContent forward to that payload.
static constexpr int32_t PayloadProcessRequestSlot = 17;
static constexpr int32_t PayloadRequestSlots = 25;
static constexpr int32_t GetContentLengthSlot = 5;
static constexpr int32_t GetContentSlot = 6;
namespace
{

    using FSetURL = void (*)(IHttpRequest*, const FString&);
}

static FSetURL CurlSetURLOG = nullptr;
static FSetURL WinInetSetURLOG = nullptr;

static bool IsMemberAssign(const void* Function)
{
    const auto* Code = static_cast<const uint8_t*>(Function);
    return Code[0] == 0x48 && Code[2] == 0xC1 && ((Code[1] == 0x83 && Code[4] == 0xE9) || (Code[1] == 0x81 && Code[7] == 0xE9));
}

// The payload member a getter forwards to: mov rcx, [rcx+Payload]; mov rax, [rcx]; jmp [rax+disp8]. 0 if it doesn't.
static int32_t ForwardedPayload(const void* Function)
{
    const auto* Code = static_cast<const uint8_t*>(Function);
    const bool bForwards = Code[0] == 0x48 && Code[1] == 0x8B && Code[2] == 0x89 && Code[7] == 0x48 && Code[8] == 0x8B && Code[9] == 0x01 &&
        Code[10] == 0x48 && Code[11] == 0xFF && Code[12] == 0x60;
    if (bForwards)
    {
        return *reinterpret_cast<const int32_t*>(Code + 3);
    }
    // 8.30 (CL-5793395) tests the payload for null first: GetContentLength (0x2400B40) is mov rcx, [rcx+98h]; test
    // rcx, rcx; jz; mov rax, [rcx]; jmp [rax+8], and GetContent (0x2400890) loads it the same way from rbx after its
    // empty array's static init.
    for (int32_t Offset = 0; Offset < 0x40; ++Offset)
    {
        const uint8_t* At = Code + Offset;
        if (At[0] == 0x48 && At[1] == 0x8B && (At[2] == 0x89 || At[2] == 0x8B) && At[7] == 0x48 && At[8] == 0x85 && At[9] == 0xC9 && At[10] == 0x74 &&
            At[12] == 0x48 && At[13] == 0x8B && At[14] == 0x01)
        {
            return *reinterpret_cast<const int32_t*>(At + 3);
        }
    }
    return 0;
}

static void** RequestVTable(const wchar_t* ProcessRequestText)
{
    const std::vector<uintptr_t> Refs = Finder::StringRefs(ProcessRequestText);
    const uintptr_t ProcessRequest = Refs.size() == 1 ? Finder::FunctionStart(Refs.front()) : 0;
    void** VTable = Finder::VTableContaining(ProcessRequest, ProcessRequestSlot, RequestSlots);
    if (VTable && IsMemberAssign(VTable[SetContentSlot]))
    {
        return VTable;
    }
    if (void** PayloadVTable = Finder::VTableContaining(ProcessRequest, PayloadProcessRequestSlot, PayloadRequestSlots))
    {
        const int32_t Payload = ForwardedPayload(PayloadVTable[GetContentLengthSlot]);
        if (Payload && ForwardedPayload(PayloadVTable[GetContentSlot]) == Payload)
        {
            Log::Info(L"Redirect: the request vtable at 0x{:X} has UE 4.22's payload layout (content at +0x{:X}, ProcessRequest slot {})",
                reinterpret_cast<uintptr_t>(PayloadVTable), Payload, PayloadProcessRequestSlot);
            return PayloadVTable;
        }
    }
    if (VTable)
    {
        Log::Error(L"Redirect: the request vtable at 0x{:X} does not have the IHttpRequest layout", reinterpret_cast<uintptr_t>(VTable));
    }
    return nullptr;
}

static bool IsEpicHost(std::wstring Host)
{
    std::transform(Host.begin(), Host.end(), Host.begin(), [](wchar_t Character) { return static_cast<wchar_t>(std::towlower(Character)); });
    for (const std::wstring_view Domain : { L"epicgames.com", L"epicgames.net" })
    {
        if (Host == Domain || (Host.size() > Domain.size() && Host.ends_with(Domain) && Host[Host.size() - Domain.size() - 1] == L'.'))
        {
            return true;
        }
    }
    return false;
}

static std::wstring RedirectedURL(const std::wstring& URL)
{
    const size_t Scheme = URL.find(L"://");
    if (Scheme == std::wstring::npos)
    {
        return {};
    }

    const size_t HostStart = Scheme + 3;
    const size_t PathStart = URL.find_first_of(L"/?#", HostStart);
    std::wstring Host = URL.substr(HostStart, PathStart == std::wstring::npos ? std::wstring::npos : PathStart - HostStart);
    if (const size_t User = Host.rfind(L'@'); User != std::wstring::npos)
    {
        Host.erase(0, User + 1);
    }
    if (const size_t Port = Host.find(L':'); Port != std::wstring::npos)
    {
        Host.erase(Port);
    }

    if (!IsEpicHost(Host))
    {
        return {};
    }
    return Configuration::Get().Backend + (PathStart == std::wstring::npos ? std::wstring(L"/") : URL.substr(PathStart));
}

// The car radio (13.40 on) and Party Royale's screens. UFortStreamMediaSource::GetExpandedBlastURL asks Epic's video CDN for a
// stream's master.blurl over http:// up to 14.00 (CL-14211474, 0x25A5EE0), which reaches the backend through the -httpproxy, and
// Core-Backend names playlists there that the build's player can read (services/content/radiostations.js). 14.10 (CL-14312695,
// 0x26585A0) and 14.20 (CL-14354056, 0x26BB0D0) ask over https://: the proxy only tunnels that, so the client gets Epic's own answer of
// today, MPEG-DASH, and every station ends with "Unsupported stream MIME type" (Core-Backend #587). So the request
// is http:// again, as 14.00's. Only a build with the radio, whose client has the proxy: the CDN refuses plain http.
static std::wstring ProxiedStreamURL(const std::wstring& URL)
{
    static constexpr std::wstring_view Secure = L"https://fortnite-vod.akamaized.net/";
    if (!URL.starts_with(Secure) || !(URL.ends_with(L".blurl") || URL.ends_with(L"/master.json")))
    {
        return {};
    }
    static const bool bProxied = []
    {
        static constexpr wchar_t Radio[] = L"StreamingRadioPlayerComponent";
        std::wstring CommandLine = GetCommandLineW();
        std::transform(CommandLine.begin(), CommandLine.end(), CommandLine.begin(), [](wchar_t Character) { return static_cast<wchar_t>(std::towlower(Character)); });
        return CommandLine.find(L"-httpproxy=") != std::wstring::npos && Finder::FindReadOnly(Radio, sizeof(Radio) - sizeof(wchar_t)) != 0;
    }();
    return bProxied ? L"http" + URL.substr(5) : std::wstring{};
}

// A URL as the log has it: the session a sessions/kill request ends and the values of its query's keys, tokens and codes
// are left out.
static std::wstring DescribeURL(std::wstring URL)
{
    static constexpr std::wstring_view LeftOut = L"***";
    static constexpr std::wstring_view KillPath = L"/sessions/kill/";
    if (const size_t Kill = URL.find(KillPath); Kill != std::wstring::npos)
    {
        const size_t Begin = Kill + KillPath.size();
        const size_t End = std::min(URL.find_first_of(L"/?#", Begin), URL.size());
        URL.replace(Begin, End - Begin, LeftOut);
    }
    for (size_t Begin = URL.find(L'?'); Begin != std::wstring::npos && ++Begin < URL.size();)
    {
        size_t End = std::min(URL.find(L'&', Begin), URL.size());
        const size_t Equals = URL.find(L'=', Begin);
        if (Equals < End)
        {
            std::wstring Name = URL.substr(Begin, Equals - Begin);
            std::transform(Name.begin(), Name.end(), Name.begin(), [](wchar_t Character) { return static_cast<wchar_t>(std::towlower(Character)); });
            for (const std::wstring_view Word : { L"key", L"token", L"code", L"secret", L"password" })
            {
                if (Name.find(Word) != std::wstring::npos)
                {
                    URL.replace(Equals + 1, End - Equals - 1, LeftOut);
                    End = Equals + 1 + LeftOut.size();
                    break;
                }
            }
        }
        Begin = End < URL.size() ? End : std::wstring::npos;
    }
    return URL;
}

template <FSetURL* Original>
static void SetURL(IHttpRequest* Request, const FString& URL)
{
    std::wstring Target = RedirectedURL(URL.ToStdString());
    if (Target.empty())
    {
        Target = ProxiedStreamURL(URL.ToStdString());
    }
    if (Target.empty())
    {
        (*Original)(Request, URL);
        return;
    }

    Log::Info(L"Redirect: {} -> {}", DescribeURL(URL.ToStdString()), DescribeURL(Target));
    (*Original)(Request, FString(Target));
}

// 12.50 (CL-13137020, UE 4.25) moved the libcurl text out of FCurlHttpRequest::ProcessRequest into
// FCurlHttpThread::StartThreadedRequest (0x38821D0), and SetURL (0x3880370, slot 10 of 0x66D9F60) now warns when the
// request is in flight, so the request's vtable slot is taken from SetURL's own warning.
static void** SetURLSlotByText(const wchar_t* SetURLText)
{
    const std::vector<uintptr_t> Refs = SetURLText ? Finder::StringRefs(SetURLText) : std::vector<uintptr_t>{};
    const uintptr_t SetURL = Refs.size() == 1 ? Finder::FunctionStart(Refs.front()) : 0;
    const std::vector<void**> Slots = SetURL ? Finder::ReadOnlySlotsHolding(SetURL) : std::vector<void**>{};
    return Slots.size() == 1 ? Slots.front() : nullptr;
}

static bool HookRequest(const wchar_t* Name, const wchar_t* ProcessRequestText, FSetURL* Original, FSetURL Replacement, const wchar_t* SetURLText = nullptr)
{
    if (void** VTable = RequestVTable(ProcessRequestText))
    {
        return Hooks::SwapVTable(Name, VTable, SetURLSlot, reinterpret_cast<void*>(Replacement), reinterpret_cast<void**>(Original));
    }
    if (void** Slot = SetURLSlotByText(SetURLText))
    {
        Log::Info(L"Redirect: {} found by its in-flight warning (slot at 0x{:X})", Name, reinterpret_cast<uintptr_t>(Slot) - Finder::ImageBase());
        return Hooks::SwapVTable(Name, Slot, 0, reinterpret_cast<void*>(Replacement), reinterpret_cast<void**>(Original));
    }
    return Hooks::SwapVTable(Name, nullptr, SetURLSlot, reinterpret_cast<void*>(Replacement), reinterpret_cast<void**>(Original));
}
namespace
{

    // 1.1 and 1.2: CreateWebSocket(Url, Protocols). 1.7.2: CreateWebSocket(Url, Protocol, UpgradeHeaders) and
    // CreateWebSocket(Url, Protocols, UpgradeHeaders). The fifth (stack) argument is passed through; 1.1 and 1.2 never
    // read it.
    using FCreateWebSocket = void* (*)(void* Module, void* OutWebSocket, const FString& Url, const void* Protocols, const void* UpgradeHeaders);
}

static FCreateWebSocket CreateWebSocketOG[2] = {};

template <int32_t Index>
static void* CreateWebSocketHK(void* Module, void* OutWebSocket, const FString& Url, const void* Protocols, const void* UpgradeHeaders)
{
    std::wstring Target = RedirectedURL(Url.ToStdString());
    if (Target.empty())
    {
        return CreateWebSocketOG[Index](Module, OutWebSocket, Url, Protocols, UpgradeHeaders);
    }
    if (Target.starts_with(L"https://"))
    {
        Target.replace(0, 5, L"wss");
    }
    else if (Target.starts_with(L"http://"))
    {
        Target.replace(0, 4, L"ws");
    }

    Log::Info(L"Redirect: {} -> {}", DescribeURL(Url.ToStdString()), DescribeURL(Target));
    return CreateWebSocketOG[Index](Module, OutWebSocket, FString(Target), Protocols, UpgradeHeaders);
}

// A CreateWebSocket body: mov rcx, [reg+8] (the module's WebSocketsManager), then call [reg+10h] (its
// CreateWebSocket), within the first 0x80 bytes.
// 12.50 (CL-13137020, UE 4.25) keeps the manager at +20h and first copies the protocols and tracks the new socket:
// FWebSocketsModule::CreateWebSocket (slot 9, 0x4815180) reads mov rcx, [r12+20h] and calls [r10+10h] at 0x4815336, and
// slot 8 (0x4815460) reaches it through the vtable ([r10+48h]). bWide takes any small member and the whole body.
static bool ForwardsToManager(uintptr_t Function, bool bWide = false)
{
    const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
    bool bManager = false;
    for (uintptr_t Site = Function; End && Site + 4 <= End && Site < Function + (bWide ? 0x400 : 0x80); ++Site)
    {
        const auto* Code = reinterpret_cast<const uint8_t*>(Site);
        bManager |= Code[0] == 0x48 && Code[1] == 0x8B && (Code[2] & 0xF8) == 0x48 && (Code[2] & 0x07) != 0x04 && Code[3] == 0x08;
        if (bWide && Site + 5 <= End && (Code[0] & 0xFE) == 0x48 && Code[1] == 0x8B && (Code[2] & 0xF8) == 0x48)
        {
            const uint8_t Member = (Code[2] & 0x07) != 0x04 ? Code[3] : (Code[0] == 0x49 && Code[3] == 0x24 ? Code[4] : 0);
            bManager |= Member >= 0x08 && Member < 0x80 && (Member & 0x07) == 0;
        }
        if (bManager && Code[0] == 0xFF && (Code[1] & 0xF8) == 0x50 && (Code[1] & 0x07) != 0x04 && Code[2] == 0x10)
        {
            return true;
        }
    }
    return false;
}

// FWebSocketsModule::CreateWebSocket, from the two functions that name the v12.stomp subprotocol. On 1.1 and 1.2 it
// is non-virtual, called directly by FStompClient's constructor. On 1.7.2 the STOMP and matchmaking clients reach
// two virtuals (slots 8 and 9) through the module's vtable, taken from FStompModule::StartupModule's (slot 1): the
// module singleton is still null when Redirect hooks.
static std::vector<uintptr_t> FindCreateWebSockets()
{
    std::vector<uintptr_t> Found;
    const auto Add = [&Found](uintptr_t Function)
    {
        if (std::find(Found.begin(), Found.end(), Function) == Found.end())
        {
            Found.push_back(Function);
        }
    };
    for (const uintptr_t Ref : Finder::StringRefs(L"v12.stomp"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        const uintptr_t End = Function ? Finder::FunctionEnd(Function) : 0;
        if (void** Module = End ? Finder::VTableContaining(Function, 1, 8) : nullptr)
        {
            for (int32_t Slot = 8; Slot < 12; ++Slot)
            {
                const uintptr_t Entry = reinterpret_cast<uintptr_t>(Module[Slot]);
                if (Entry < Finder::TextBegin() || Entry >= Finder::TextEnd())
                {
                    break;
                }
                if (ForwardsToManager(Entry))
                {
                    Add(Entry);
                }
            }
            for (int32_t Slot = 8; Found.empty() && Slot < 12; ++Slot)
            {
                const uintptr_t Entry = reinterpret_cast<uintptr_t>(Module[Slot]);
                if (Entry < Finder::TextBegin() || Entry >= Finder::TextEnd())
                {
                    break;
                }
                if (ForwardsToManager(Entry, true))
                {
                    Add(Entry);
                }
            }
            continue;
        }
        for (const auto& [Call, Target] : End ? Finder::DirectCalls(Function, End) : std::vector<std::pair<uintptr_t, uintptr_t>>{})
        {
            if (ForwardsToManager(Target))
            {
                Add(Target);
            }
        }
    }
    return Found;
}
namespace
{

    // 6.00 (CL-4395664 0x2B33390) has FLwsWebSocketsManager::InitWebSockets give libwebsockets FHttpModule's proxy
    // (lws_context_creation_info::http_proxy_address, from -httpproxy), which 5.41's (0x2ACF7F0) doesn't. Every WebSocket
    // then opens with "CONNECT host:port" to the backend the launcher names as the proxy, and the backend takes a CONNECT
    // for a TLS tunnel to an Epic https host, so the plain ws:// matchmaking connection failed on the client
    // (Core-Backend #327: "Connecting to matchmaking service", FailedToConnectToMMS) and on the server
    // (HandleWebSocketConnectionError, then AFortGameSessionDedicated::Restart reloads the map). Redirect points the
    // WebSockets at the backend itself, as on every build before 6.00, so the manager initialises with the HTTP module's
    // proxy address empty and the address goes back afterwards for libcurl.
    using FInitWebSockets = uintptr_t (*)(void* Manager, const void* Protocols);
    using FGetHttpModule = uint8_t* (*)();
}

static FInitWebSockets InitWebSocketsOG = nullptr;
static FGetHttpModule GetHttpModule = nullptr;
static int32_t HttpProxyAddressOffset = -1;

static uintptr_t InitWebSocketsHK(void* Manager, const void* Protocols)
{
    // FHttpModule::HttpProxyAddress, an FString (data, count, capacity): empty while libwebsockets reads it.
    uint8_t* const ProxyAddress = GetHttpModule() + HttpProxyAddressOffset;
    uint8_t Saved[16];
    std::memcpy(Saved, ProxyAddress, sizeof(Saved));
    std::memset(ProxyAddress, 0, sizeof(Saved));
    const uintptr_t Result = InitWebSocketsOG(Manager, Protocols);
    std::memcpy(ProxyAddress, Saved, sizeof(Saved));
    Log::Info(L"Redirect: libwebsockets started without the HTTP proxy, so WebSockets go straight to their host");
    return Result;
}

// In InitWebSockets: the call to FHttpModule::Get, then the proxy address's test, `cmp dword ptr [rax+Count], 1; jle`,
// and its read, `mov r64, [rax+Data]` with Count = Data + 8 (6.00 0x2B33697: call 0x1F1DE20 ... cmp [rax+50h], 1;
// jle; mov rdx, [rax+48h]).
static void HookWebSocketsProxy()
{
    uintptr_t Init = 0;
    // 16.00 (CL-15685441, 0x1413690) has that log in a cold piece of its own (0x5F9D3CC), so the thread it starts names it.
    for (const uintptr_t Ref : Finder::StringRefs(Finder::HasColdPieces() ? L"LibwebsocketsThread" : L"Failed to initialize libwebsockets"))
    {
        const uintptr_t Function = Finder::FunctionStart(Ref);
        Init = !Init || Init == Function ? Function : static_cast<uintptr_t>(-1);
    }
    const uintptr_t End = Init && Init != static_cast<uintptr_t>(-1) ? Finder::FunctionEnd(Init) : 0;
    uintptr_t Get = 0;
    int32_t Offset = -1;
    // 7.00 (CL-4629139, UE 4.22) has a bigger FHttpModule, so both take 4-byte displacements: cmp dword ptr [rax+0A0h], 1;
    // jle; mov rdx, [rax+98h] (83 B8 A0 00 00 00 01 7E 25 48 8B 90 98 00 00 00, 0x2CC19BB in 0x2CC16A0).
    const auto ProxyRead = [](const uint8_t* Code) -> int32_t
    {
        if (Code[0] == 0x83 && Code[1] == 0x78 && Code[3] == 0x01 && Code[4] == 0x7E && Code[6] == 0x48 && Code[7] == 0x8B
            && (Code[8] & 0xC7) == 0x40 && Code[9] + 8 == Code[2])
        {
            return Code[9];
        }
        const int32_t Count = *reinterpret_cast<const int32_t*>(Code + 2);
        const int32_t Data = *reinterpret_cast<const int32_t*>(Code + 12);
        if (Code[0] == 0x83 && Code[1] == 0xB8 && Code[6] == 0x01 && Code[7] == 0x7E && Code[9] == 0x48 && Code[10] == 0x8B
            && (Code[11] & 0xC7) == 0x80 && Data + 8 == Count && Data > 0 && Data < 0x1000)
        {
            return Data;
        }
        // 16.00: cmp dword ptr [rax+0A0h], 1; jg to a cold piece (0x2FEC558), which reads the address: mov r64, [rax+98h].
        if (Finder::HasColdPieces() && Code[0] == 0x83 && Code[1] == 0xB8 && Code[6] == 0x01 && Code[7] == 0x0F && Code[8] == 0x8F)
        {
            const auto* Cold = reinterpret_cast<const uint8_t*>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Code) + 7, 2, 6));
            const int32_t ColdData = *reinterpret_cast<const int32_t*>(Cold + 3);
            if ((Cold[0] & 0xFB) == 0x48 && Cold[1] == 0x8B && (Cold[2] & 0xC7) == 0x80 && ColdData + 8 == Count && ColdData > 0 && ColdData < 0x1000)
            {
                return ColdData;
            }
        }
        return -1;
    };
    for (uintptr_t Site = Init; End && Site + 16 <= End && Offset < 0; ++Site)
    {
        const auto* Code = reinterpret_cast<const uint8_t*>(Site);
        const int32_t Data = ProxyRead(Code);
        if (Data < 0)
        {
            continue;
        }
        for (uintptr_t Call = Site - 5; Call >= Init && Call + 0x30 > Site; --Call)
        {
            const uintptr_t Target = *reinterpret_cast<const uint8_t*>(Call) == 0xE8 ? Finder::RelativeTarget(Call, 1, 5) : 0;
            if (Target >= Finder::TextBegin() && Target < Finder::TextEnd() && Finder::FunctionStart(Target) == Target)
            {
                Get = Target;
                Offset = Data;
                break;
            }
        }
    }
    if (!Get)
    {
        // Before 6.00 the manager never reads the HTTP proxy.
        return;
    }
    const std::vector<void**> Slots = Finder::ReadOnlySlotsHolding(Init);
    if (Slots.size() != 1)
    {
        Log::Error(L"Redirect: FLwsWebSocketsManager::InitWebSockets (0x{:X}) is in {} vtable slots, WebSockets keep the HTTP proxy", Init - Finder::ImageBase(), Slots.size());
        return;
    }
    GetHttpModule = reinterpret_cast<FGetHttpModule>(Get);
    HttpProxyAddressOffset = Offset;
    Log::Info(L"Redirect: FLwsWebSocketsManager::InitWebSockets 0x{:X} gives libwebsockets the HTTP proxy (FHttpModule::Get 0x{:X}, HttpProxyAddress +0x{:X})",
        Init - Finder::ImageBase(), Get - Finder::ImageBase(), Offset);
    Hooks::SwapVTable(L"FLwsWebSocketsManager::InitWebSockets", Slots.front(), 0, reinterpret_cast<void*>(&InitWebSocketsHK), reinterpret_cast<void**>(&InitWebSocketsOG));
}

bool HttpRedirect::Hook()
{
    Log::Info(L"Redirect: Epic hosts go to {}", Configuration::Get().Backend);

    const bool bCurl = HookRequest(L"FCurlHttpRequest::SetURL",
        L"Could not set libcurl options for easy handle, processing HTTP request failed. Increase verbosity for additional information.",
        &CurlSetURLOG, &SetURL<&CurlSetURLOG>, L"FCurlHttpRequest::SetURL() - attempted to set url on a request that is inflight");
    // 5.41 (CL-4363240) has no WinInet requests: FHttpModule::StartupModule only warns that "-HTTP=WinInet is no longer
    // valid" (0x1EBB2F9) and makes every request libcurl's, so there is no FHttpRequestWinInet vtable to hook.
    static constexpr wchar_t WinInetRemoved[] = L"-HTTP=WinInet is no longer valid";
    const bool bWinInetBuilt = !Finder::FindReadOnly(WinInetRemoved, sizeof(WinInetRemoved));
    if (!bWinInetBuilt)
    {
        Log::Info(L"Redirect: this build has no WinInet requests (\"-HTTP=WinInet is no longer valid\"), libcurl's carry them all");
    }
    const bool bWinInet = !bWinInetBuilt || HookRequest(L"FHttpRequestWinInet::SetURL",
        L"ProcessRequest failed. Could not initialize Internet connection.",
        &WinInetSetURLOG, &SetURL<&WinInetSetURLOG>);
    // The client's STOMP notifications (StompClientMcp) connect through libwebsockets, which doesn't use the HTTP proxy
    // (from 6.00 it would, HookWebSocketsProxy), to the service config's URL, read before the hotfix can change it
    // (Backend-Evidence "STOMP").
    HookWebSocketsProxy();
    const std::vector<uintptr_t> CreateWebSockets = FindCreateWebSockets();
    if (CreateWebSockets.empty() || CreateWebSockets.size() > 2)
    {
        Log::Error(L"Redirect: FWebSocketsModule::CreateWebSocket not found ({} candidates), STOMP notifications stay on Epic's host", CreateWebSockets.size());
    }
    if (CreateWebSockets.size() >= 1 && CreateWebSockets.size() <= 2)
    {
        Hooks::Detour(L"FWebSocketsModule::CreateWebSocket", reinterpret_cast<void*>(CreateWebSockets[0]), &CreateWebSocketHK<0>, &CreateWebSocketOG[0]);
    }
    if (CreateWebSockets.size() == 2)
    {
        Hooks::Detour(L"FWebSocketsModule::CreateWebSocket (protocols)", reinterpret_cast<void*>(CreateWebSockets[1]), &CreateWebSocketHK<1>, &CreateWebSocketOG[1]);
    }
    return bCurl && bWinInet;
}
