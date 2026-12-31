#include "pch.h"
#include "Boot.h"
#include "EpicGamesLauncher.h"
#include "Configuration.h"
#include "Finder.h"
#include "Hooks.h"
#include "HttpRedirect.h"
#include "IPlatformFilePak.h"
#include "Log.h"
#include "Natives.h"
#include "Packed.h"
#include "UnsafeEnvironment.h"
#include "XmppClient.h"

static void Start();

// The runtime addresses the redirect itself uses: GMalloc, for the URLs it hands the engine (FString), and on a packed
// build GEngine, and GWorld where the packer checks its code again on the first ticks (Packed::WaitForCodeCheck). The
// others are for the client's and the gameserver's code, which this DLL doesn't run.
static bool HasRedirectAddresses()
{
    if (!Natives::GMalloc)
    {
        return false;
    }
    return !Packed::IsPacked() || (Natives::GEngine && (!Packed::ChecksCodeOnFirstTicks() || Natives::GWorld));
}

void Boot::Initialize()
{
    Configuration::Load();
    Log::InitializeOrFallBack(L"Redirect");
    // A crashed server's crash reporter could hold this log too, and the launcher moves it before the server's (CoreV2 #352).
    Log::KeepFromChildProcesses();
    Log::Info(L"Core Redirect starting");

    // Now, not after the stub: the engine reaches FLauncherCheckModule soon after the handover.
    EpicGamesLauncher::KeepClosed();

    // On a packed build the image is still ciphertext at this point and the stub would overwrite anything patched
    // into it, so hand the rest over to a watcher that runs once the stub has finished.
    if (Packed::RunAfterStub(&Start, &FPakPlatformFile::HoldFirstOpenRead))
    {
        return;
    }

    Start();
}

// 16.00 (CL-15685441): the finders of ResolveRuntime take 4.5 to 7 s after the code is decrypted (1.5 s from the handover on
// 15.50), and the engine, let go by TakeOverPakSigning, asks for its client token about as soon (15.50: 5 to 7 s after the
// handover). A request made before the hook goes to the -httpproxy as Epic's https and fails on its certificate. The request
// hooks need the string references and GMalloc's address only, so they go in while the engine still waits for its first file.
static bool HookHttpBeforeRuntime()
{
    return Finder::HasColdPieces() && Finder::ResolveMalloc() && HttpRedirect::Hook();
}

static void Start()
{
    EpicGamesLauncher::KeepClosed();  // again, where the key wasn't readable before the stub ran

    if (MH_Initialize() != MH_OK)
    {
        Log::Error(L"MinHook failed to initialize");
        return;
    }

    // 8.40+ (owner-approved exception, 2026-11-24): take over FPakPlatformFile's OpenRead slot so the engine treats
    // paks as unsigned, letting Core's config and server-assets paks (and any other unsigned pak) load on client and
    // server. This is a .rdata vtable swap, which goes in now, at the stub handover and before ResolveRuntime, because
    // the engine thread reads its config hierarchy meanwhile (12.00 did so before ResolveRuntime finished) and the config
    // pak has to be mounted by the first ini read. .text detours wait for FEngineLoop::Init's code check; the swap is
    // undone inside the thunk's one-shot. Self-gated to CL >= 6005771, so older builds are untouched. 8.51-9.30 hand over
    // before the engine has its allocator, so there it waits for ResolveRuntime below; 15.50 does too, but takes over
    // without it, as its allocator comes later still.
    const bool bHookedHttpFirst = HookHttpBeforeRuntime();
    const bool bTookOverPakSigning = FPakPlatformFile::TakeOverPakSigning();

    // One of the client's or the gameserver's addresses missing mustn't leave the client on Epic's login screen: on 6.10
    // CL-4464155 StaticConstructObject_Internal did (Core-Backend #340), though the redirect never constructs an object.
    if (!Finder::ResolveRuntime())
    {
        if (!HasRedirectAddresses())
        {
            Log::Error(L"Startup aborted: required addresses are missing");
            return;
        }
        Log::Warning(L"Finder: the redirect doesn't use the addresses missing above, so it starts without them");
    }

    if (!bTookOverPakSigning && !FPakPlatformFile::TakeOverPakSigning())
    {
        Log::Error(L"Pak signing: the engine's allocator still isn't made after the runtime finders, so signing stays on (unsigned paks won't load)");
    }

    if (!bHookedHttpFirst && !HttpRedirect::Hook())
    {
        Log::Error(L"Startup aborted: the HTTP requests could not be redirected");
        return;
    }

    buzz::XmppClient::Private::Hook();

    // Packed builds only: the packer checks its decrypted code as the initial load ends, and patches
    // present at that moment hang the game, so the detours go in once the engine is up.
    Packed::WaitForCodeCheck(true);
    if (Packed::IsPacked())
    {
        // The string references were first read during ResolveRuntime, while the packer's worker threads were still
        // decrypting part of the code. 12.60 (CL-13315662): the UnsafeEnvironment_Title lea is in one of those
        // regions, so the table read at the stub's handover misses it. Read them again now that the code is up.
        Finder::RescanStringRefs();
    }
    Hooks::EnableAll();
    UnsafeEnvironment::Null();

    Log::Info(L"Core Redirect startup complete");
}
