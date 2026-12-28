#include "pch.h"
#include "Log.h"

#include <cstdio>
#include <cstdlib>
#include <io.h>
#include <mutex>
#include <share.h>
#include <string>

static std::mutex LogMutex;
static FILE* LogFile = nullptr;

static std::wstring ExecutableDirectory()
{
    wchar_t Path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, Path, MAX_PATH);
    const std::wstring FullPath = Path;
    return FullPath.substr(0, FullPath.find_last_of(L"\\/") + 1);
}

static const wchar_t* LevelName(ELogLevel Level)
{
    switch (Level)
    {
    case ELogLevel::Warning:
        return L"Warning";
    case ELogLevel::Error:
        return L"Error";
    case ELogLevel::Fatal:
        return L"Fatal";
    default:
        return L"Info";
    }
}

void Log::Initialize(const wchar_t* Name)
{
    std::scoped_lock Lock(LogMutex);
    LogFile = _wfsopen(std::format(L"{}{}_log_{}.txt", ExecutableDirectory(), Name, GetCurrentProcessId()).c_str(), L"w, ccs=UTF-8", _SH_DENYWR);
}

// The launcher reads "Server ready" from this log, so a server without one looks as if it never started, and nothing said
// why it had none (#1252). This runs in DllMain, under the loader lock: beside the _wfsopen Initialize uses already (the CRT
// is linked in), only GetEnvironmentVariableW and CreateDirectoryW, both kernel32's, which every process has loaded; they
// load no DLL and wait for no other thread. Not SHGetKnownFolderPath (it loads DLLs) or FormatMessageW (it may).
void Log::InitializeOrFallBack(const wchar_t* Name)
{
    Initialize(Name);
    unsigned long Error = 0;
    {
        std::scoped_lock Lock(LogMutex);
        if (LogFile)
        {
            return;
        }
        // Windows' own code of the failed open; the CRT's clean-up may have changed GetLastError since.
        _get_doserrno(&Error);

        wchar_t LocalAppData[MAX_PATH] = {};
        const DWORD Length = GetEnvironmentVariableW(L"LOCALAPPDATA", LocalAppData, MAX_PATH);
        if (Length == 0 || Length >= MAX_PATH)
        {
            return;
        }
        // Without the launcher's own folder both fail, and so does the open: nothing is left on a PC without the launcher.
        const std::wstring Logs = std::format(L"{}\\Core-Launcher\\Logs", LocalAppData);
        CreateDirectoryW(Logs.c_str(), nullptr);
        CreateDirectoryW((Logs + L"\\Core").c_str(), nullptr);
        LogFile = _wfsopen(std::format(L"{}\\Core\\{}_log_{}.txt", Logs, Name, GetCurrentProcessId()).c_str(), L"w, ccs=UTF-8", _SH_DENYWR);
    }
    // The folder by its variable: the real path has the user's name in it, and players post these logs.
    Log::Warning(L"This log is in %LOCALAPPDATA%\\Core-Launcher\\Logs\\Core: it couldn't be opened beside the game's exe (Windows error {})", Error);
}

void Log::KeepFromChildProcesses()
{
    // The CRT's file handles are inheritable unless opened with 'N', and the engine's crash handler starts
    // CrashReportClient.exe with bInheritHandles (FWindowsPlatformProcess::CreateProc, 1.8.1 0x13651F0, from the crash
    // reporter launch at 0x135BD00), so the crash reporter could hold the log open after the server had died: the
    // launcher couldn't move a crashed 1.8.1 server's logs ("being used by another process", CoreV2 #352).
    std::scoped_lock Lock(LogMutex);
    if (LogFile)
    {
        SetHandleInformation(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(LogFile))), HANDLE_FLAG_INHERIT, 0);
    }
}

void Log::Write(ELogLevel Level, std::wstring_view Message)
{
    SYSTEMTIME Time = {};
    GetLocalTime(&Time);

    const std::wstring Line = std::format(L"[{:02}:{:02}:{:02}.{:03}] [{}] {}\n", Time.wHour, Time.wMinute, Time.wSecond, Time.wMilliseconds, LevelName(Level), Message);

    std::scoped_lock Lock(LogMutex);

    if (LogFile)
    {
        fputws(Line.c_str(), LogFile);
        fflush(LogFile);
    }

    OutputDebugStringW(Line.c_str());
}

void Log::FatalError(std::wstring_view Message)
{
    Write(ELogLevel::Fatal, Message);
    std::abort();
}
