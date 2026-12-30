#include "pch.h"
#include "EpicGamesLauncher.h"
#include "Finder.h"
#include "Log.h"

#include <cstring>

// The protocol's key under HKEY_CLASSES_ROOT, as FLauncherPlatformWindows::IsLauncherInstalled and OpenLauncher pass it to
// RegOpenKeyExW, with the terminators on both sides: "com.epicgames.launcher:" and "com.epicgames.launcher://%s" are strings
// of their own.
static constexpr wchar_t LauncherKey[] = L"\0com.epicgames.launcher";
static constexpr wchar_t MissingKey[] = L"\0com.epicgames.disabled";
static_assert(sizeof(LauncherKey) == sizeof(MissingKey), "the new key must keep the string's length");

void EpicGamesLauncher::KeepClosed()
{
    // -epicportal only passes FEngineLoop::PreInitPreStartupScreen's FLauncherCheckModule::WasRunFromLauncher (15.20 0x544DFC0).
    // FLauncherCheckModule::RunLauncher (15.20 0x544E020) reads no switch, and the game calls it from more places:
    //  - 10.40 to 12.61, at every start with Core's paks: PreInit refuses their master signature (IPlatformFilePak.cpp) and
    //    broadcasts it, and the game's handler, bound in a static initialiser, runs launcher action 3 (?action=verify), only when
    //    WasRunFromLauncher is true (at once on 10.40 0x1629957 and 11.31 0x1A49920; from OnInit on 12.61 0x1F0C310 and
    //    15.20 0x276E4C0). 13.00+ keep the handler, but signing is off before Core's paks are mounted;
    //  - HandleClientUpdateRequired (15.20 0x2729A40), when the "update required" message closes;
    //  - UFortUIStateWidget_Login::HandleStatusContinueClicked (15.20 0x5FD4570) and
    //    UFortGlobalUIContext::RunLauncherWithOptions (0x60CD9C0).
    // All end in FLauncherPlatformWindows::OpenLauncher, which opens nothing when the key isn't there, as on a PC without
    // the Epic Games Launcher. So the game looks for a key that doesn't exist. Checked on 18 builds from 1.7.2 to 15.20: the
    // string is once in .rdata and those two RegOpenKeyExW calls are its only references. The packer leaves .rdata as the
    // file has it (FCommandLine::ApproveServerSwitchesBeforeStub).
    if (Finder::FindReadOnly(MissingKey, sizeof(MissingKey)))
    {
        return;
    }
    const uintptr_t Key = Finder::FindReadOnly(LauncherKey, sizeof(LauncherKey));
    if (!Key)
    {
        Log::Info(L"Redirect: the Epic Games Launcher's registry key isn't readable in this exe yet, or not in it");
        return;
    }
    DWORD Protection = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(Key), sizeof(MissingKey), PAGE_READWRITE, &Protection))
    {
        Log::Error(L"Redirect: can't write the Epic Games Launcher's registry key ({}), so the game can still open it", GetLastError());
        return;
    }
    memcpy(reinterpret_cast<void*>(Key), MissingKey, sizeof(MissingKey));
    VirtualProtect(reinterpret_cast<void*>(Key), sizeof(MissingKey), Protection, &Protection);
    Log::Info(L"Redirect: the game can't open the Epic Games Launcher");
}
