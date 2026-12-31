#include "pch.h"
#include "IPlatformFilePak.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Finder.h"
#include "HAL/PlatformFilemanager.h"
#include "IO/IoDispatcher.h"
#include "Hooks.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreDelegates.h"
#include "Natives.h"
#include "Packed.h"

#include <atomic>
#include <cwchar>

// Only MountServerAssets, which the server runs after PreInit. The signing takeover and its thunks run in CoreRedirect
// as the stub hands over, before its runtime finders (GMalloc and FMsg::Logf_Internal on 8.51 to 9.30), so they write
// Core's log directly.
DEFINE_LOG_CATEGORY_STATIC(LogPakFile, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogPakFile)

// 8.40 (CL-6005771) takes UE 4.24's pak signing: FChunkCacheWorker's constructor (0x2873FD0) empties the chunk
// hashes when the master signature doesn't decrypt to the SHA-1 of them under the build's key, and
// FPakFile::SetupSignedPakReader (0x288A200) then gives no reader ("Unable to create pak handle", "pak is invalid").
// 8.30 (CL-5793395) only broadcast that failure and read the pak, which is how the zeroed master signature of the
// .sig beside Core's pak got through; only Epic's private key can make one 8.40 accepts.
static constexpr uint32_t FirstRejectingMasterSignatureChangelist = 6005771;

// The name Core-Launcher installs the build's server assets pak under, in the build's Content/Paks.
static constexpr const wchar_t* ServerAssetsPakName = L"pakchunkCoreServerAssets-WindowsClient_P.pak";

// A player's own paks (skins and so on), which Core-Launcher puts in Content/Paks/CoreUserPaks while that player's client
// runs, as pakchunkCoreUserPak-<id>_<n>_P.pak.
static constexpr const wchar_t* UserPakPrefix = L"pakchunkcoreuserpak-";

// FPakPlatformFile::GetPakOrderFromPakFilePath's order for a pak in FPaths::ProjectContentDir() that isn't
// "Paks/<Project>-*", as PreInit gives it; Mount adds the _P.pak bonus that puts it over the game's own paks.
static constexpr uint32_t ProjectContentPakOrder = 3;

// The project's Content/Paks, where PreInit mounts the game's paks from: the exe is in <Project>/Binaries/Win64.
static FString ProjectPaksDir()
{
    wchar_t ExePath[MAX_PATH] = {};
    wchar_t PaksDir[MAX_PATH] = {};
    const DWORD Length = GetModuleFileNameW(nullptr, ExePath, MAX_PATH);
    FString Path(ExePath);
    Path = Path.Left(Path.Find(L"\\", ESearchCase::IgnoreCase, ESearchDir::FromEnd) + 1) + TEXT("..\\..\\Content\\Paks\\");
    if (!Length || Length == MAX_PATH || !GetFullPathNameW(*Path, MAX_PATH, PaksDir, nullptr))
    {
        return FString();
    }
    return FString(PaksDir);
}

// The file's size in bytes, or -1: logged beside each Core pak mount so a report shows whether the installed pak is
// the one Core-ServerAssets' manifest lists (its "size"), e.g. when a mounted pak serves none of its assets (#823).
static int64_t PakFileSize(const wchar_t* Path)
{
    WIN32_FILE_ATTRIBUTE_DATA Data = {};
    if (!GetFileAttributesExW(Path, GetFileExInfoStandard, &Data))
    {
        return -1;
    }
    return (static_cast<int64_t>(Data.nFileSizeHigh) << 32) | Data.nFileSizeLow;
}

static bool HasPakExtension(const wchar_t* Name)
{
    const size_t Len = Name ? wcslen(Name) : 0;
    return Len >= 4 && _wcsicmp(Name + Len - 4, L".pak") == 0;
}

// The lowercased file name (after the last separator) of a pak path, for case-insensitive comparison.
static FString LowerBaseName(const wchar_t* Path)
{
    const wchar_t* Name = Path;
    for (const wchar_t* C = Path; C && *C; ++C)
    {
        if (*C == L'\\' || *C == L'/')
        {
            Name = C + 1;
        }
    }
    return FString(Name).ToLower();
}

// FString has no operator== in this tree, so compare the (already lowercased) names through their buffers.
static bool ContainsName(const TArray<FString>& Names, const FString& Name)
{
    for (const FString& Existing : Names)
    {
        if (wcscmp(*Existing, *Name) == 0)
        {
            return true;
        }
    }
    return false;
}

// Every *.pak under Dir and its subfolders (Dir ends with a backslash).
static void FindPaksRecursively(const FString& Dir, TArray<FString>& OutPaks)
{
    if (Dir.Len() == 0)
    {
        return;
    }
    WIN32_FIND_DATAW Find = {};
    const FString Search = Dir + TEXT("*");
    const HANDLE Handle = FindFirstFileW(*Search, &Find);
    if (Handle == INVALID_HANDLE_VALUE)
    {
        return;
    }
    do
    {
        if (wcscmp(Find.cFileName, L".") == 0 || wcscmp(Find.cFileName, L"..") == 0)
        {
            continue;
        }
        if (Find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            FindPaksRecursively(Dir + Find.cFileName + TEXT("\\"), OutPaks);
        }
        else if (HasPakExtension(Find.cFileName))
        {
            OutPaks.Add(Dir + Find.cFileName);
        }
    } while (FindNextFileW(Handle, &Find));
    FindClose(Handle);
}

// Adds the lowercased base name of the pak path FString at String (wchar_t* Data at +0x0, int32 ArrayNum at +0x8) to
// Out; false, adding nothing, when String holds no readable, terminated *.pak path.
static bool AddFStringBaseName(const uint8_t* String, TArray<FString>& Out)
{
    if (!String || !Finder::IsReadable(String, 0x10))
    {
        return false;
    }
    const wchar_t* const Name = *reinterpret_cast<const wchar_t* const*>(String + 0x0);
    const int32_t NameLen = *reinterpret_cast<const int32_t*>(String + 0x8);
    if (!Name || NameLen <= 1 || NameLen > 1024 || !Finder::IsReadable(Name, static_cast<size_t>(NameLen) * sizeof(wchar_t))
        || Name[NameLen - 1] != L'\0' || !HasPakExtension(Name))
    {
        return false;
    }
    Out.Add(LowerBaseName(Name));
    return true;
}

// A TArray at Base+Offset (Data at +0x0, ArrayNum at +0x8): its data and count, or false when it can't be read.
static bool ReadArray(const uint8_t* Base, ptrdiff_t Offset, size_t Stride, const uint8_t*& OutData, int32_t& OutNum)
{
    OutData = *reinterpret_cast<const uint8_t* const*>(Base + Offset);
    OutNum = *reinterpret_cast<const int32_t*>(Base + Offset + 0x8);
    if (OutNum == 0)
    {
        return true;
    }
    return OutData && OutNum > 0 && OutNum <= 8192 && Finder::IsReadable(OutData, static_cast<size_t>(OutNum) * Stride);
}

// The engine's own record of PakPlatformFile's paks, as lowercased base names: OutMounted from PakFiles (the paks it
// mounted) and OutPending from PendingEncryptedPakFiles (the ones it deferred until their AES key is registered).
// False when either list can't be read, so the caller mounts nothing rather than risk a duplicate of Epic's paks.
// Layouts, checked on 8.40 in FPakPlatformFile::Mount (0x2883A10), the same as 21.40's:
// - PakFiles: TArray<FPakListEntry> at +0x10; FPakListEntry { uint32 ReadOrder; FPakFile* PakFile } (stride 0x10,
//   Mount's add at 0x2883E6C). On UE 4.22 FPakFile has no IPakFile base and begins with its PakFilename FString (its
//   ctor 0x2874F90 builds it at +0x0). 12.00 (CL-11556442, UE 4.24) gave FPakFile a vtable: its ctor (0xffff8008926a5210
//   in the 12.00 IDB) stores the vtable at +0x0 and PakFilename at +0x8, so the name is read at +0x0 first, then +0x8.
//   Before that fallback every 12.00 game pak was read as unmounted and mounted a second time.
//   15.00 (CL-14835335) counts references to it: its ctor (0x4A06C70) has the count at +0x8, a second vtable at +0x10 and
//   PakFilename at +0x18.
// - PendingEncryptedPakFiles: TArray<FPakListDeferredEntry> at +0x20; FPakListDeferredEntry { FString Filename;
//   FString Path; uint32 ReadOrder; FGuid EncryptionKeyGuid; int32 PakchunkIndex } (stride 0x38, Mount's add after
//   its "Deferring mount of pak" log at 0x2883F86).
static bool ReadEnginePakRecord(FPakPlatformFile* PakPlatformFile, TArray<FString>& OutMounted, TArray<FString>& OutPending)
{
    const uint8_t* const Base = reinterpret_cast<const uint8_t*>(PakPlatformFile);
    const uint8_t* Data = nullptr;
    int32_t Num = 0;
    if (!ReadArray(Base, 0x10, 0x10, Data, Num) || Num == 0)
    {
        return false;  // the engine's own paks are always mounted by now; an empty or unreadable list is wrong
    }
    for (int32_t i = 0; i < Num; ++i)
    {
        const uint8_t* const Pak = *reinterpret_cast<const uint8_t* const*>(Data + static_cast<size_t>(i) * 0x10 + 0x8);
        if (!AddFStringBaseName(Pak, OutMounted) && Pak && !AddFStringBaseName(Pak + 0x8, OutMounted))
        {
            AddFStringBaseName(Pak + 0x18, OutMounted);
        }
    }

    if (!ReadArray(Base, 0x20, 0x38, Data, Num))
    {
        return false;
    }
    for (int32_t i = 0; i < Num; ++i)
    {
        AddFStringBaseName(Data + static_cast<size_t>(i) * 0x38, OutPending);
    }
    return true;
}

// FPakPlatformFile_vtbl slot 25 (+0xC8) is OpenRead (21.40 FPakPlatformFile_vtbl order). CoreRedirect takes it over
// rather than Initialize/InitializeAfterSetActive because those are called on the concrete FPakPlatformFile* on this
// build (not through the vtable), while file operations always go through IPlatformFile*. OpenRead specifically,
// because it is the first method the engine routes through the pak platform file (its first FileExists lands much
// later), so the pak-signing takeover happens as early as the vtable allows.
static constexpr int32_t OpenReadSlot = 25;

// FPakPlatformFile_vtbl slot 8 (+0x40) is InitializeNewAsyncIO (21.40 order; 9.00 0x2A285F0), which makes the
// FPakPrecacher. FPlatformFileManager::InitializeNewAsyncIO calls it through the vtable, after the pak platform file
// is set active.
static constexpr int32_t InitializeNewAsyncIOSlot = 8;
namespace
{

    using FOpenRead = void* (*)(FPakPlatformFile*, const wchar_t*, bool);
}

static FOpenRead OriginalOpenRead = nullptr;
static bool bPakSigningTurnedOff = false;
namespace
{

    using FInitializeNewAsyncIO = void (*)(FPakPlatformFile*);
}

static FInitializeNewAsyncIO OriginalInitializeNewAsyncIO = nullptr;

// 9.00+: FPakPrecacher::Init(LowerLevel, GetPakSigningKey()) hands the precacher the signing key whatever bSigned is,
// so it loads each pak's .sig and checks every block it reads. Core's paks have no signatures it accepts
// (GetPakSignatureFile caches none for them), and DoSignatureCheck (0x2A22990) reads their null
// FPakSignatureFile's ChunkHashes (0x2A22ADF): the crash on the first async read of the server assets pak (#656).
// Epic never mounts a pak whose .sig is invalid, so it never gets there. With signing off, the precacher drops its
// key as well (both of its readers test the TSharedPtr's object), so no pak's signatures are loaded or checked.
static void ClearPakPrecacherSigningKey()
{
    uint8_t* const Precacher = Natives::FPakPrecacher_PakPrecacherSingleton ? *Natives::FPakPrecacher_PakPrecacherSingleton : nullptr;
    if (!Precacher)
    {
        return;
    }
    if (Natives::FPakPrecacher_SigningKey >= 0)
    {
        void*& SigningKey = *reinterpret_cast<void**>(Precacher + Natives::FPakPrecacher_SigningKey);
        if (SigningKey)
        {
            SigningKey = nullptr;  // the reference controller stays, so the precacher's destructor still releases the key
            Log::Info(L"Pak signing: turned off on the pak precacher, so it checks no pak's signatures");
        }
    }
    else if (Natives::FPakPrecacher_bEnableSignatureChecks >= 0)
    {
        // 11.00+: RegisterPakFile loads every pak's signatures regardless; this flag alone keeps DoSignatureCheck
        // (0x2FB9F50) from reading Core's paks' null FPakSignatureFile (exe+0x2FBA091, reading 0x30).
        bool& bEnableSignatureChecks = *reinterpret_cast<bool*>(Precacher + Natives::FPakPrecacher_bEnableSignatureChecks);
        if (bEnableSignatureChecks)
        {
            bEnableSignatureChecks = false;
            Log::Info(L"Pak signing: turned off on the pak precacher, so it checks no pak's signatures");
        }
    }
}

// From 12.60 (CL-13315662) the launcher's config pak is combined into the loaded inis instead of being left to the config
// hierarchy:
// - 12.60 and 12.61 still have the NoRedist/ expansion the pak's paths are made for, but their FPakPlatformFile::Initialize
//   mounts only *pakChunkEarly-*.pak at start-up (12.60 wildcard at 0x7FF615ECC310), so the takeover's first OpenRead races
//   AppInit's FConfigCacheIni::InitializeConfigSystem (0x7FF618615B20) on the engine thread.
// - From 13.00 (CL-13649278) the hierarchy never asks for those paths, whenever the pak is mounted: {PROJECT}/Config/
//   expands to {RESTRICTEDPROJECT_NR}/Config/ (Restricted/NoRedist), no longer to Config/NoRedist/ (14.20 table 0x8A63B90).
// Earlier builds keep their path.
static constexpr uint32_t FirstLateConfigPakChangelist = 13315662;

// 15.50 (CL-15526472): the engine starts only after CoreRedirect's finders, its first OpenRead 3.5 s past the handover.
static constexpr uint32_t FirstLateAllocatorChangelist = 15526472;

// The launcher's config pak (Core-Launcher ConfigPak, mount point ../../../), in the order the config hierarchy reads
// them ({PROJECT}{ED}Default{TYPE}.ini, then {PROJECT}{ED}{PLATFORM}/{PLATFORM}{TYPE}.ini, {ED} = NoRedist/), and the
// loaded ini each one is a layer of.
namespace
{
    struct FConfigPakIni
    {
        const wchar_t* Path;
        bool bEngineIni;
    };
}
static constexpr FConfigPakIni ConfigPakInis[] = {
    { L"../../../FortniteGame/Config/NoRedist/DefaultEngine.ini", true },
    { L"../../../FortniteGame/Config/NoRedist/DefaultGame.ini", false },
    { L"../../../FortniteGame/Config/NoRedist/Windows/WindowsGame.ini", false },
};

// The file's text read through the pak platform file, as FFileHelper::LoadFileToString would give it (UTF-8, BOM
// dropped). IFileHandle's slots: 0 the deleting destructor, 1 Tell, 2 Seek, 3 SeekFromEnd, 4 Read (21.40
// FPakFileHandle<FPakReaderPolicy<FPakNoEncryption>> vtable 0x1594741E8; the same order since UE 4.0).
static bool ReadPakFileText(FPakPlatformFile* This, const wchar_t* Path, FString& OutText)
{
    uint8_t* const Handle = static_cast<uint8_t*>(OriginalOpenRead(This, Path, false));
    if (!Handle)
    {
        return false;
    }
    void** const VTable = *reinterpret_cast<void***>(Handle);
    using FDeletingDestructor = void (*)(void*, uint32_t);
    using FTell = int64_t (*)(void*);
    using FSeek = bool (*)(void*, int64_t);
    using FRead = bool (*)(void*, uint8_t*, int64_t);

    TArray<uint8_t> Bytes;
    bool bRead = false;
    if (reinterpret_cast<FSeek>(VTable[3])(Handle, 0))
    {
        const int64_t Size = reinterpret_cast<FTell>(VTable[1])(Handle);
        if (Size >= 0 && Size <= 1024 * 1024 && reinterpret_cast<FSeek>(VTable[2])(Handle, 0))
        {
            Bytes.AddUninitialized(static_cast<int32_t>(Size));
            bRead = Size == 0 || reinterpret_cast<FRead>(VTable[4])(Handle, Bytes.GetData(), Size);
        }
    }
    reinterpret_cast<FDeletingDestructor>(VTable[0])(Handle, 1);
    if (!bRead)
    {
        return false;
    }

    const char* Text = reinterpret_cast<const char*>(Bytes.GetData());
    int32_t Length = Bytes.Num();
    if (Length >= 3 && Bytes.GetData()[0] == 0xEF && Bytes.GetData()[1] == 0xBB && Bytes.GetData()[2] == 0xBF)
    {
        Text += 3;
        Length -= 3;
    }
    const int32_t WideLength = Length ? MultiByteToWideChar(CP_UTF8, 0, Text, Length, nullptr, 0) : 0;
    TArray<wchar_t> Wide;
    Wide.AddUninitialized(WideLength);
    if (WideLength)
    {
        MultiByteToWideChar(CP_UTF8, 0, Text, Length, Wide.GetData(), WideLength);
    }
    OutText = FString(std::wstring_view(Wide.GetData(), static_cast<size_t>(WideLength)));
    return true;
}

// [EpicPurchaseFlow] Prod as GConfig has it in the game ini: what RegisterForEpicPurchasingDisplay (12.60 0x7FF617B914F0)
// reads once, when the frontend registers, before the backend's hotfix arrives.
static FString PurchaseFlowProd()
{
    FString Prod;
    if (!Natives::FConfigCacheIni_GetString(*Natives::GConfig, L"EpicPurchaseFlow", L"Prod", Prod, *Natives::GGameIni))
    {
        return FString(L"(not set)");
    }
    return Prod;
}

// Whether InitializeConfigSystem has loaded every ini (it makes GConfig first and loads them one by one after that).
static bool IsConfigReadyForUse()
{
    if (!Natives::GConfig || !*Natives::GConfig)
    {
        return false;
    }
    return Natives::FConfigCacheIni_bIsReadyForUse < 0 || *(static_cast<const bool*>(*Natives::GConfig) + Natives::FConfigCacheIni_bIsReadyForUse);
}

static std::atomic<FPakPlatformFile*> TurnedOffPakPlatformFile = nullptr;  // set by the OpenRead takeover once the config pak is mounted
static std::atomic<bool> bConfigPakCombined = false;

// 12.60+: with the config system built and nothing having read [EpicPurchaseFlow] yet, the config pak's NoRedist inis are
// combined into the loaded Engine and Game inis, as the hierarchy would have layered them, with
// FConfigFile::CombineFromBuffer, the merge the online hotfix makes. Combining a layer the hierarchy already has changes
// nothing. Epic's own late config (a plugin mounted after start-up, the hotfix) is merged into the loaded file the same way;
// Epic has no step that re-reads a pak mounted after InitializeConfigSystem, so this is the best guess.
static void CombineConfigPakIntoLoadedConfig()
{
    if (Packed::Changelist() < FirstLateConfigPakChangelist)
    {
        return;  // 8.40-12.50 keep the hierarchy as it was built
    }
    if (!Finder::ResolvePurchaseFlowConfig())
    {
        // The registration's code may still have been ciphertext when the stub handed over (as 12.60's
        // UnsafeEnvironment_Title lea was, e45a1563); the engine is past AppInit now.
        Finder::RescanStringRefs();
        if (!Finder::ResolvePurchaseFlowConfig())
        {
            Log::Error(L"Purchase config: GConfig's purchase flow reads not found, so the config pak's inis aren't combined into it");
            return;
        }
    }
    // 13.00 (CL-13649278) can call InitializeNewAsyncIO before AppInit has built GConfig, and before the OpenRead takeover
    // has mounted the config pak; the takeover then does this, or has ConfigReadyForUse do it.
    FPakPlatformFile* const This = TurnedOffPakPlatformFile;
    if (!This || !IsConfigReadyForUse())
    {
        Log::Info(L"Purchase config: {}, so the config pak's inis are combined later", This ? L"the config system isn't ready yet" : L"the config pak isn't mounted yet");
        return;
    }
    if (bConfigPakCombined.exchange(true))
    {
        return;  // the takeover, ConfigReadyForUse, the InitializeNewAsyncIO thunk and its catch-up can all get here
    }

    Log::Info(L"Purchase config: GConfig has [EpicPurchaseFlow] Prod={} after the config system started", *PurchaseFlowProd());

    int32_t Combined = 0;
    for (const FConfigPakIni& Ini : ConfigPakInis)
    {
        FString Text;
        if (!ReadPakFileText(This, Ini.Path, Text))
        {
            continue;  // not in this launcher's pak
        }
        const FString& IniFilename = Ini.bEngineIni ? *Natives::GEngineIni : *Natives::GGameIni;
        void* const File = IniFilename.Len() ? Natives::FConfigCacheIni_Find(*Natives::GConfig, IniFilename, false) : nullptr;
        if (!File)
        {
            Log::Error(L"Purchase config: \"{}\" isn't loaded, so {} isn't combined into it", *IniFilename, Ini.Path);
            continue;
        }
        Natives::FConfigFile_CombineFromBuffer(File, Text);
        ++Combined;
        Log::Info(L"Purchase config: combined {} into {}", Ini.Path, *IniFilename);
    }
    if (!Combined)
    {
        Log::Info(L"Purchase config: no NoRedist ini in a config pak, so GConfig stays as the build has it");
        return;
    }
    const FString Prod = PurchaseFlowProd();
    if (Prod.Find(L"epicgames.com", ESearchCase::IgnoreCase) >= 0)
    {
        Log::Error(L"Purchase config: GConfig still has Epic's [EpicPurchaseFlow] Prod={} after the config pak, so the V-Bucks purchase page won't load", *Prod);
        return;
    }
    Log::Info(L"Purchase config: GConfig has [EpicPurchaseFlow] Prod={} after the config pak", *Prod);
}

// Called by the OpenRead takeover, on the engine thread, once it has mounted the config pak: the combine now if the inis are
// loaded, or else from FCoreDelegates::ConfigReadyForUse, which InitializeConfigSystem broadcasts on this same thread when
// they are.
static void CombineConfigPakWhenConfigIsReady()
{
    if (Packed::Changelist() < FirstLateConfigPakChangelist)
    {
        return;
    }
    FSimpleMulticastDelegate* const ConfigReadyForUse = FCoreDelegates::GetConfigReadyForUse();
    if (IsConfigReadyForUse())
    {
        CombineConfigPakIntoLoadedConfig();
        return;
    }
    if (ConfigReadyForUse && ConfigReadyForUse->AddStatic(&CombineConfigPakIntoLoadedConfig).IsValid())
    {
        Log::Info(L"Purchase config: the config pak mounted before the inis were loaded; its own are combined into them at FCoreDelegates::ConfigReadyForUse");
        return;
    }
    Log::Warning(L"Purchase config: the config pak mounted before the inis were loaded and FCoreDelegates::ConfigReadyForUse can't be bound, so its own are only combined if InitializeNewAsyncIO comes after them");
}

// The InitializeNewAsyncIO thunk and CatchUpMissedInitializeNewAsyncIO can run at once on 13.00 (engine thread and
// CoreRedirect's), so each of their steps is taken once.
static void ClearPakPrecacherSigningKeyOnce()
{
    static std::atomic<bool> bCleared = false;
    if (!bCleared.exchange(true))
    {
        ClearPakPrecacherSigningKey();
    }
}

static void RestoreInitializeNewAsyncIO()
{
    static std::atomic<bool> bRestored = false;
    if (Natives::FPakPlatformFile_VTable && OriginalInitializeNewAsyncIO && !bRestored.exchange(true))
    {
        Hooks::SwapVTable(L"FPakPlatformFile::InitializeNewAsyncIO (restore)", Natives::FPakPlatformFile_VTable,
            InitializeNewAsyncIOSlot, reinterpret_cast<void*>(OriginalInitializeNewAsyncIO), nullptr);
    }
}

static void InitializeNewAsyncIOThunk(FPakPlatformFile* This)
{
    OriginalInitializeNewAsyncIO(This);
    ClearPakPrecacherSigningKeyOnce();
    CombineConfigPakIntoLoadedConfig();
    RestoreInitializeNewAsyncIO();
}

// 13.00 (CL-13649278): CoreRedirect's finders run beside the engine after the stub hands over, and its test boots
// (2026-12-21) showed the engine calling InitializeNewAsyncIO before the swap went in, with the OpenRead takeover
// before or after the precacher finder; another ran the thunk before GConfig was built and the takeover after. So once
// signing is off and the precacher exists, what the thunk did not do is done here: the precacher's signature checks
// off, the config pak combined into a GConfig already built, and the slot put back. Called from the OpenRead takeover
// and at the end of TakeOverPakSigning, whichever comes last; 8.40-12.61 have neither happened by then and keep the
// thunk.
static void CatchUpMissedInitializeNewAsyncIO()
{
    uint8_t* const* const Precacher = Natives::FPakPrecacher_PakPrecacherSingleton;
    if (!TurnedOffPakPlatformFile || !Precacher || !*Precacher)
    {
        return;
    }
    ClearPakPrecacherSigningKeyOnce();
    if (!Natives::GConfig || IsConfigReadyForUse())
    {
        CombineConfigPakIntoLoadedConfig();  // before that, ConfigReadyForUse does it
    }
    RestoreInitializeNewAsyncIO();
}

// Whether the launcher's config pak (Core-Launcher ConfigPak: FortniteGame/Config/NoRedist/DefaultGame.ini, mount point
// ../../../) is readable through the pak file, at the path the config hierarchy asks for ({PROJECT}{ED}{EF}Default
// {TYPE}.ini with {ED} = NoRedist/ on 12.00, layer table 0xffff80089616B0F0): a report with Epic's purchase page then
// shows whether the file was missing or the config system didn't take it.
static void LogConfigPakIni(FPakPlatformFile* This)
{
    constexpr const wchar_t* ConfigPakIni = L"../../../FortniteGame/Config/NoRedist/DefaultGame.ini";
    uint8_t* const Handle = static_cast<uint8_t*>(OriginalOpenRead(This, ConfigPakIni, false));
    if (!Handle)
    {
        Log::Info(L"Pak signing: {} isn't readable through the pak file", ConfigPakIni);
        return;
    }
    // IFileHandle's virtual destructor is slot 0 (MSVC scalar deleting destructor: 1 frees it).
    using FDeletingDestructor = void (*)(void*, uint32_t);
    (*reinterpret_cast<FDeletingDestructor*>(*reinterpret_cast<void**>(Handle)))(Handle, 1);
    Log::Info(L"Pak signing: {} is readable through the pak file", ConfigPakIni);
}

// 16.00 (HoldFirstOpenRead): set once TakeOverPakSigning is through, and whether it found what OpenReadThunk needs.
static HANDLE GTakeOverFinished = nullptr;
static std::atomic<bool> bTakeOverReady = false;

// Owner-approved exception (2026-11-24). Runs on the first OpenRead the engine routes through the pak platform file,
// right after SetPlatformFile makes it the top platform file -- after PreInit's signed mount of the chain, and as the
// config system starts reading the inis. It turns signing off (once) and mounts the paks PreInit rejected (the config
// pak among them, so its NoRedist inis are in place for the hierarchy read that follows). Initialize (slot 4) and
// InitializeAfterSetActive (slot 5) are called on the concrete type here, not through the vtable, so they can't be
// taken over; and the pak-signing-keys delegate can't be located under the build's obfuscation to unbind it before
// Initialize reads it, which is the only way to keep the startup mounts themselves unsigned (so the first "pak is
// invalid" for Core's paks still appears in the log, then they mount here).
static void* OpenReadThunk(FPakPlatformFile* This, const wchar_t* Filename, bool bAllowWrite)
{
    if (GTakeOverFinished)
    {
        constexpr DWORD MaxHoldMs = 60000;
        WaitForSingleObject(GTakeOverFinished, MaxHoldMs);
        if (!bTakeOverReady)
        {
            return OriginalOpenRead(This, Filename, bAllowWrite);
        }
    }
    // The swap goes in at the stub handover, possibly before PreInit has made this the active platform file; only
    // an OpenRead through the active chain means PreInit's mounts are done.
    if (!bPakSigningTurnedOff && reinterpret_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName())) == This)
    {
        bPakSigningTurnedOff = true;  // set first: TurnOffSigningAndRemount's own file reads re-enter this thunk
        FPakPlatformFile::TurnOffSigningAndRemount(This);
        LogConfigPakIni(This);

        TurnedOffPakPlatformFile = This;
        CombineConfigPakWhenConfigIsReady();
        CatchUpMissedInitializeNewAsyncIO();

        // Put the engine's own pointer back so the vtable is pristine for the packer's later code check and every
        // further OpenRead runs the engine's method directly.
        if (Natives::FPakPlatformFile_VTable && OriginalOpenRead)
        {
            Hooks::SwapVTable(L"FPakPlatformFile::OpenRead (restore)", Natives::FPakPlatformFile_VTable,
                OpenReadSlot, reinterpret_cast<void*>(OriginalOpenRead), nullptr);
        }
    }
    return OriginalOpenRead(This, Filename, bAllowWrite);
}

// Core.dll is in servers only; it is queued with CoreRedirect.dll before the engine starts.
static bool IsServerProcess()
{
    return GetModuleHandleW(L"Core.dll") != nullptr;
}

// Whether the pak is one whose IoStore container may be unsigned: the ones Core-Launcher installs (Core's and the player's
// imported ones), which TurnOffSigningAndRemount mounts unsigned as well, and on a server any other pakchunkCore* pak the
// operator put in Content/Paks (a weapon ported from a later build needs its container on the server as well as the client).
// A player's own paks stay client-only: TurnOffSigningAndRemount already leaves them out on a server.
static bool AllowsUnsignedContainer(const wchar_t* PakFilename)
{
    const FString BaseName = LowerBaseName(PakFilename);
    return BaseName.StartsWith(L"pakchunkcore", ESearchCase::CaseSensitive)
        && !(IsServerProcess() && BaseName.StartsWith(UserPakPrefix, ESearchCase::CaseSensitive));
}

// 14.40+: FIoStoreTocResource::Read refuses an unsigned container ("Missing signature") while the signing key delegate is
// bound, whatever bSigned says. It counts as unbound in this scope (FDelegateBase is its allocation and DelegateSize).
class FUnsignedContainerScope
{
public:
    explicit FUnsignedContainerScope(const wchar_t* PakFilename)
    {
        if (AllowsUnsignedContainer(PakFilename) && FIoStoreReader::IsUnsigned(FString(PakFilename).LeftChop(4)) && Finder::ResolvePakSigningKeysDelegate())
        {
            DelegateSize = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(Natives::FCoreDelegates_GetPakSigningKeysDelegate()) + sizeof(void*));
            BoundSize = *DelegateSize;
            *DelegateSize = 0;
            Log::Info(L"Pak signing: {}'s IoStore container is unsigned, mounted without the engine's signature check", *LowerBaseName(PakFilename));
        }
    }
    ~FUnsignedContainerScope()
    {
        if (DelegateSize)
        {
            *DelegateSize = BoundSize;
        }
    }
    FUnsignedContainerScope(const FUnsignedContainerScope&) = delete;
    FUnsignedContainerScope& operator=(const FUnsignedContainerScope&) = delete;

private:
    int32_t* DelegateSize = nullptr;
    int32_t BoundSize = 0;
};

bool FPakPlatformFile::Mount(const wchar_t* InPakFilename, uint32_t PakOrder, const wchar_t* InPath, bool bLoadIndex)
{
    const FUnsignedContainerScope UnsignedContainer(InPakFilename);  // Mount also mounts the IoStore container beside the pak
    // bLoadIndex must be set: 11.00 read it from whatever was on the stack, and when that was zero Core's paks mounted with
    // no index, so none of their files were found (Deimos_AIDirector, the Phoebe cosmetic libraries).
    return Natives::FPakPlatformFile_Mount(this, InPakFilename, PakOrder, InPath, bLoadIndex);
}

// The IoStore containers of the mounted paks, without their extension: none before 14.40. The engine keeps the readers it
// mounts in FFileIoStore, which only knows packages by id.
static TArray<FString> MountedContainers(FPakPlatformFile* PakPlatformFile)
{
    TArray<FString> Containers;
    TArray<FString> Mounted;
    TArray<FString> Pending;
    TArray<FString> DiskPaks;
    FindPaksRecursively(ProjectPaksDir(), DiskPaks);
    const bool bKnowsMounted = ReadEnginePakRecord(PakPlatformFile, Mounted, Pending);
    for (const FString& Pak : DiskPaks)
    {
        const FString Container = Pak.LeftChop(4);
        if (GetFileAttributesW(*(Container + L".utoc")) != INVALID_FILE_ATTRIBUTES && (!bKnowsMounted || ContainsName(Mounted, LowerBaseName(*Pak))))
        {
            Containers.Add(Container);
        }
    }
    return Containers;
}

bool FPakPlatformFile::UsesIoStore()
{
    return GetFileAttributesW(*(ProjectPaksDir() + L"global.utoc")) != INVALID_FILE_ATTRIBUTES;
}

bool FPakPlatformFile::ReadContainerFile(const FString& Filename, TArray<uint8_t>& OutBytes)
{
    for (const FString& Container : MountedContainers(this))
    {
        FIoStoreReader Reader;
        if (Reader.Initialize(Container) && Reader.Read(Filename, OutBytes))
        {
            return true;
        }
    }
    return false;
}

bool FPakPlatformFile::FindFilesRecursively(TArray<FString>& FoundFiles, const wchar_t* Directory, const wchar_t* FileExtension)
{
    if (!Finder::ResolvePakPlatformFileVTable())
    {
        return false;
    }
    // Natives::FPakPlatformFile_VTable is laid out from GetName (14), which this is 32 slots after on 13.00 (0x4499650),
    // 13.20 (0x455C420), 13.30 (0x45D5800) and 21.40. The object's own table has one slot fewer before GetName on 13.x.
    constexpr int32_t FindFilesRecursivelySlot = 46;
    // The builds between those weren't read, and the slots around it delete and copy: it is only called where it and
    // FindFiles before it are what they are there, one call each to the same FindFilesInternal (13.00 0x4498F20).
    static const uintptr_t FindFilesRecursivelyFunction = []() -> uintptr_t
    {
        const uintptr_t Functions[] = { reinterpret_cast<uintptr_t>(Natives::FPakPlatformFile_VTable[FindFilesRecursivelySlot - 1]),
            reinterpret_cast<uintptr_t>(Natives::FPakPlatformFile_VTable[FindFilesRecursivelySlot]) };
        uintptr_t FindFilesInternal[2] = {};
        for (int32_t Index = 0; Index < 2; ++Index)
        {
            if (Functions[Index] < Finder::TextBegin() || Functions[Index] >= Finder::TextEnd() || Finder::IsStubFunction(Functions[Index]))
            {
                return 0;
            }
            const auto Calls = Finder::DecodedDirectCalls(Functions[Index]);
            FindFilesInternal[Index] = Calls.size() == 1 ? Calls[0].second : 0;
        }
        return Functions[0] != Functions[1] && FindFilesInternal[0] && FindFilesInternal[0] == FindFilesInternal[1] ? Functions[1] : 0;
    }();
    if (!FindFilesRecursivelyFunction)
    {
        UE_LOG(LogPakFile, Warning, TEXT("FPakPlatformFile::FindFilesRecursively isn't in slot %d of this build's vtable"), FindFilesRecursivelySlot);
        return false;
    }
    // The engine grows FoundFiles and its strings with GMalloc, which FMemory frees them with.
    reinterpret_cast<void (*)(FPakPlatformFile*, TArray<FString>&, const wchar_t*, const wchar_t*)>(FindFilesRecursivelyFunction)(this, FoundFiles, Directory, FileExtension);
    for (const FString& Container : MountedContainers(this))
    {
        FIoStoreReader Reader;
        if (Reader.Initialize(Container))
        {
            Reader.FindFilesRecursively(FoundFiles, Directory, FileExtension);
        }
    }
    return true;
}

void FPakPlatformFile::TurnOffSigningAndRemount(FPakPlatformFile* This)
{
    // bSigned off for good: Mount hands it to every FPakFile it makes, so the paks mounted here and anything mounted later
    // (the deferred encrypted paks once their key is registered, Creative islands, streaming) are read unsigned. The
    // game's own signed paks were already mounted in PreInit.
    *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(This) + Natives::FPakPlatformFile_bSigned) = false;
    ClearPakPrecacherSigningKey();  // 9.00+, should the precacher already have been made

    // Mount every Content/Paks pak PreInit's signature check rejected (Core's paks, or one a user added): those on disk
    // that are neither in the engine's mounted list nor in its pending-key list. The deferred ones (the encrypted
    // chunk1000+ paks) are left to the engine, which mounts them when their AES key arrives -- unsigned now too.
    TArray<FString> Mounted;
    TArray<FString> Pending;
    if (!ReadEnginePakRecord(This, Mounted, Pending))
    {
        Log::Error(L"Pak signing: turned off, but the engine's mounted/pending pak lists can't be read, so no rejected pak is remounted");
        return;
    }

    TArray<FString> DiskPaks;
    FindPaksRecursively(ProjectPaksDir(), DiskPaks);

    // 13.00 (CL-13649278) reaches its first OpenRead with only Initialize's *pakChunkEarly-*.pak mounted: the game's paks
    // are mounted later by FortInstallBundleManager ("Mounting Paks for Request Startup"/"FortniteBR"), every pak in
    // Content/Paks, and unsigned now that bSigned is off. Mounting them here as well put each one in PakFiles twice (and
    // the encrypted ones in PendingEncryptedPakFiles twice), so then only Core-Launcher's own paks are mounted now, the
    // config pak among them, for CombineConfigPakIntoLoadedConfig. 12.61 and older have their paks mounted by this point
    // and keep remounting every rejected one.
    bool bStartupPaksMounted = false;
    for (const FString& Name : Mounted)
    {
        bStartupPaksMounted |= !Name.StartsWith(L"pakchunkearly-", ESearchCase::CaseSensitive);
    }

    // A server started from the same folder while the client is open finds the player's paks too, and needs none of them.
    const bool bServer = IsServerProcess();

    int32_t Remounted = 0;
    for (const FString& PakPath : DiskPaks)
    {
        const FString BaseName = LowerBaseName(*PakPath);
        if (ContainsName(Mounted, BaseName) || ContainsName(Pending, BaseName))
        {
            continue;
        }
        if (bServer && BaseName.StartsWith(UserPakPrefix, ESearchCase::CaseSensitive))
        {
            Log::Info(L"Pak signing: left out {}, a player's own pak, as this is a server", *BaseName);
            continue;
        }
        if (!bStartupPaksMounted && !BaseName.StartsWith(L"pakchunkcore", ESearchCase::CaseSensitive))
        {
            continue;  // Core-Launcher installs its paks as pakchunkCore*-WindowsClient_P.pak (ServerAssetsPakName, the config pak)
        }
        // Mount adds the _P.pak bonus the engine would have given it. With IoStore it can answer false for a pak it did mount
        // (15.00 to 15.30: the config pak, which has no container), so the engine's own list decides then.
        bool bMounted = This->Mount(*PakPath, ProjectContentPakOrder);
        if (!bMounted)
        {
            TArray<FString> NowMounted;
            TArray<FString> NowPending;
            bMounted = ReadEnginePakRecord(This, NowMounted, NowPending) && ContainsName(NowMounted, BaseName);
        }
        if (bMounted)
        {
            ++Remounted;
            Mounted.Add(BaseName);
            Log::Info(L"Pak signing: mounted {} unsigned (PreInit rejected its master signature), {} bytes", *BaseName, PakFileSize(*PakPath));
        }
        else
        {
            Log::Error(L"Pak signing: FPakPlatformFile::Mount refused {}", *BaseName);
        }
    }
    Log::Info(L"Pak signing: turned off on the pak platform file; {} mounted, {} pending a key, remounted {} rejected pak(s)",
        Mounted.Num() - Remounted, Pending.Num(), Remounted);
    if (!bStartupPaksMounted)
    {
        Log::Info(L"Pak signing: only the early paks were mounted yet, so the game's own paks are left to the engine's later (now unsigned) mounts");
    }
}

// 16.00 (CL-15685441) hands over with a third of its code still encrypted, and the engine opens its log and reads its inis up
// to a second before Finder::WaitForDecryptedCode is sure of the rest (seen in its server starts). So the OpenRead slot is
// swapped as soon as the vtable can be read, and the engine's first OpenRead through it waits in OpenReadThunk for
// TakeOverPakSigning: the paks are mounted before the first ini read, as on 15.x.
void FPakPlatformFile::HoldFirstOpenRead()
{
    if (GTakeOverFinished || !Finder::ResolvePakPlatformFileVTableEarly())
    {
        return;
    }
    GTakeOverFinished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (GTakeOverFinished)
    {
        Hooks::SwapVTable(L"FPakPlatformFile::OpenRead (held)", Natives::FPakPlatformFile_VTable, OpenReadSlot,
            reinterpret_cast<void*>(&OpenReadThunk), reinterpret_cast<void**>(&OriginalOpenRead));
    }
}

bool FPakPlatformFile::TakeOverPakSigning()
{
    const bool bAnswer = SwapPakSigningSlots();
    if (GTakeOverFinished)
    {
        if (!bTakeOverReady)
        {
            Hooks::SwapVTable(L"FPakPlatformFile::OpenRead (restore)", Natives::FPakPlatformFile_VTable, OpenReadSlot,
                reinterpret_cast<void*>(OriginalOpenRead), nullptr);
        }
        SetEvent(GTakeOverFinished);
    }
    return bAnswer;
}

bool FPakPlatformFile::SwapPakSigningSlots()
{
    if (Packed::Changelist() < FirstRejectingMasterSignatureChangelist)
    {
        return true;  // 1.1-8.30 read unsigned paks already, so they are untouched
    }
    // Runs before Finder::ResolveRuntime (Redirect/Boot.cpp), so it resolves the GMalloc its FString/TArray use itself.
    if (!Finder::ResolveMalloc())
    {
        Log::Error(L"Pak signing: GMalloc not found, so signing stays on (unsigned paks won't load)");
        return true;
    }
    // 8.51, 9.00 and 9.30 hand over from the packer's stub before the engine's first allocation makes the FMalloc
    // (GMalloc still null). The caller asks again after ResolveRuntime, the time 8.40-11.50 used before 12.00 needed the
    // earlier swap; 10.40 to 15.30 have the allocator by the handover.
    // 15.50 has none after ResolveRuntime either, so signing stayed on and no unsigned pak loaded (Core-Backend #614).
    // Nothing below may allocate with FMemory (no TArray or FString, here or in the finders it calls), so there the swaps
    // go in without it: OpenReadThunk does the work, on the engine's thread, which can't open a file before its allocator.
    if (!*Natives::GMalloc && Packed::Changelist() < FirstLateAllocatorChangelist)
    {
        return false;
    }
    if (!Finder::ResolvePakPlatformFileMount())
    {
        Log::Error(L"Pak signing: FPakPlatformFile::Mount/bSigned not found, so signing stays on (unsigned paks won't load)");
        return true;
    }
    if (!Finder::ResolvePakPlatformFileVTable())
    {
        Log::Error(L"Pak signing: FPakPlatformFile vtable not found, so signing stays on (unsigned paks won't load)");
        return true;
    }
    if (Packed::Changelist() >= FirstLateConfigPakChangelist)
    {
        // Before the swap, so the takeover on the engine thread finds them ready. The InitializeNewAsyncIO thunk asks again
        // (after a rescan) if the code wasn't readable yet.
        Finder::ResolveConfigReadyForUse();
    }

    // Owner-approved exception (2026-11-24): a .rdata vtable swap so the engine treats paks as unsigned on 8.40+. Runs at
    // the redirect's stub handover, before Finder::ResolveRuntime, so the swap is in place when OpenRead is first called
    // through it: 12.00 (CL-11556442) read its whole config hierarchy during ResolveRuntime's ~1 s (engine log "Setting
    // CVar" at 22.209, the swap at 21.589 had missed the ini reads), so the config pak mounted after GConfig was built and
    // its NoRedist [EpicPurchaseFlow] Prod never applied (Epic's launcher-website-prod07 purchase page). The slot is put
    // back inside the thunk's one-shot, leaving the vtable pristine for the packer's later code check.
    if (!GTakeOverFinished)  // else it is in place, and held
    {
        Hooks::SwapVTable(L"FPakPlatformFile::OpenRead", Natives::FPakPlatformFile_VTable, OpenReadSlot,
            reinterpret_cast<void*>(&OpenReadThunk), reinterpret_cast<void**>(&OriginalOpenRead));
    }
    bTakeOverReady = true;

    // 9.00+ (same exception): the precacher InitializeNewAsyncIO makes would still check signatures; the thunk clears its
    // signing key once it exists and puts the slot back. Builds that read .sig files the 8.51 way skip this.
    if (Finder::ResolvePakPrecacher())
    {
        Hooks::SwapVTable(L"FPakPlatformFile::InitializeNewAsyncIO", Natives::FPakPlatformFile_VTable, InitializeNewAsyncIOSlot,
            reinterpret_cast<void*>(&InitializeNewAsyncIOThunk), reinterpret_cast<void**>(&OriginalInitializeNewAsyncIO));
        CatchUpMissedInitializeNewAsyncIO();
    }
    return true;
}

void FPakPlatformFile::MountServerAssets()
{
    if (Packed::Changelist() < FirstRejectingMasterSignatureChangelist)
    {
        return;
    }

    // 12.60+: what GConfig ended up with, whichever order CoreRedirect's takeover met.
    if (Packed::Changelist() >= FirstLateConfigPakChangelist && Finder::ResolvePurchaseFlowConfig() && *Natives::GConfig)
    {
        UE_LOG(LogPakFile, Log, TEXT("Purchase config: GConfig has [EpicPurchaseFlow] Prod=%s on the server"), *PurchaseFlowProd());
    }

    const FString PakFilename = ProjectPaksDir() + ServerAssetsPakName;
    if (GetFileAttributesW(*PakFilename) == INVALID_FILE_ATTRIBUTES)
    {
        UE_LOG(LogPakFile, Log, TEXT("Server assets: no %s installed"), ServerAssetsPakName);
        return;
    }
    if (!Finder::ResolvePakPlatformFileMount())
    {
        UE_LOG(LogPakFile, Error, TEXT("Server assets: %s is installed, but FPakPlatformFile::Mount wasn't found, so it stays unmounted"), ServerAssetsPakName);
        return;
    }
    FPakPlatformFile* PakPlatformFile = reinterpret_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(GetTypeName()));
    if (!PakPlatformFile)
    {
        UE_LOG(LogPakFile, Error, TEXT("Server assets: no pak platform file, so %s stays unmounted"), ServerAssetsPakName);
        return;
    }

    // Fallback: CoreRedirect's pak-signing takeover (TakeOverPakSigning) normally mounts this pak earlier, in the same
    // process; only mount it here when that didn't run (e.g. its finder failed). Skip if it's already mounted.
    TArray<FString> Mounted;
    TArray<FString> Pending;
    if (ReadEnginePakRecord(PakPlatformFile, Mounted, Pending) && ContainsName(Mounted, LowerBaseName(ServerAssetsPakName)))
    {
        UE_LOG(LogPakFile, Log, TEXT("Server assets: %s (%lld bytes) already mounted by the pak-signing takeover"), ServerAssetsPakName, PakFileSize(*PakFilename));
        return;
    }

    // Only the build's key signs a pak 8.40 reads signed, so Core's pak is mounted as an unsigned one: bSigned, which
    // Mount hands to the FPakFile it makes, is off for this one call. The game's own paks were all mounted signed in
    // PreInit, and any mounted later still are.
    if (Finder::ResolvePakPlatformFileVTable() && Finder::ResolvePakPrecacher())
    {
        ClearPakPrecacherSigningKey();  // 9.00+: the precacher would otherwise check this pak's (absent) signatures
    }
    bool& bSigned = *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(PakPlatformFile) + Natives::FPakPlatformFile_bSigned);
    const bool bWasSigned = bSigned;
    bSigned = false;
    const bool bMounted = PakPlatformFile->Mount(*PakFilename, ProjectContentPakOrder);
    bSigned = bWasSigned;

    if (bMounted)
    {
        UE_LOG(LogPakFile, Log, TEXT("Server assets: mounted %s (%lld bytes) unsigned (this build rejects its zeroed master signature)"), ServerAssetsPakName, PakFileSize(*PakFilename));
    }
    else
    {
        UE_LOG(LogPakFile, Error, TEXT("Server assets: FPakPlatformFile::Mount refused %s"), ServerAssetsPakName);
    }
}

// Whether the build installs Save the World as a bundle of its own: [InstallBundleDefinition FortniteCampaign] in the
// InstallBundle ini, which FConfigCacheIni::InitializeConfigSystem loads beside the game ini (GInstallBundleIni).
static bool HasCampaignInstallBundle()
{
    if (!Finder::ResolvePurchaseFlowConfig() || !*Natives::GConfig)
    {
        return false;
    }
    const FString GameIni = *Natives::GGameIni;
    const FString InstallBundleIni = GameIni.Left(GameIni.Find(L"/", ESearchCase::IgnoreCase, ESearchDir::FromEnd) + 1) + TEXT("InstallBundle.ini");
    FString Tags;
    return Natives::FConfigCacheIni_GetString(*Natives::GConfig, L"InstallBundleDefinition FortniteCampaign", L"Tags", Tags, *InstallBundleIni);
}

// FEngineLoop::PreInitPostStartupScreen (13.00 0x90D490) mounts every pak ("MountPaksAfterEarlyStartupScreen") only when
// no install bundle manager is active, as on a dedicated server. 13.00's client exe has one, so it mounts paks bundle by
// bundle (Config/DefaultInstallBundle.ini): the start-up patcher (0x1382680) requires just FortniteBR and Lang.all, and
// Save the World's paks (pakchunk11*, bundle FortniteCampaignTutorial) wait for the client's mode screen
// (UFortSubgameSelectScreen::TrySetSubgame), which a server never shows, so every zone map failed ("Couldn't find file
// for package /Game/Maps/Zones/..."). This is the mount PreInit skipped, for what no bundle asked for, before the first
// LoadMap. IPlatformInstallBundleManager::RequestUpdateContent is no use: it finishes some engine ticks later. 12.61
// has every pak mounted or waiting for its key by the pak-signing takeover, so nothing is left for this there.
void FPakPlatformFile::MountUnrequestedPaks()
{
    if (!HasCampaignInstallBundle() || !Finder::ResolvePakPlatformFileMount())
    {
        return;
    }
    FPakPlatformFile* PakPlatformFile = reinterpret_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(GetTypeName()));
    TArray<FString> Mounted;
    TArray<FString> Pending;
    if (!PakPlatformFile || !ReadEnginePakRecord(PakPlatformFile, Mounted, Pending))
    {
        UE_LOG(LogPakFile, Error, TEXT("Unrequested paks: the engine's mounted paks can't be read, so Save the World's stay unmounted"));
        return;
    }
    // PreInit waits for the start-up bundles. Were they not in, the bundle manager would mount its paks a second time.
    bool bStartupPaksMounted = false;
    for (const FString& Name : Mounted)
    {
        bStartupPaksMounted |= !Name.StartsWith(L"pakchunkearly-", ESearchCase::CaseSensitive) && !Name.StartsWith(L"pakchunkcore", ESearchCase::CaseSensitive);
    }
    if (!bStartupPaksMounted)
    {
        UE_LOG(LogPakFile, Error, TEXT("Unrequested paks: the start-up bundles aren't mounted yet, so Save the World's paks stay unmounted"));
        return;
    }

    TArray<FString> DiskPaks;
    FindPaksRecursively(ProjectPaksDir(), DiskPaks);
    bool bCampaignPaksInstalled = false;
    for (const FString& PakPath : DiskPaks)
    {
        const FString BaseName = LowerBaseName(*PakPath);
        bCampaignPaksInstalled |= BaseName.StartsWith(L"pakchunk11-", ESearchCase::CaseSensitive) || BaseName.StartsWith(L"pakchunk11_", ESearchCase::CaseSensitive);
        // Core-Launcher's own paks have their own mount (TurnOffSigningAndRemount, MountServerAssets).
        if (ContainsName(Mounted, BaseName) || ContainsName(Pending, BaseName) || BaseName.StartsWith(L"pakchunkcore", ESearchCase::CaseSensitive))
        {
            continue;
        }
        // Mount refuses a pak whose key isn't registered and keeps it in PendingEncryptedPakFiles.
        const bool bMounted = PakPlatformFile->Mount(*PakPath, ProjectContentPakOrder);
        UE_LOG(LogPakFile, Log, TEXT("Unrequested paks: %s %s (%lld bytes), which no start-up bundle asked for"),
            bMounted ? TEXT("mounted") : TEXT("left out"), *BaseName, PakFileSize(*PakPath));
    }
    // A Battle Royale only copy still reaches the mission select screen. The mission's map then fails to load, the server goes
    // back to its empty map under a new session, and the client's lobby beacon is refused (SessionIdMismatch, Core-Backend #585).
    if (!bCampaignPaksInstalled)
    {
        UE_LOG(LogPakFile, Error, TEXT("Save the World isn't installed in this copy of the build (no pakchunk11 in Content/Paks), so no mission can start"));
    }
}
