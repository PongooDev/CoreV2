#include "pch.h"
#include "BackendRequest.h"
#include "Configuration.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformTime.h"
#include "Log.h"
#include "Misc/Base64.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Misc/ScopeLock.h"
#include "Templates/UnrealTemplate.h"

#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

namespace
{
    struct FRequest
    {
        FString What;
        FString Path;
        FString Body;
        FString ClientId;
        FString Secret;
        // Set for a GET, which answers through one of them; a POST's answer is only logged, unless one is set too (bPost).
        BackendRequest::FOnAnswer OnAnswer;
        BackendRequest::FOnContent OnContent;
        BackendRequest::FOnReport OnReport;
        bool bPost = false;
        // A POST's verb and headers where they aren't the usual ones (SendReport).
        const wchar_t* Verb = L"POST";
        FString Headers;
        bool bNotFoundIsAnswer = false;

        bool IsAnswered() const
        {
            return static_cast<bool>(OnAnswer) || static_cast<bool>(OnContent) || static_cast<bool>(OnReport);
        }

        void Answer(uint32_t Status, const TArray<uint8_t>& Content, bool bSent) const
        {
            if (OnReport)
            {
                const FUTF8ToTCHAR Text(reinterpret_cast<const char*>(Content.GetData()), Content.Num());
                OnReport(Status, bSent, FString(Text.Get()));
            }
            else if (OnContent)
            {
                OnContent(Status, Content);
            }
            else if (OnAnswer)
            {
                const FUTF8ToTCHAR Text(reinterpret_cast<const char*>(Content.GetData()), Content.Num());
                OnAnswer(Status, FString(Text.Get()));
            }
        }
    };

    struct FResponse
    {
        uint32_t Status = 0;
        // No connection was made, so the backend has none of the request.
        bool bNotConnected = false;
        TArray<uint8_t> Content;

        FString GetContentAsString() const
        {
            const FUTF8ToTCHAR Text(reinterpret_cast<const char*>(Content.GetData()), Content.Num());
            return FString(Text.Get());
        }
    };
}

// One worker sends the requests in the order they were made. Epic's FRunnableThread and FEvent aren't in Core: the
// worker is a Windows thread woken by a semaphore that counts the queued requests.
static FCriticalSection QueueCritical;
static TArray<FRequest> Queue;
static HANDLE QueueReady = nullptr;

// The worker's own.
static HINTERNET Session = nullptr;
static FString Token;
static FString TokenClient;
static double TokenExpires = 0.0;

static FResponse Exchange(const wchar_t* Verb, const FString& Path, const FString& Headers, const FString& Body)
{
    FResponse Response;
    const FString Url = FString(Configuration::Get().Backend.c_str()) + Path;
    wchar_t Host[256] = {};
    wchar_t UrlPath[2048] = {};
    wchar_t Extra[2048] = {};
    URL_COMPONENTS Parts{};
    Parts.dwStructSize = sizeof(Parts);
    Parts.lpszHostName = Host;
    Parts.dwHostNameLength = static_cast<DWORD>(_countof(Host));
    Parts.lpszUrlPath = UrlPath;
    Parts.dwUrlPathLength = static_cast<DWORD>(_countof(UrlPath));
    Parts.lpszExtraInfo = Extra;
    Parts.dwExtraInfoLength = static_cast<DWORD>(_countof(Extra));
    if (!WinHttpCrackUrl(*Url, 0, 0, &Parts))
    {
        Log::Error(L"Backend: {} is not a URL", *Url);
        return Response;
    }

    if (!Session)
    {
        Session = WinHttpOpen(L"Core V2", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (Session)
        {
            WinHttpSetTimeouts(Session, 5000, 5000, 10000, 10000);
            // An https:// backend (Core #197): TLS 1.2 and 1.3, which WinHTTP doesn't offer by default before
            // Windows 10. Windows without 1.3 refuses the pair, and takes 1.2 alone.
            DWORD Protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
            if (!WinHttpSetOption(Session, WINHTTP_OPTION_SECURE_PROTOCOLS, &Protocols, sizeof(Protocols)))
            {
                Protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
                WinHttpSetOption(Session, WINHTTP_OPTION_SECURE_PROTOCOLS, &Protocols, sizeof(Protocols));
            }
        }
    }
    // The URL's own port, else the scheme's (WinHttpCrackUrl: 80 for http, 443 for https). An https backend's
    // certificate is checked as any other: it has to be valid for its host name.
    HINTERNET Connection = Session ? WinHttpConnect(Session, Host, Parts.nPort, 0) : nullptr;
    const bool bSecure = Parts.nScheme == INTERNET_SCHEME_HTTPS;
    const FString Target = FString(UrlPath) + Extra;
    HINTERNET Request = Connection ? WinHttpOpenRequest(Connection, Verb, *Target, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, bSecure ? WINHTTP_FLAG_SECURE : 0) : nullptr;

    // The body goes out as UTF-8 (IHttpRequest::SetContentAsString's FTCHARToUTF8).
    const FTCHARToUTF8 Utf8Body(*Body, Body.Len());
    void* const Data = const_cast<char*>(Utf8Body.Get());
    const DWORD Length = static_cast<DWORD>(Utf8Body.Length());
    if (Request && WinHttpSendRequest(Request, *Headers, static_cast<DWORD>(-1), Data, Length, Length, 0) && WinHttpReceiveResponse(Request, nullptr))
    {
        DWORD Status = 0;
        DWORD Size = sizeof(Status);
        WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &Status, &Size, WINHTTP_NO_HEADER_INDEX);
        Response.Status = Status;
        DWORD Available = 0;
        bool bReadToEnd = false;
        while ((bReadToEnd = WinHttpQueryDataAvailable(Request, &Available) != FALSE) && Available > 0)
        {
            const int32_t Offset = Response.Content.AddUninitialized(static_cast<int32_t>(Available));
            DWORD Read = 0;
            if (!WinHttpReadData(Request, Response.Content.GetData() + Offset, Available, &Read) || Read == 0)
            {
                Response.Content.RemoveAt(Offset, static_cast<int32_t>(Available));
                bReadToEnd = false;
                break;
            }
            // Read is at most Available: what wasn't filled goes.
            Response.Content.RemoveAt(Offset + static_cast<int32_t>(Read), static_cast<int32_t>(Available - Read));
        }
        // The loop's end, false: the connection broke or timed out, or a chunked body stopped short. One with a
        // Content-Length that the backend closes too early ends as a whole one does (WinHTTP only answers 0 bytes
        // available), so its length is compared as well. No answer either way: an island's checkout that lost all of its
        // file read as "no file yet", which loads the default island and saves it over the player's.
        const DWORD ReadError = bReadToEnd ? ERROR_SUCCESS : GetLastError();
        DWORD ContentLength = 0;
        Size = sizeof(ContentLength);
        const bool bHasLength = WinHttpQueryHeaders(Request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &ContentLength, &Size, WINHTTP_NO_HEADER_INDEX);
        // A refusal stays one, whatever is left of its text, and a 204 has no body whatever its headers say. The length is the
        // body's as it is sent: Core asks for no compression, so WinHTTP and the backend leave it as it is.
        const bool bHasBody = Status >= 200 && Status < 300 && Status != HTTP_STATUS_NO_CONTENT;
        if (bHasBody && (!bReadToEnd || (bHasLength && static_cast<DWORD>(Response.Content.Num()) < ContentLength)))
        {
            Log::Warning(L"Backend: the answer from {} was cut off after {} bytes (HTTP {}, WinHTTP error {}), taken as none", *Url, Response.Content.Num(), Status, ReadError);
            Response.Status = 0;
            Response.Content.Empty();
        }
    }
    else
    {
        const DWORD Error = GetLastError();
        Response.bNotConnected = !Request || Error == ERROR_WINHTTP_CANNOT_CONNECT || Error == ERROR_WINHTTP_NAME_NOT_RESOLVED;
        Log::Warning(L"Backend: no answer from {} (WinHTTP error {}{})", *Url, Error,
            Error == ERROR_WINHTTP_SECURE_FAILURE ? L": its certificate isn't valid for this host, or isn't trusted" : L"");
    }

    if (Request)
    {
        WinHttpCloseHandle(Request);
    }
    if (Connection)
    {
        WinHttpCloseHandle(Connection);
    }
    return Response;
}

static bool HasToken(const FRequest& Request)
{
    if (!Token.IsEmpty() && TokenClient.Equals(Request.ClientId) && FPlatformTime::Seconds() < TokenExpires)
    {
        return true;
    }

    Token = FString();
    const FString Headers = FString(L"Content-Type: application/x-www-form-urlencoded\r\nAuthorization: basic ") + FBase64::Encode(Request.ClientId + L":" + Request.Secret);
    const FResponse Response = Exchange(L"POST", L"/account/api/oauth/token", Headers, L"grant_type=client_credentials");
    const FString Body = Response.GetContentAsString();
    Token = Response.Status == 200 ? BackendRequest::JsonField(Body, L"access_token") : FString();
    if (Token.IsEmpty())
    {
        Log::Warning(L"Backend: no token for client {} (HTTP {})", *Request.ClientId, Response.Status);
        return false;
    }
    // A minute early, so it never runs out on the way.
    const int32_t ExpiresIn = FCString::Atoi(*BackendRequest::JsonField(Body, L"expires_in"));
    TokenClient = Request.ClientId;
    TokenExpires = FPlatformTime::Seconds() + (ExpiresIn - 60 > 0 ? ExpiresIn - 60 : 0);
    return true;
}

// The first 300 characters of a failed answer, for the log.
static FString Excerpt(const FResponse& Response)
{
    return Response.GetContentAsString().Left(300);
}

static void Send(const FRequest& Request)
{
    for (int32_t Attempt = 0; Attempt < 2; ++Attempt)
    {
        if (!HasToken(Request))
        {
            break;
        }
        const bool bAnswered = Request.IsAnswered();
        const bool bGet = bAnswered && !Request.bPost;
        const FString Headers = FString(bGet ? L"Accept: application/json" : L"Content-Type: application/json") + L"\r\nAuthorization: bearer " + Token
            + (Request.Headers.IsEmpty() ? FString() : FString(L"\r\n") + Request.Headers);
        const FResponse Response = Exchange(bGet ? L"GET" : Request.Verb, Request.Path, Headers, Request.Body);
        if (Response.Status == 401)
        {
            // The backend restarted with its tokens gone, or revoked this one: once more with a new one.
            Token = FString();
            continue;
        }
        if (bAnswered)
        {
            // Any 2xx is an answer (the DSS checkout of an island with no file yet is a 204).
            if ((Response.Status < 200 || Response.Status >= 300) && !(Request.bNotFoundIsAnswer && Response.Status == 404))
            {
                Log::Warning(L"Backend: {} failed (HTTP {}): {}", *Request.What, Response.Status, *Excerpt(Response));
            }
            Request.Answer(Response.Status, Response.Content, !Response.bNotConnected);
            return;
        }
        if (Response.Status >= 200 && Response.Status < 300)
        {
            Log::Info(L"Backend: {} sent (HTTP {})", *Request.What, Response.Status);
        }
        else
        {
            Log::Warning(L"Backend: {} failed (HTTP {}): {}", *Request.What, Response.Status, *Excerpt(Response));
        }
        return;
    }
    Log::Warning(L"Backend: {} not sent", *Request.What);
    // No token, or two refused ones: the backend took nothing of it.
    Request.Answer(0, TArray<uint8_t>(), false);
}

static DWORD WINAPI Work(LPVOID)
{
    for (;;)
    {
        WaitForSingleObject(QueueReady, INFINITE);
        FRequest Request;
        {
            FScopeLock Lock(&QueueCritical);
            Request = MoveTemp(Queue[0]);
            Queue.RemoveAt(0);
        }
        Send(Request);
    }
}

static void Enqueue(FRequest Request)
{
    FScopeLock Lock(&QueueCritical);
    Queue.Add(MoveTemp(Request));
    if (!QueueReady)
    {
        QueueReady = CreateSemaphoreW(nullptr, 0, MAXLONG, nullptr);
        if (HANDLE Thread = CreateThread(nullptr, 0, Work, nullptr, 0, nullptr))
        {
            CloseHandle(Thread);
        }
    }
    ReleaseSemaphore(QueueReady, 1, nullptr);
}

static FRequest MakeRequest(FString What, FString Path, FString Body, FString ClientId, FString Secret)
{
    FRequest Request;
    Request.What = MoveTemp(What);
    Request.Path = MoveTemp(Path);
    Request.Body = MoveTemp(Body);
    Request.ClientId = MoveTemp(ClientId);
    Request.Secret = MoveTemp(Secret);
    return Request;
}

void BackendRequest::PostJson(FString What, FString Path, FString Body, FString ClientId, FString Secret)
{
    FRequest Request = MakeRequest(MoveTemp(What), MoveTemp(Path), MoveTemp(Body), MoveTemp(ClientId), MoveTemp(Secret));
    Enqueue(MoveTemp(Request));
}

void BackendRequest::PostJson(FString What, FString Path, FString Body, FString ClientId, FString Secret, FOnAnswer OnAnswer)
{
    FRequest Request = MakeRequest(MoveTemp(What), MoveTemp(Path), MoveTemp(Body), MoveTemp(ClientId), MoveTemp(Secret));
    Request.OnAnswer = MoveTemp(OnAnswer);
    Request.bPost = true;
    Enqueue(MoveTemp(Request));
}

void BackendRequest::PostReport(FString What, FString Path, FString Body, FString ClientId, FString Secret, FOnReport OnReport)
{
    SendReport(L"POST", MoveTemp(What), MoveTemp(Path), MoveTemp(Body), FString(), MoveTemp(ClientId), MoveTemp(Secret), MoveTemp(OnReport));
}

void BackendRequest::SendReport(const wchar_t* Verb, FString What, FString Path, FString Body, FString Headers, FString ClientId, FString Secret, FOnReport OnReport)
{
    FRequest Request = MakeRequest(MoveTemp(What), MoveTemp(Path), MoveTemp(Body), MoveTemp(ClientId), MoveTemp(Secret));
    Request.OnReport = MoveTemp(OnReport);
    Request.Verb = Verb;
    Request.Headers = MoveTemp(Headers);
    Request.bPost = true;
    Enqueue(MoveTemp(Request));
}

void BackendRequest::GetJson(FString What, FString Path, FString ClientId, FString Secret, FOnAnswer OnAnswer, bool bNotFoundIsAnswer)
{
    FRequest Request = MakeRequest(MoveTemp(What), MoveTemp(Path), FString(), MoveTemp(ClientId), MoveTemp(Secret));
    Request.OnAnswer = MoveTemp(OnAnswer);
    Request.bNotFoundIsAnswer = bNotFoundIsAnswer;
    Enqueue(MoveTemp(Request));
}

void BackendRequest::GetContent(FString What, FString Path, FString ClientId, FString Secret, FOnContent OnContent, bool bNotFoundIsAnswer)
{
    FRequest Request = MakeRequest(MoveTemp(What), MoveTemp(Path), FString(), MoveTemp(ClientId), MoveTemp(Secret));
    Request.OnContent = MoveTemp(OnContent);
    Request.bNotFoundIsAnswer = bNotFoundIsAnswer;
    Enqueue(MoveTemp(Request));
}

void BackendRequest::PostContent(FString What, FString Path, FString Body, FString ClientId, FString Secret, FOnContent OnContent)
{
    FRequest Request = MakeRequest(MoveTemp(What), MoveTemp(Path), MoveTemp(Body), MoveTemp(ClientId), MoveTemp(Secret));
    Request.OnContent = MoveTemp(OnContent);
    Request.bPost = true;
    Enqueue(MoveTemp(Request));
}

FString BackendRequest::JsonField(const FString& Json, const wchar_t* Name)
{
    const auto IsSpace = [](wchar_t Char) { return Char == L' ' || Char == L'\t' || Char == L'\r' || Char == L'\n'; };
    const int32_t Key = Json.Find(*(FString(L"\"") + Name + L"\""), ESearchCase::CaseSensitive);
    int32_t Start = -1;
    if (Key >= 0)
    {
        for (int32_t Index = Key; Index < Json.Len(); ++Index)
        {
            if (Json[Index] == L':')
            {
                Start = Index;
                break;
            }
        }
    }
    if (Start < 0)
    {
        return FString();
    }
    ++Start;
    while (Start < Json.Len() && IsSpace(Json[Start]))
    {
        ++Start;
    }
    if (Start >= Json.Len())
    {
        return FString();
    }
    if (Json[Start] == L'"')
    {
        for (int32_t End = Start + 1; End < Json.Len(); ++End)
        {
            if (Json[End] == L'"')
            {
                return Json.Mid(Start + 1, End - Start - 1);
            }
        }
        return FString();
    }
    int32_t End = Start;
    while (End < Json.Len() && Json[End] != L',' && Json[End] != L'}' && !IsSpace(Json[End]))
    {
        ++End;
    }
    return Json.Mid(Start, End - Start);
}

FString BackendRequest::JsonText(const FString& Json, const wchar_t* Name)
{
    int32_t At = Json.Find(*FString::Printf(TEXT("\"%s\":"), Name), ESearchCase::CaseSensitive);
    if (At >= 0)
    {
        for (At += static_cast<int32_t>(wcslen(Name)) + 3; At < Json.Len() && (Json[At] == L' ' || Json[At] == L'\t' || Json[At] == L'\r' || Json[At] == L'\n'); ++At)
        {
        }
    }
    if (At < 0 || At >= Json.Len() || Json[At] != L'"')
    {
        return FString();
    }
    FString Text;
    for (++At; At < Json.Len() && Json[At] != L'"'; ++At)
    {
        if (Json[At] != L'\\' || At + 1 >= Json.Len())
        {
            Text.AppendChar(Json[At]);
            continue;
        }
        const wchar_t Escape = Json[++At];
        if (Escape == L'u' && At + 4 < Json.Len())
        {
            Text.AppendChar(static_cast<wchar_t>(FCString::Strtoi(*Json.Mid(At + 1, 4), nullptr, 16)));
            At += 4;
        }
        else
        {
            Text.AppendChar(Escape == L'n' ? L'\n' : Escape == L't' ? L'\t' : Escape == L'r' ? L'\r' : Escape);
        }
    }
    return Text;
}

bool BackendRequest::IsAccountId(const FString& Id)
{
    for (int32_t Index = 0; Index < Id.Len(); ++Index)
    {
        if (!FChar::IsHexDigit(Id[Index]))
        {
            return false;
        }
    }
    return !Id.IsEmpty() && Id.Len() <= 64;
}

FString BackendRequest::LinksMnemonicPath(const FString& Mnemonic)
{
    FString Code = Mnemonic;
    FString Version;
    Mnemonic.Split(L"?v=", &Code, &Version);
    bool bValid = !Code.IsEmpty() && Code.Len() <= 64 && Version.Len() <= 9;
    for (int32_t Index = 0; bValid && Index < Code.Len(); ++Index)
    {
        const wchar_t Character = (*Code)[Index];
        bValid = Character < 0x80 && (FChar::IsAlnum(Character) || Character == L'-' || Character == L'_');
    }
    for (int32_t Index = 0; bValid && Index < Version.Len(); ++Index)
    {
        bValid = (*Version)[Index] >= L'0' && (*Version)[Index] <= L'9';
    }
    return !bValid ? FString() : Version.IsEmpty() ? FString::Printf(L"/links/api/fn/mnemonic/%s", *Code)
        : FString::Printf(L"/links/api/fn/mnemonic/%s?v=%s", *Code, *Version);
}
