#include "pch.h"
#include "Packed.h"
#include "Log.h"
#include "Natives.h"
#include "ObjectLayout.h"
#include "Finder.h"
#include "Hooks.h"
#include "UObject/NameTypes.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectBase.h"
#include "Engine/World.h"
#include "Misc/CoreDelegates.h"

#include <atomic>
#include <format>
#include <mutex>

/// <summary>The opening of an x64 function with a frame, `mov [rsp+8], rbx`. Decrypted game code is full of
/// them and ciphertext has them only by chance, which is what tells the two apart.</summary>
static constexpr uint8_t Prologue[] = { 0x48, 0x89, 0x5C, 0x24 };
// Counted over all the samples. The packed image has a few by chance or left in the clear (2.4.2's four windows
// hold 17 before the stub runs, 2.5's 16), a decrypted one hundreds (2.5's 362, with one window in its thunks).
static constexpr int PrologueThreshold = 64;
static constexpr size_t SampleSize = 0x10000;
static constexpr int SampleCount = 4;

/// <summary>
/// The entry point is a wrapper the packer put there: `sub rsp,28 / call stub / add rsp,28 / jmp CRT`. The stub
/// decrypts the half after its own call last of all, so these bytes turning up is the handover itself, and a
/// more exact signal than the image merely looking mostly decrypted.
/// </summary>
static constexpr uint8_t Handover[] = { 0x48, 0x83, 0xC4, 0x28, 0xE9 };
static constexpr size_t HandoverOffset = 9;

static constexpr DWORD TimeoutMs = 60000;
static constexpr DWORD CheckTimeoutMs = 300000;
static constexpr DWORD PollMs = 2;
// How long to let a 3.5+ menu tick before patching, so the packer's recheck runs on clean code while Core still
// patches as early as it can: measured on 3.5.1, 1s still died (and left a null call at frame 1) and 3s was clean
// over repeated runs, so 4s keeps a margin. Hooks then land while the menu is still on its login flow.
static constexpr DWORD TickSettleMs = 4000;

// 3.5 (CL-4000805) is the first build whose packer rechecks the code on the first tick after the menu map loads; up
// to 3.3 (CL-3942182) it only checks once as the load ends, so those patch at UEngine::Init / the engine coming up
// as they always have. The extra ticking wait is only for this changelist on, where frame-0 patches crash.
static constexpr uint32_t FirstRecheckChangelist = 4000805;

// 10.00 (CL-7704164 booted; CL-7658179 has the same four guards in its IDB, two of them on GMalloc +0x61E4F18) is
// the first whose server dies of an unset guard key: CL-7704164's guard at exe+0x6D26729 adds key +0x12861BA xor
// reference +0xFBBE4A to GMalloc +0x61DBE18. The stub leaves the key 0x2360A7C6 against 0x91DD4472, and the check
// that copies the reference in (exe+0x6FA2FF0, after its hash compare at +0x6C7BE40) never ran in a -nullrhi server:
// not in the ticks held before UEngine::Start, nor after it, with or without Core's patches. The other three keys
// are set by then (one by the stub, two by checks before Start). 9.41 has four such guards and boots without this.
//
// 13.00 (CL-13649278, #1199) has that guard in the game's own section: exe+0x16A132C adds key +0x429CE7A xor reference
// +0x391260A (0x129610A6, 0x5277C978) to GMalloc +0x8971CB0, 1.2 s into the held ticks; the other three are in the
// packer's. Only the keys may be set: the packer hashes the guards' own code, and with an add changed to NOPs a
// function it calls from the broadcast of the delegate at +0x836E638 jumps to a wrong address (exe+0x4165A240).
static constexpr uint32_t FirstUnsetGuardKeyChangelist = 7658179;

// 16.20 (CL-15987165) is the first build whose packer adds a periodic code-integrity checker that crashes the running
// server (GuardCodeCheckerCrash). 16.00/16.10 have the same family of check functions in .text but boot without this
// (d82d9feb4: the crash only appeared once the removed byte-patch neutraliser wrote to .text). Gated here so the crash
// guard is armed only on the builds known to have the live checker; it is harmless on any other build regardless.
static constexpr uint32_t FirstPeriodicCheckerChangelist = 15987165;

// Set from FCoreDelegates::OnFEngineLoopInitComplete's broadcast, on the game thread (WaitForCodeCheck).
static HANDLE GEngineLoopInitComplete = nullptr;

static void OnEngineLoopInitComplete()
{
    SetEvent(GEngineLoopInitComplete);
}

// A server holds UEngine::Start (RunBeforeEngineStart), so FEngineLoop::Init broadcasts OnFEngineLoopInitComplete
// as soon as the standalone world is up, before the redirect can bind to it (#835: 11.00's redirect waited forever).
// The server's Core sets this, named per process, when it patches the code and runs the held Start: past the check.
static HANDLE EngineStartedEvent()
{
    return CreateEventW(nullptr, TRUE, FALSE, std::format(L"Local\\CoreV2.UEngine.Start.{}", GetCurrentProcessId()).c_str());
}

// The build's changelist from its version string in .rdata ("++Fortnite+Release-3.5-CL-4000805"); 0 when missing.

static uint32_t BuildChangelist()
{
    static const uint32_t Changelist = []
    {
        // The first copy names the build ("++Fortnite+Release-4.5-CL-4166199") up to 4.5; 5.0 has the bare branch
        // name ("++Fortnite+Release-5.0") first, so the first copy with a changelist counts.
        static constexpr wchar_t Prefix[] = L"++Fortnite+";
        for (uintptr_t Found = Finder::FindReadOnly(Prefix, sizeof(Prefix) - sizeof(wchar_t)); Found; Found = Finder::FindReadOnlyAfter(Prefix, sizeof(Prefix) - sizeof(wchar_t), Found))
        {
            std::wstring Version;
            for (const wchar_t* Char = reinterpret_cast<const wchar_t*>(Found); Version.size() < 128 && Finder::IsReadable(Char, sizeof(wchar_t)) && *Char; ++Char)
            {
                Version.push_back(*Char);
            }
            const size_t At = Version.find(L"-CL-");
            if (At != std::wstring::npos)
            {
                return static_cast<uint32_t>(std::wcstoul(Version.c_str() + At + 4, nullptr, 10));
            }
        }
        return 0u;
    }();
    return Changelist;
}
namespace
{

    struct FImage
    {
        const uint8_t* Base = nullptr;
        const uint8_t* EntryPoint = nullptr;
        const uint8_t* Text = nullptr;
        size_t TextSize = 0;
        int TextSections = 0;
    };
}

static FImage Describe()
{
    FImage Image;
    const auto* Base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    if (!Base)
    {
        return Image;
    }

    const auto* DosHeader = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
    if (DosHeader->e_magic != IMAGE_DOS_SIGNATURE)
    {
        return Image;
    }

    const auto* NtHeaders = reinterpret_cast<const IMAGE_NT_HEADERS64*>(Base + DosHeader->e_lfanew);
    if (NtHeaders->Signature != IMAGE_NT_SIGNATURE)
    {
        return Image;
    }

    Image.Base = Base;
    Image.EntryPoint = Base + NtHeaders->OptionalHeader.AddressOfEntryPoint;

    const auto* Section = IMAGE_FIRST_SECTION(NtHeaders);
    for (WORD Index = 0; Index < NtHeaders->FileHeader.NumberOfSections; ++Index, ++Section)
    {
        if (memcmp(Section->Name, ".text", 6) != 0)
        {
            continue;
        }

        // Only the first .text holds the game; the second is the stub's own.
        if (++Image.TextSections == 1)
        {
            Image.Text = Base + Section->VirtualAddress;
            Image.TextSize = Section->SizeOfRawData;
        }
    }
    return Image;
}

static bool LooksDecrypted(const FImage& Image)
{
    if (!Image.Text || Image.TextSize < sizeof(Prologue))
    {
        return false;
    }

    // Spread the samples over .text, counting across all of them. Its first pages are reached before the rest and
    // a sample there would say "decrypted" early, and a single one further in is not enough either: a stretch of
    // the generated registration thunks that 2.5 has at .text+0x100000, where the one sample used to go, is all
    // `mov r9d, hash / lea rdx, name / lea rcx, slot / jmp` and holds no prologue at all.
    const size_t Length = Image.TextSize < SampleSize ? Image.TextSize : SampleSize;
    const size_t Room = Image.TextSize - Length;

    int Count = 0;
    for (int Sample = 1; Sample <= SampleCount; ++Sample)
    {
        const uint8_t* Bytes = Image.Text + Room * Sample / (SampleCount + 1);
        for (size_t At = 0; At + sizeof(Prologue) <= Length; ++At)
        {
            if (memcmp(Bytes + At, Prologue, sizeof(Prologue)) == 0 && ++Count >= PrologueThreshold)
            {
                return true;
            }
        }
    }
    return false;
}

static bool HandedOver(const FImage& Image)
{
    return Image.EntryPoint
        && memcmp(Image.EntryPoint + HandoverOffset, Handover, sizeof(Handover)) == 0;
}

static void (*GStart)() = nullptr;
static void (*GWhileDecrypting)() = nullptr;

static DWORD WINAPI Watch(LPVOID)
{
    const FImage Image = Describe();
    const DWORD Deadline = GetTickCount() + TimeoutMs;

    while (!HandedOver(Image) || !LooksDecrypted(Image))
    {
        if (GetTickCount() > Deadline)
        {
            Log::Error(L"Packed exe: the stub did not hand over within {}s, starting anyway", TimeoutMs / 1000);
            break;
        }
        Sleep(PollMs);
    }

    // Deliberately not holding the main thread still while Core starts. The handover means the stub has
    // finished, so what runs next is the CRT's own start-up, and everything Core hooks belongs to the engine
    // and is not reached until engine init. Suspending a thread that may hold the heap or loader lock while
    // Core allocates and patches is a real deadlock, and buys very little.
    Log::Info(L"Packed exe: the stub has handed over, starting Core");
    if (Finder::HasColdPieces())
    {
        Finder::WaitForDecryptedCode(GWhileDecrypting);
    }
    GStart();
    return 0;
}

static constexpr DWORD EngineTimeoutMs = 300000;
namespace
{

    using FEngineInit = void (*)(void* Engine, void* EngineLoop);

    // The engine classes whose Init is held: each class's vtable and the Init it had. An entry is complete before the
    // slot is swapped, and only ever added to, so the engine thread reads it without a lock.
    struct FHeldInit
    {
        void** VTable = nullptr;
        FEngineInit Original = nullptr;
        // Whether there was no engine yet once the slot was swapped, so that the engine can't have got past it.
        bool bInTime = false;
    };
}

// UEngine's virtuals go Init, Start, PreExit, ReleaseAudioDeviceManager, Tick (Engine.h); 3.5.1's are 0x4A to 0x4E.
static constexpr int32_t StartAfterInit = 1;
static constexpr int32_t TickAfterInit = 4;

static constexpr int32_t MaxHeldInits = 32;
static FHeldInit HeldInits[MaxHeldInits];
static std::atomic<int32_t> HeldInitCount = 0;

static void (*GBeforeEngineInit)() = nullptr;
static std::atomic<bool> bBeforeEngineInitRan = false;
static std::atomic<bool> bEngineAtInit = false;

// HoldEngineInit's: set once RunBeforeEngineInit has named the callback. The Init slots are swapped before it is,
// so an engine that gets to Init first waits for it there.
static HANDLE GBeforeEngineInitNamed = nullptr;

static void RunBeforeEngineInitOnce(const wchar_t* Where)
{
    if (GBeforeEngineInitNamed)
    {
        WaitForSingleObject(GBeforeEngineInitNamed, INFINITE);
    }
    if (!bBeforeEngineInitRan.exchange(true))
    {
        Log::Info(L"Packed exe: {}", Where);
        GBeforeEngineInit();
    }
}

static const FHeldInit* FindHeld(void** VTable)
{
    for (int32_t Index = 0; Index < HeldInitCount.load(); ++Index)
    {
        if (HeldInits[Index].VTable == VTable)
        {
            return &HeldInits[Index];
        }
    }
    return nullptr;
}

// UEngine::Init, entered from FEngineLoop::Init on the engine's own thread just after it set GEngine: the initial
// load the packer checks at the end of is over, and nothing of the engine's own start-up has run yet.
static void EngineInitHK(void* Engine, void* EngineLoop)
{
    bEngineAtInit = true;
    RunBeforeEngineInitOnce(L"the engine is about to initialise and the packer has checked its code; Core takes over here");

    const FHeldInit* Held = FindHeld(*reinterpret_cast<void***>(Engine));
    if (!Held)
    {
        Log::Fatal(L"Packed exe: UEngine::Init reached through a vtable Core didn't hold");
        return;
    }
    Held->Original(Engine, EngineLoop);
}

static const UObjectBase* ClassOf(const UObjectBase* Object)
{
    return reinterpret_cast<const UObjectBase*>(Object->GetClass());
}

static const UObjectBase* SuperOf(const UObjectBase* Class)
{
    return *reinterpret_cast<const UObjectBase* const*>(reinterpret_cast<uintptr_t>(Class) + ObjectLayout::Current.UStruct_SuperStruct);
}

// Visits every class default object there is so far. The engine makes the default objects of its native classes
// as their modules load, before FEngineLoop::Init creates GEngine from one of those classes. GUObjectArray is a
// fixed block, so reading it while the engine adds to it is safe.
template <typename FVisit>
static void ForEachDefaultObject(FVisit&& Visit)
{
    const FUObjectArray* Array = Natives::GUObjectArray;
    for (int32_t Index = 0; Array && Index < Array->GetObjectArrayNum(); ++Index)
    {
        const FUObjectItem* Item = Array->IndexToObject(Index);
        UObjectBase* Object = Item ? Item->Object : nullptr;
        if (Object && (Object->GetFlags() & RF_ClassDefaultObject) && Object->GetClass())
        {
            Visit(Object);
        }
    }
}

// The default object called Name, once the engine has made it.
static const UObjectBase* FindDefaultObject(const wchar_t* Name)
{
    const FName Wanted(Name, FNAME_Find);
    const UObjectBase* Found = nullptr;
    if (!Wanted.IsNone())
    {
        ForEachDefaultObject([&](UObjectBase* Object)
        {
            Found = !Found && Object->GetFName() == Wanted ? Object : Found;
        });
    }
    return Found;
}

// The class of the default object called Name, once the engine has made it.
static const UObjectBase* ClassOfDefaultObject(const wchar_t* Name)
{
    const UObjectBase* Found = FindDefaultObject(Name);
    return Found ? ClassOf(Found) : nullptr;
}

static void HoldInit(void** VTable, const std::wstring& Class)
{
    const int32_t Count = HeldInitCount.load();
    if (FindHeld(VTable) || Count >= MaxHeldInits)
    {
        return;
    }
    HeldInits[Count] = { VTable, reinterpret_cast<FEngineInit>(VTable[Natives::UEngine_InitIndex]) };
    HeldInitCount.store(Count + 1);
    Hooks::SwapVTable(L"UEngine::Init (" + Class + L")", VTable, Natives::UEngine_InitIndex, reinterpret_cast<void*>(&EngineInitHK));
    HeldInits[Count].bInTime = !*Natives::GEngine;
}

// UGameEngine::Start logs "Starting Game."; nothing overrides it but the game's own engine class, which calls it.
static uintptr_t FindGameEngineStart()
{
    for (const uintptr_t Reference : Finder::StringRefs(L"Starting Game."))
    {
        if (const uintptr_t Start = Finder::FunctionStart(Reference))
        {
            return Start;
        }
    }
    return 0;
}

// Holds Init in the engine classes' vtables as the exe has them, before the engine has made any object of those classes.
// The scan of the default objects (HoldInits) can only follow the engine: 13.40 with the disk busy made FortEngine's and
// GEngine and entered Init within the 5.5 s one pass took, and started as a client. UGameEngine's table is the one with its
// Start; the others share most of the 24 functions it holds once in the 40 slots after Start. The same in the images of
// 11.21, 11.31, 12.00, 12.21, 12.50, 12.61, 13.00 to 13.40 and 14.00: UFortEngine 19 or 21, UEngine 18, any other 1.
static void HoldInitsInImage()
{
    static constexpr int32_t Compared = 40;
    static constexpr int32_t MinShared = 10;
    for (void** const Slot : Finder::ReadOnlySlotsHolding(FindGameEngineStart()))
    {
        void** const GameEngine = Slot - (Natives::UEngine_InitIndex + StartAfterInit);
        for (void** const VTable : Finder::VTablesSharing(GameEngine, Natives::UEngine_InitIndex + StartAfterInit + 1, Compared, MinShared))
        {
            HoldInit(VTable, VTable == GameEngine ? L"GameEngine, from the exe" : L"an engine class, from the exe");
        }
    }
    if (HeldInitCount.load() < 2)
    {
        Log::Warning(L"Packed exe: {} engine vtables found in the exe, so the engine is held once its classes are up", HeldInitCount.load());
    }
}

// Holds Init in the vtable of every class there is so far that is Base or derives from it.
static void HoldInits(const UObjectBase* Base)
{
    ForEachDefaultObject([&](UObjectBase* Object)
    {
        bool bDerived = false;
        int32_t Depth = 0;
        for (const UObjectBase* Class = ClassOf(Object); Class && Depth < 64 && !bDerived; Class = SuperOf(Class), ++Depth)
        {
            bDerived = Class == Base;
        }
        if (bDerived)
        {
            HoldInit(*reinterpret_cast<void***>(Object), ClassOf(Object)->GetFName().ToStdString());
        }
    });
}

static bool IsEngineHeldInTime()
{
    const FHeldInit* const Held = *Natives::GEngine ? FindHeld(*reinterpret_cast<void***>(*Natives::GEngine)) : nullptr;
    return Held && Held->bInTime;
}

bool Packed::RunAfterStub(void (*Start)(), void (*WhileDecrypting)())
{
    const FImage Image = Describe();
    if (Image.TextSections < 2)
    {
        return false;
    }

    // 9.40 (CL-7315705) runs the stub from a TLS callback (0xD3C380, a jmp into the stub's register-saving entry), which
    // the loader calls before the launcher's LoadLibrary APCs, so the image is already decrypted and handed over here.
    // Core still starts on its own thread: this is DllMain on the main thread, before the CRT, and Core's waits for
    // GEngine (WaitForCodeCheck, RunBeforeEngineInit) would block the thread that has to create it (no log, no window).
    if (HandedOver(Image) && LooksDecrypted(Image))
    {
        Log::Info(L"Packed exe detected: the packer's stub has already decrypted the image (it ran before Core loaded)");
    }
    else
    {
        Log::Info(L"Packed exe detected: waiting for the packer's stub to decrypt the image");
    }
    GStart = Start;
    GWhileDecrypting = WhileDecrypting;

    const HANDLE Thread = CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr);
    if (!Thread)
    {
        Log::Error(L"Packed exe: could not start the watcher, starting Core now instead");
        return false;
    }

    CloseHandle(Thread);
    return true;
}

bool Packed::IsPacked()
{
    return Describe().TextSections >= 2;
}

bool Packed::ChecksCodeOnFirstTicks()
{
    return IsPacked() && BuildChangelist() >= FirstRecheckChangelist;
}

uint32_t Packed::Changelist()
{
    return BuildChangelist();
}

void Packed::WaitForCodeCheck(bool bUntilTicking)
{
    if (Describe().TextSections < 2)
    {
        return;
    }

    // GEngine is set in FEngineLoop::Init, the step after the initial load whose end the packer checks at, so the
    // engine existing means that first check has been and gone. Waiting on a timer instead would be guesswork: the
    // window is a phase of start-up, and how long the phase takes moves around between runs.
    if (!Natives::GEngine)
    {
        Log::Error(L"Packed exe: GEngine was never resolved, so enabling hooks without waiting for the packer");
        return;
    }

    Log::Info(L"Packed exe: holding the hooks until the engine has loaded, so the packer's check sees clean code");

    // No deadline that patches anyway: on a slow or busy PC the initial load has taken over 5 minutes (6.00 with
    // several servers running: GetGameData alone took 370 s), and patching before the packer's check crashes the
    // process. A load that never ends hangs either way, so the wait only says, once, that it is still waiting.
    const DWORD Deadline = GetTickCount() + CheckTimeoutMs;
    bool bReportedSlow = false;
    while (!*Natives::GEngine)
    {
        if (!bReportedSlow && GetTickCount() > Deadline)
        {
            bReportedSlow = true;
            Log::Warning(L"Packed exe: no engine after {}s; the load is slow, still holding the hooks until it is up", CheckTimeoutMs / 1000);
        }
        Sleep(PollMs);
    }

    // 3.5 checks the code again on the first tick after its menu map loads, so on those builds the engine merely being
    // up is too early. Wait on past it: until a world exists (the menu map is loading) and then a settle margin, which
    // puts that tick's check well before any patch. The margin only slows a packed client/launcher's menu by a few
    // seconds. The server doesn't wait here: it holds the engine at UEngine::Start instead (RunBeforeEngineStart).
    if (bUntilTicking && Natives::GWorld && BuildChangelist() >= FirstRecheckChangelist)
    {
        // That check is the packer's call at the end of FEngineLoop::Init, after GEngine->Start has loaded the menu map
        // and just before Init broadcasts FCoreDelegates::OnFEngineLoopInitComplete (8.40 CL-6005771 0x311611, 8.30
        // CL-5793395 0x30ECC1). The settle margin alone counts from the world appearing, so a menu load longer than it
        // patched before the check (#595: 8.40's Frontend took 4.3s past the world and the client crashed in the check).
        // Where the delegate is found, the hooks also wait for its broadcast.
        FSimpleMulticastDelegate* const InitComplete = FCoreDelegates::GetOnFEngineLoopInitComplete();
        while (!*Natives::GWorld)
        {
            if (!bReportedSlow && GetTickCount() > Deadline)
            {
                bReportedSlow = true;
                Log::Warning(L"Packed exe: no world after {}s; the load is slow, still holding the hooks until it is up", CheckTimeoutMs / 1000);
            }
            Sleep(PollMs);
        }
        const DWORD WorldUp = GetTickCount();

        // Bound once the world is up: Start is loading the menu map, past the modules that bind this delegate as they
        // start. The client and the redirect each bind one, so the two adds are serialised.
        bool bBound = false;
        if (InitComplete)
        {
            GEngineLoopInitComplete = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            const HANDLE AddLock = CreateMutexW(nullptr, FALSE, std::format(L"Local\\CoreV2.FCoreDelegates.{}", GetCurrentProcessId()).c_str());
            if (GEngineLoopInitComplete && AddLock)
            {
                WaitForSingleObject(AddLock, INFINITE);
                bBound = InitComplete->AddStatic(&OnEngineLoopInitComplete).IsValid();
                ReleaseMutex(AddLock);
            }
            if (AddLock)
            {
                CloseHandle(AddLock);
            }
        }

        if (bBound)
        {
            Log::Info(L"Packed exe: a world is up; holding the hooks until FEngineLoop::Init broadcasts FCoreDelegates::OnFEngineLoopInitComplete, after the packer's last check");
            const HANDLE EngineStarted = EngineStartedEvent();
            const HANDLE Signals[] = { GEngineLoopInitComplete, EngineStarted };
            const DWORD NumSignals = EngineStarted ? 2 : 1;
            DWORD Signalled = WaitForMultipleObjects(NumSignals, Signals, FALSE, CheckTimeoutMs);
            if (Signalled == WAIT_TIMEOUT)
            {
                Log::Warning(L"Packed exe: FEngineLoop::Init hasn't completed after {}s; the load is slow, still holding the hooks", CheckTimeoutMs / 1000);
                Signalled = WaitForMultipleObjects(NumSignals, Signals, FALSE, INFINITE);
            }
            if (EngineStarted)
            {
                CloseHandle(EngineStarted);
            }
            // Never sooner than the margin the builds were measured with (3.5.1: 1s past the world still died).
            const DWORD Elapsed = GetTickCount() - WorldUp;
            if (Signalled == WAIT_OBJECT_0 + 1)
            {
                Log::Info(L"Packed exe: the server's Core has started the held engine {}ms after the world came up, past FEngineLoop::Init", Elapsed);
            }
            else
            {
                Log::Info(L"Packed exe: FEngineLoop::Init has completed {}ms after the world came up", Elapsed);
            }
            if (Elapsed < TickSettleMs)
            {
                Sleep(TickSettleMs - Elapsed);
            }
        }
        else
        {
            // Neither the boot-timing string nor 4.1/4.2's shape found the broadcast: the settle margin is all there is,
            // and a menu load longer than it patches during the check (#595 on 8.40, #824 on 4.1/4.2 before their finder).
            // GFrameCounter isn't a safe stand-in for the end of Init: besides FEngineLoop::Tick (4.1 0x2A0244) a timed loop
            // increments it too (4.1 0x28AA0E0), as UE 4.20's FDefaultGameMoviePlayer::WaitForMovieToFinish, which Init
            // calls before the check, does.
            const DWORD Settle = TickSettleMs;
            Log::Info(L"Packed exe: a world is up; letting it tick {}ms past the menu-load check before patching", Settle);
            Sleep(Settle);
        }
    }

    Log::Info(L"Packed exe: the engine is up, so the packer has finished checking; enabling hooks now");
}

int32_t Packed::ArmGuardKeys()
{
    const std::vector<std::pair<uintptr_t, uintptr_t>>& Sections = Finder::ExecutableSections();
    if (!IsPacked() || BuildChangelist() < FirstUnsetGuardKeyChangelist || Sections.size() < 2)
    {
        return 0;
    }

    // The game's code is the first executable section and the packer's the second (.text and .text#2). The keys and
    // references are in the game's; a guard can be in either.
    const auto [GameBegin, GameEnd] = Sections.front();
    const auto GuardByte = [](uintptr_t Address) { return *reinterpret_cast<const uint8_t*>(Address); };
    const auto RipTarget = [](uintptr_t Instruction, size_t Length) { return Instruction + Length + *reinterpret_cast<const int32_t*>(Instruction + 2); };
    int32_t Guards = 0;
    int32_t Armed = 0;
    for (const auto& [SectionBegin, SectionEnd] : { Sections[0], Sections[1] })
    {
        uintptr_t ReadableEnd = SectionBegin;
        for (uintptr_t Site = SectionBegin; Site + 18 <= SectionEnd; ++Site)
        {
            // The packer may leave pages unreadable. Asked once per region: a query walks its region to the end, so one
            // per page took 18 s over 13.00's .text.
            if (Site + 18 > ReadableEnd)
            {
                MEMORY_BASIC_INFORMATION Region = {};
                if (!VirtualQuery(reinterpret_cast<const void*>(ReadableEnd), &Region, sizeof(Region)))
                {
                    break;
                }
                const bool bReadable = Region.State == MEM_COMMIT && !(Region.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE));
                ReadableEnd = reinterpret_cast<uintptr_t>(Region.BaseAddress) + Region.RegionSize;
                // Back to the same site: the next region may be needed too, or this one was skipped.
                Site = (bReadable ? Site : ReadableEnd) - 1;
                continue;
            }
            // mov r32, [rip+key]; xor r32, [rip+reference]; add [rip+global], r32, one register throughout.
            const uint8_t ModRm = GuardByte(Site + 1);
            if (GuardByte(Site) != 0x8B || (ModRm & 0xC7) != 0x05 || GuardByte(Site + 6) != 0x33 || GuardByte(Site + 7) != ModRm || GuardByte(Site + 12) != 0x01 || GuardByte(Site + 13) != ModRm)
            {
                continue;
            }
            const uintptr_t Key = RipTarget(Site, 6);
            const uintptr_t Reference = RipTarget(Site + 6, 6);
            const auto InGame = [&](uintptr_t Address) { return Address >= GameBegin && Address + 4 <= GameEnd; };
            // 16.00 (CL 15685441) has all four guards in the packer's section, and their keys and references too: exe+0xA0DCC58
            // adds key +0xA1371C5 xor reference +0xA203E8B to GMalloc, which a server that got past Init before the keys were
            // set died of 1.4 s into the held ticks.
            const auto InPacker = [&](uintptr_t Address) { return Finder::HasColdPieces() && Address >= Sections[1].first && Address + 4 <= Sections[1].second; };
            if ((!InGame(Key) && !InPacker(Key)) || (!InGame(Reference) && !InPacker(Reference)))
            {
                continue;
            }
            ++Guards;
            const uint32_t Expected = *reinterpret_cast<const uint32_t*>(Reference);
            if (*reinterpret_cast<const uint32_t*>(Key) == Expected)
            {
                continue;
            }
            const uint32_t Unset = *reinterpret_cast<const uint32_t*>(Key);
            DWORD Protection = 0;
            if (VirtualProtect(reinterpret_cast<void*>(Key), sizeof(uint32_t), PAGE_EXECUTE_READWRITE, &Protection))
            {
                *reinterpret_cast<uint32_t*>(Key) = Expected;
                VirtualProtect(reinterpret_cast<void*>(Key), sizeof(uint32_t), Protection, &Protection);
                FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(Key), sizeof(uint32_t));
                ++Armed;
                Log::Info(L"Packed exe: guard at +0x{:X} had its key +0x{:X} unset (0x{:08X} against +0x{:X}'s 0x{:08X}); set", Site - Finder::ImageBase(), Key - Finder::ImageBase(),
                    Unset, Reference - Finder::ImageBase(), Expected);
            }
        }
    }
    Log::Info(L"Packed exe: {} of the packer's {} guard keys were unset and are set now", Armed, Guards);
    return Armed;
}

// The inert tick the checkers' entries are repointed at, as machine code: `mov al, 1 ; ret`, i.e. bool(this, float)
// returning true. True so FTicker keeps the (now dead) entry rather than removing and perhaps re-adding it. Allocated
// once, executable, outside the image so nothing the packer hashes changes.
static constexpr uint8_t InertTickBytes[] = { 0xB0, 0x01, 0xC3 };
static void* GInertTick = nullptr;

int32_t Packed::DisablePeriodicCheckers()
{
    const std::vector<std::pair<uintptr_t, uintptr_t>>& Sections = Finder::ExecutableSections();
    if (!IsPacked() || BuildChangelist() < FirstPeriodicCheckerChangelist || Sections.empty())
    {
        return 0;
    }

    // Each checker is an FTicker delegate bool(this, float) whose function, in the game's .text, begins with the
    // packer's distinctive prologue: sub rsp,28h (48 83 EC 28) then test byte [rcx+13h],1 (F6 41 13 01), the object's
    // active flag. Its address is never taken by a lea in code — only stored in a dispatch table / delegate the ticker
    // holds — so the ticker reaches it through a pointer in data. Repointing that pointer at an inert stub stops the
    // checker being called at all, so it never scans .text and never takes its crash path. Only data is written (a
    // function pointer in the heap, .data or a .rdata table), never .text, so the checker that hashes .text sees nothing.
    static constexpr uint8_t CheckerPrologue[] = { 0x48, 0x83, 0xEC, 0x28, 0xF6, 0x41, 0x13, 0x01 };
    const auto [GameBegin, GameEnd] = Sections.front();
    const auto InGameText = [&](uintptr_t Target)
    {
        // Target <= GameEnd - width, not Target + width <= GameEnd: a scanned slot holding 0xFFFF...FF would overflow
        // the add, pass the bound and have the read below dereference a bad pointer (0xC6F38 crash, reading -1).
        return GameEnd >= sizeof(CheckerPrologue) && Target >= GameBegin && Target <= GameEnd - sizeof(CheckerPrologue);
    };
    const auto PointsAtChecker = [&](uintptr_t Target)
    {
        return InGameText(Target)
            && memcmp(reinterpret_cast<const void*>(Target), CheckerPrologue, sizeof(CheckerPrologue)) == 0;
    };
    // A slot that is itself code must never be overwritten: the pointer tables live in .rdata/.data/the heap, and the
    // packer re-flags sections to execute at runtime, so identify the real executable sections (from the PE header, not
    // the runtime page flags) and skip writing any slot inside them. Reading them is harmless.
    const auto InExecutableSection = [&](uintptr_t Slot)
    {
        for (const auto& [Begin, End] : Sections)
        {
            if (Slot >= Begin && Slot < End)
            {
                return true;
            }
        }
        return false;
    };

    if (!GInertTick)
    {
        void* const Stub = VirtualAlloc(nullptr, sizeof(InertTickBytes), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!Stub)
        {
            Log::Error(L"Packed exe: could not allocate the inert tick stub for the periodic code checkers");
            return 0;
        }
        memcpy(Stub, InertTickBytes, sizeof(InertTickBytes));
        FlushInstructionCache(GetCurrentProcess(), Stub, sizeof(InertTickBytes));
        GInertTick = Stub;
    }
    const uintptr_t Inert = reinterpret_cast<uintptr_t>(GInertTick);

    // Walk committed, readable memory (the heap, .data and .rdata) for a stored pointer to a checker function, and swap
    // it for the stub. Any readable protection counts, execute-flagged included: this is a packer, and it re-flags its
    // sections to execute-read at runtime, so a non-executable-only filter (the first attempt) skipped .rdata and found
    // nothing. A code slot is never written — the prologue match all but rules out a false hit in data, and a slot
    // inside a real executable section is skipped outright. Candidates (a slot pointing into .text but not matching the
    // prologue) are counted so a 0-redirect boot says whether the scan reached the right memory at all.
    SYSTEM_INFO SystemInfo = {};
    GetSystemInfo(&SystemInfo);
    uintptr_t Address = reinterpret_cast<uintptr_t>(SystemInfo.lpMinimumApplicationAddress);
    const uintptr_t Ceiling = reinterpret_cast<uintptr_t>(SystemInfo.lpMaximumApplicationAddress);
    int32_t Patched = 0;
    int32_t Candidates = 0;
    MEMORY_BASIC_INFORMATION Region = {};
    while (Address < Ceiling && VirtualQuery(reinterpret_cast<const void*>(Address), &Region, sizeof(Region)))
    {
        const uintptr_t RegionBegin = reinterpret_cast<uintptr_t>(Region.BaseAddress);
        const uintptr_t RegionEnd = RegionBegin + Region.RegionSize;
        const DWORD Access = Region.Protect & 0xFF;
        const bool bReadable = Region.State == MEM_COMMIT
            && (Region.Type == MEM_PRIVATE || Region.Type == MEM_IMAGE)
            && !(Region.Protect & (PAGE_GUARD | PAGE_NOACCESS))
            && (Access == PAGE_READONLY || Access == PAGE_READWRITE || Access == PAGE_WRITECOPY
                || Access == PAGE_EXECUTE_READ || Access == PAGE_EXECUTE_READWRITE || Access == PAGE_EXECUTE_WRITECOPY);
        if (bReadable)
        {
            for (uintptr_t Slot = RegionBegin; Slot + sizeof(uintptr_t) <= RegionEnd; Slot += sizeof(uintptr_t))
            {
                const uintptr_t Value = *reinterpret_cast<const uintptr_t*>(Slot);
                if (!InGameText(Value))
                {
                    continue;
                }
                ++Candidates;
                if (!PointsAtChecker(Value) || InExecutableSection(Slot))
                {
                    continue;
                }
                DWORD Protection = 0;
                if (VirtualProtect(reinterpret_cast<void*>(Slot), sizeof(uintptr_t), PAGE_READWRITE, &Protection))
                {
                    *reinterpret_cast<uintptr_t*>(Slot) = Inert;
                    VirtualProtect(reinterpret_cast<void*>(Slot), sizeof(uintptr_t), Protection, &Protection);
                    ++Patched;
                }
            }
        }
        Address = RegionEnd > RegionBegin ? RegionEnd : Address + SystemInfo.dwPageSize;
    }

    Log::Info(L"Packed exe: {} periodic code checker entr{} redirected to an inert tick ({} code pointer candidate{} seen)",
        Patched, Patched == 1 ? L"y" : L"ies", Candidates, Candidates == 1 ? L"" : L"s");
    return Patched;
}

// HoldEngineInit's: the engine class's base, and the thread that keeps holding its subclasses' Inits (as
// RunBeforeEngineInit's own loop does) while the caller resolves the rest.
static const UObjectBase* GHeldEngineBase = nullptr;
static HANDLE GHoldInitsThread = nullptr;

// The base class's default object exists a few seconds before the engine does (11.00: GameEngine's 3 s before
// FortEngine's), and the config's subclass may only appear just before GEngine is set, so the scan repeats until
// then. Nothing the engine broadcasts marks that moment. A PC with a busy disk or processor takes more than
// EngineTimeoutMs to load: giving up then lets the engine initialise as a client, or crashes the start-up
// (13.00: 0xC0000005 at +0x1BDD4BC, 24 s later), so the wait goes on, with a warning.
static void HoldInitsUntilEngine(const UObjectBase* Base)
{
    const DWORD Started = GetTickCount();
    bool bWarned = false;
    while (!*Natives::GEngine)
    {
        if (!bWarned && GetTickCount() - Started > EngineTimeoutMs)
        {
            bWarned = true;
            Log::Warning(L"Packed exe: no engine after {}s; the load is slow, still holding UEngine::Init", EngineTimeoutMs / 1000);
        }
        HoldInits(Base);
        Sleep(PollMs);
    }
}

static DWORD WINAPI HoldInitsThread(void*)
{
    HoldInitsUntilEngine(GHeldEngineBase);
    return 0;
}

static const UObjectBase* FindEngineBase(const wchar_t* EngineDefaultObject)
{
    const DWORD Started = GetTickCount();
    bool bWarned = false;
    const UObjectBase* Base = nullptr;
    while (!(Base = ClassOfDefaultObject(EngineDefaultObject)))
    {
        if (*Natives::GEngine)
        {
            Log::Error(L"Packed exe: {} not found before the engine was created", EngineDefaultObject);
            return nullptr;
        }
        if (!bWarned && GetTickCount() - Started > EngineTimeoutMs)
        {
            bWarned = true;
            Log::Warning(L"Packed exe: no {} after {}s; the load is slow, still waiting for it", EngineDefaultObject, EngineTimeoutMs / 1000);
        }
        Sleep(1);
    }
    return Base;
}

namespace
{
    using FEngineStart = void (*)(void* Engine);
    using FEngineTick = void (*)(void* Engine, float DeltaSeconds, bool bIdleMode);
}

// Set before the slots are swapped, and only used on the engine's thread after.
static FEngineStart GHeldStart = nullptr;
static FEngineTick GHeldTick = nullptr;
static std::atomic<void (*)()> GBeforeEngineStart = nullptr;
// HoldMissedEngine's: the engine was past its Init when its Start was held.
static std::atomic<bool> bInitMissed = false;
static bool bStartHeld = false;
static bool bStarted = false;
static uint32_t HeldFrames = 0;
static DWORD FirstHeldFrame = 0;

// UEngine::Start, FEngineLoop::Init's last call on the engine before its main loop: UGameEngine::Start has the game
// instance browse to the default map. Held, the engine goes into its loop with the empty world
// UGameInstance::InitializeStandalone made, and nothing of the server's has loaded, listened or registered yet.
static void EngineStartHK(void* Engine)
{
    bStartHeld = true;
    Log::Info(L"Packed exe: holding the engine at UEngine::Start, so its first ticks run on unpatched code for the packer's check");
}

// UEngine::Tick, called by FEngineLoop::Tick every frame. While Start is held it counts the frames the engine runs
// without a map, and once they are past the packer's check (and a settle margin, as the client has) runs Core's
// callback and then the held Start at the top of the frame: where the engine's own travel loads a map
// (UGameEngine::Tick's TickWorldTravel), so the frame goes on to tick the world Start loaded.
static void EngineTickHK(void* Engine, float DeltaSeconds, bool bIdleMode)
{
    if (!bStartHeld && bInitMissed)
    {
        // FEngineLoop::Init (13.40 0x91B8B0) calls Init and Start, and only the main loop (0x91C240) Tick, so Start had run
        // before it was held.
        Log::Fatal(L"This server can't run: Fortnite had already started as a game client before Core could make it a server. That happens when the PC is very busy, "
            L"usually the disk (a download, an unpacking, a virus scan). Start the server again once the PC has less to do.");
    }
    if (bStartHeld && !bStarted && GBeforeEngineStart.load())
    {
        const DWORD Now = GetTickCount();
        if (HeldFrames++ == 0)
        {
            FirstHeldFrame = Now;
            Log::Info(L"Packed exe: the engine is ticking without a map; letting it run {}ms past the packer's check before patching", TickSettleMs);
        }
        if (HeldFrames > 1 && Now - FirstHeldFrame >= TickSettleMs)
        {
            bStarted = true;
            Log::Info(L"Packed exe: {} frames past the packer's check; Core patches the code and starts the engine", HeldFrames);
            GBeforeEngineStart.load()();
            // Left open, so a redirect that opens it later still finds it set.
            if (const HANDLE EngineStarted = EngineStartedEvent())
            {
                SetEvent(EngineStarted);
            }
            GHeldStart(Engine);
        }
    }
    GHeldTick(Engine, DeltaSeconds, bIdleMode);
}

// Swaps the engine's Start and Tick slots, once: a second swap would take Core's own function for the engine's. When the
// Init was missed, Core's thread and the engine's can both come here. False when the slots aren't where they should be.
static bool HoldEngineStart()
{
    static std::mutex Mutex;
    const std::lock_guard<std::mutex> Lock(Mutex);
    if (GHeldTick)
    {
        return GHeldStart != nullptr;
    }

    UObjectBase* Engine = Natives::GEngine ? reinterpret_cast<UObjectBase*>(*Natives::GEngine) : nullptr;
    const UObjectBase* GameEngine = FindDefaultObject(L"Default__GameEngine");
    if (!Engine || !GameEngine || Natives::UEngine_InitIndex < 0 || !Natives::UGameEngine_Tick)
    {
        Log::Error(L"Packed exe: the engine, GameEngine's default object, UEngine::Init's slot or UGameEngine::Tick is missing, so Core can't hold the engine at UEngine::Start");
        return false;
    }

    // The slots, checked against UGameEngine's own vtable: its Start logs "Starting Game." and its Tick is the one the
    // finders resolved. The engine's own class (FortEngine) overrides both and calls these.
    void** const GameEngineVTable = *reinterpret_cast<void** const*>(GameEngine);
    const int32_t StartIndex = Natives::UEngine_InitIndex + StartAfterInit;
    const int32_t TickIndex = Natives::UEngine_InitIndex + TickAfterInit;
    const uintptr_t GameEngineStart = FindGameEngineStart();
    if (!GameEngineStart || reinterpret_cast<uintptr_t>(GameEngineVTable[StartIndex]) != GameEngineStart
        || GameEngineVTable[TickIndex] != reinterpret_cast<void*>(Natives::UGameEngine_Tick))
    {
        Log::Error(L"Packed exe: UGameEngine's vtable has no Start at slot 0x{:X} or no Tick at slot 0x{:X}, so Core can't hold the engine at UEngine::Start", StartIndex, TickIndex);
        return false;
    }

    void** const VTable = *reinterpret_cast<void** const*>(Engine);
    const std::wstring EngineClass = ClassOf(Engine)->GetFName().ToStdString();
    return Hooks::SwapVTable(L"UEngine::Tick (" + EngineClass + L")", VTable, TickIndex, reinterpret_cast<void*>(&EngineTickHK), reinterpret_cast<void**>(&GHeldTick))
        && Hooks::SwapVTable(L"UEngine::Start (" + EngineClass + L")", VTable, StartIndex, reinterpret_cast<void*>(&EngineStartHK), reinterpret_cast<void**>(&GHeldStart));
}

// The engine got past its Init before Core held it. From 3.5 on its Start, which loads the menu, is held at once, while Core
// is still resolving: a server made late (Server/Boot.cpp's fallback) then still gets its own map. An engine that ticks
// without having come through Start is past that as well, and the server ends there with a message.
static void HoldMissedEngine()
{
    if (Packed::ChecksCodeOnFirstTicks() && HoldEngineStart())
    {
        bInitMissed = true;
    }
}

// Whether the caller is the one to make the engine a server: false when the engine did come through a held Init after all
// (GEngine is set just before Init is called) and has run the callback itself.
static bool TakeOverMissedInit()
{
    if (bEngineAtInit)
    {
        return false;
    }
    HoldMissedEngine();
    if (bEngineAtInit || bBeforeEngineInitRan.exchange(true))
    {
        return false;
    }
    Log::Error(L"Packed exe: the engine was created before Core could hold its Init");
    return true;
}

bool Packed::HoldEngineInitInImage()
{
    if (!Natives::GEngine || Natives::UEngine_InitIndex < 0)
    {
        return false;
    }
    GBeforeEngineInitNamed = GBeforeEngineInitNamed ? GBeforeEngineInitNamed : CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (GBeforeEngineInitNamed)
    {
        HoldInitsInImage();
    }
    return HeldInitCount.load() > 0;
}

bool Packed::HoldEngineInit(const wchar_t* EngineDefaultObject)
{
    if (!Natives::GEngine || !Natives::GUObjectArray || Natives::UEngine_InitIndex < 0)
    {
        Log::Error(L"Packed exe: GEngine, GUObjectArray or UEngine::Init's slot is missing, so Core can't stop the engine before it initialises");
        return false;
    }

    GBeforeEngineInitNamed = GBeforeEngineInitNamed ? GBeforeEngineInitNamed : CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!GBeforeEngineInitNamed)
    {
        Log::Error(L"Packed exe: no event for the engine to wait for, so Core holds its Init after resolving the rest");
        return false;
    }
    if (!HeldInitCount.load())
    {
        HoldInitsInImage();
    }

    const UObjectBase* Base = FindEngineBase(EngineDefaultObject);
    if (!Base)
    {
        // The engine was created during the search.
        if (!IsEngineHeldInTime())
        {
            HoldMissedEngine();
        }
        return false;
    }

    HoldInits(Base);
    if (*Natives::GEngine && !IsEngineHeldInTime())
    {
        Log::Error(L"Packed exe: the engine was created before Core could hold its Init");
        HoldMissedEngine();
        return false;
    }
    GHeldEngineBase = Base;
    GHoldInitsThread = CreateThread(nullptr, 0, &HoldInitsThread, nullptr, 0, nullptr);
    if (!GHoldInitsThread)
    {
        GHeldEngineBase = nullptr;
        Log::Error(L"Packed exe: no thread to keep holding the engine's Init, so Core holds it after resolving the rest");
        return false;
    }
    Log::Info(L"Packed exe: holding the engine at UEngine::Init until Core has resolved the rest ({} engine classes so far)", HeldInitCount.load());
    return true;
}

bool Packed::RunBeforeEngineInit(const wchar_t* EngineDefaultObject, void (*Callback)())
{
    if (!Natives::GEngine || !Natives::GUObjectArray || Natives::UEngine_InitIndex < 0)
    {
        Log::Error(L"Packed exe: GEngine, GUObjectArray or UEngine::Init's slot is missing, so Core can't stop the engine before it initialises");
        return false;
    }
    GBeforeEngineInit = Callback;
    if (GBeforeEngineInitNamed)
    {
        SetEvent(GBeforeEngineInitNamed);
    }

    // The engine's class and so its vtable exist before the engine does: GEngine is made from the class the config
    // names (Fortnite's FortEngine), a subclass of the one named here. Its Init slot is data, not code, so swapping it
    // leaves the code the packer checks as it is, and holds the engine at a fixed point after that check: Init is
    // FEngineLoop::Init's next virtual call on the engine after it sets GEngine (Finder::ResolveEngineInit). Every
    // subclass is held, since which one the config names isn't known here, and the scan repeats until the engine
    // exists, as a module loaded later can add one.
    if (GHoldInitsThread)
    {
        WaitForSingleObject(GHoldInitsThread, INFINITE);
        CloseHandle(GHoldInitsThread);
        GHoldInitsThread = nullptr;
    }
    else
    {
        const UObjectBase* Base = FindEngineBase(EngineDefaultObject);
        if (!Base)
        {
            return IsEngineHeldInTime() || !TakeOverMissedInit();
        }

        HoldInits(Base);
        if (*Natives::GEngine && !IsEngineHeldInTime())
        {
            return !TakeOverMissedInit();
        }
        Log::Info(L"Packed exe: holding the engine at UEngine::Init until the packer has checked its code ({} engine classes so far)", HeldInitCount.load());

        HoldInitsUntilEngine(Base);
    }

    // Should the engine be of a class that appeared between the last scan and its creation, or was held only after it, the
    // caller makes it a server late, which races the engine's Init but beats leaving the server a client.
    const std::wstring EngineClass = ClassOf(reinterpret_cast<const UObjectBase*>(*Natives::GEngine))->GetFName().ToStdString();
    if (!IsEngineHeldInTime())
    {
        Log::Error(L"Packed exe: the engine is a {}, whose Init Core didn't hold in time", EngineClass);
        return !TakeOverMissedInit();
    }
    Log::Info(L"Packed exe: the engine is a {}, held at its Init", EngineClass);
    return true;
}

bool Packed::RunBeforeEngineStart(void (*Callback)())
{
    GBeforeEngineStart = Callback;
    return HoldEngineStart();
}
