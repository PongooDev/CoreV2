#include "pch.h"
#include "Player/FortHostCommands.h"
#include "Player/FortCheatManager.h"
#include "Player/FortPlayerController.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "GameThread.h"
#include "Log.h"
#include "Templates/Casts.h"

#include <format>
#include <string>

static constexpr DWORD MaxCommandBytes = 1024;

static TArray<AFortPlayerController*> PlayersInMatch()
{
    TArray<AFortPlayerController*> Players;
    UWorld* World = GWorld;
    AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
    if (!GameState)
    {
        return Players;
    }
    const TArray<APlayerState*>& PlayerArray = GameState->PlayerArray;
    for (APlayerState* PlayerState : PlayerArray)
    {
        UObject* Owner = PlayerState ? reinterpret_cast<UObject*>(PlayerState->GetOwner()) : nullptr;
        if (AFortPlayerController* Player = Owner ? Cast<AFortPlayerController>(Owner) : nullptr)
        {
            Players.Add(Player);
        }
    }
    return Players;
}

static void Run(const std::wstring& Line)
{
    Log::Info(L"Host command: {}", Line);

    const TArray<AFortPlayerController*> Players = PlayersInMatch();
    if (Players.Num() == 0)
    {
        Log::Info(L"Host command: nobody is in this server's match, and a command runs on a player");
        return;
    }
    if (Line == L"players")
    {
        for (AFortPlayerController* Player : Players)
        {
            Log::Info(L"Host command: {}", static_cast<APlayerState*>(Player->PlayerState)->GetPlayerName().ToStdString());
        }
        return;
    }

    // As "cheat <command>" from a player, without asking whether that player may cheat: the host decides. It runs on the
    // first player in the match, on "/Name/", or on everyone with "/all/". The answers go to the server's log.
    const FString Command(Line.c_str());
    FString Rest;
    FString Target;
    const bool bEveryone = UFortCheatManager::SplitCheatTarget(Command, Rest, Target) && Target.Equals(TEXT("all"), ESearchCase::IgnoreCase);
    APlayerController::bMessagesToLog = true;
    if (bEveryone)
    {
        for (AFortPlayerController* Player : Players)
        {
            Player->RunServerCheat(Rest);
        }
    }
    else
    {
        Players[0]->RunServerCheat(Command);
    }
    APlayerController::bMessagesToLog = false;
}

static void Take(const char* Bytes, DWORD Size)
{
    const int Length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Bytes, static_cast<int>(Size), nullptr, 0);
    if (Length <= 0)
    {
        return;
    }
    std::wstring Line(Length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, Bytes, static_cast<int>(Size), Line.data(), Length);
    for (wchar_t& Char : Line)
    {
        if (Char < L' ')
        {
            Char = L' ';
        }
    }
    const auto Trim = [&Line]
    {
        const size_t First = Line.find_first_not_of(L' ');
        Line = First == std::wstring::npos ? std::wstring() : Line.substr(First, Line.find_last_not_of(L' ') - First + 1);
    };
    Trim();
    // In the game a command starts with "cheat"; here it may.
    if (_wcsnicmp(Line.c_str(), L"cheat ", 6) == 0)
    {
        Line.erase(0, 6);
        Trim();
    }
    if (!Line.empty())
    {
        GameThread::Enqueue([Line] { Run(Line); });
    }
}

static DWORD WINAPI Serve(void*)
{
    const std::wstring Name = std::format(L"\\\\.\\pipe\\CoreV2.Server.{}", GetCurrentProcessId());
    // No security attributes: the default lets the account, administrators and SYSTEM write, and everyone else at most read,
    // which an inbound pipe gives nobody.
    const HANDLE Pipe = CreateNamedPipeW(Name.c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0, MaxCommandBytes, 0, nullptr);
    if (Pipe == INVALID_HANDLE_VALUE)
    {
        Log::Warning(L"Host commands: the pipe can't be opened ({}), so this server takes none", GetLastError());
        return 0;
    }
    Log::Info(L"Host commands: ready");

    for (;;)
    {
        // ERROR_NO_DATA: whoever connected wrote and closed already; what was written is still there.
        const DWORD Error = ConnectNamedPipe(Pipe, nullptr) ? ERROR_SUCCESS : GetLastError();
        if (Error != ERROR_SUCCESS && Error != ERROR_PIPE_CONNECTED && Error != ERROR_NO_DATA)
        {
            Log::Warning(L"Host commands: stopped ({})", Error);
            CloseHandle(Pipe);
            return 0;
        }
        char Bytes[MaxCommandBytes];
        DWORD Size = 0;
        if (ReadFile(Pipe, Bytes, MaxCommandBytes, &Size, nullptr) && Size > 0)
        {
            Take(Bytes, Size);
        }
        DisconnectNamedPipe(Pipe);
    }
}

void FortHostCommands::Listen()
{
    if (const HANDLE Thread = CreateThread(nullptr, 0, &Serve, nullptr, 0, nullptr))
    {
        CloseHandle(Thread);
    }
}
