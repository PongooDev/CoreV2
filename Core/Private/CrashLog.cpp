#include "pch.h"
#include "CrashLog.h"
#include "Log.h"

#if WITH_SERVER_CODE
#include "CoreGlobals.h"
#include "Engine/ActorChannel.h"
#include "Finder.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Natives.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/UObjectArray.h"
#endif

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cwchar>
#include <intrin.h>
#include <string>
#include <vector>

// A shipping build's own crash report ("=== Critical error: ===") has no symbols, and its call stack came out as
// words of the stack instead (CoreV2 #113), so a crash said nowhere where it happened. Core logs the exception
// itself: the faulting instruction and the return addresses unwound from its context, each as module+offset (an
// IDB's address when the IDB's image base is 0), before the engine's handler runs.
static constexpr int MaxLoggedExceptions = 4;
static constexpr int MaxFrames = 48;

static std::atomic<int> LoggedExceptions = 0;
static std::atomic<int> LoggedOtherExceptions = 0;
static std::atomic<int> LoggedEngineErrorReports = 0;
static thread_local bool bInHandler = false;

// The engine's fatal errors (UE_LOG Fatal, a failed check, LowLevelFatalError, Core's own check) end in
// FPlatformMisc::RaiseException(1) (1.8.1 0x135B6C0, from FOutputDeviceWindowsError::Serialize and
// FDebug::AssertFailed). A 1.8.1 server died with none of the codes below and nothing in its Core log (CoreV2 #352).
// The ensures raise the same code inside their own __try, and the game carries on. So did 5.41's hang report: a server's
// "Hang detected on GameThread" (a 56 s garbage collection on a PC short of memory, 2026-11-11) went
// FThreadHeartBeat::Run (0x15C5760) -> the ensure report (0x16884B0) -> RaiseException(1) at 0x1689B20, and the
// server kept running. So the line says it may be either, and these have their own count, so reports the game
// survives can't use up the crashes' lines.
// Later builds don't survive a hang: FThreadHeartBeat::OnHang (9.10 0x1D84B60, 14.00 0x32AEC60) writes the stack to the
// engine's log and calls FPlatformMisc::RequestExit(true), which ends the process with no exception. 12.61, 13.00 and
// 14.00 servers ended so after 30 s without a heartbeat. FortniteGame.log has the "Hang detected on GameThread" line, and
// LogEngineHangs below copies it.
static constexpr DWORD EngineErrorReportCode = 1;
// Later engines raise a code of their own for each kind, with a pointer to an FAssertInfo { const TCHAR* ErrorMessage;
// int32 NumStackFramesToIgnore; } as the one argument: 11.11 CL-10082788's fatal errors are 0x4000 (0x2344C70), its GPU
// crashes 0x8000 (0x23463C0). An 11.10 server ended with nothing in its log for it (CoreV2 #922). 🟡 Not seen in a
// build: 0x2000 for an ensure, and UE 4.22's and 4.23's 2 (a failed check) and 3 (a GPU crash).
static constexpr DWORD EngineEnsureCode = 0x2000;
static constexpr DWORD EngineFatalErrorCode = 0x4000;
static constexpr DWORD EngineGPUCrashCode = 0x8000;
static constexpr DWORD EngineOldAssertCode = 2;
static constexpr DWORD EngineOldGPUCrashCode = 3;
// MSVC's C++ throw. Core catches none, so one Core throws ends the process.
static constexpr DWORD CppExceptionCode = 0xE06D7363;

[[maybe_unused]] static bool IsThrownByCore(const EXCEPTION_RECORD* Record)
{
    // ExceptionInformation[3] is the image base of the module that threw (x64).
    static const ULONG_PTR CoreBase = []
    {
        HMODULE Module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&IsThrownByCore), &Module);
        return reinterpret_cast<ULONG_PTR>(Module);
    }();
    return Record->NumberParameters >= 4 && CoreBase && Record->ExceptionInformation[3] == CoreBase;
}

// Only these: Windows raises other low codes of its own (RPC's errors) and catches them.
static bool IsFatalEngineError(const EXCEPTION_RECORD* Record)
{
    switch (Record->ExceptionCode)
    {
    case EngineFatalErrorCode:
    case EngineGPUCrashCode:
    case EngineOldAssertCode:
    case EngineOldGPUCrashCode:
        return true;
    default:
        return false;
    }
}

static bool IsSurvivableEngineReport(const EXCEPTION_RECORD* Record)
{
    return Record->ExceptionCode == EngineErrorReportCode || Record->ExceptionCode == EngineEnsureCode;
}

static bool IsCrash(const EXCEPTION_RECORD* Record)
{
    switch (Record->ExceptionCode)
    {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_IN_PAGE_ERROR:
        return true;
#if WITH_SERVER_CODE
    case EXCEPTION_STACK_OVERFLOW:
        return true;
    case CppExceptionCode:
        return IsThrownByCore(Record);
#endif
    default:
#if WITH_SERVER_CODE
        return IsFatalEngineError(Record) || IsSurvivableEngineReport(Record);
#else
        return false;
#endif
    }
}

// Any other exception of error severity (0xC0000000 and up, other modules' C++ throws among them). The engine's crash
// handler takes every code: the __except around GuardedMain and each FRunnableThreadWin::Run (ReportCrash, which
// starts CrashReportClient.exe) goes on to HandleError and FPlatformMisc::RequestExit(true), whose TerminateProcess
// gives exit code 3 (GIsCriticalError ? 3 : 0, 1.8.1 0x135D050). A 1.8.1 server exited with 3 (CoreV2 #352), so a
// crash on a code outside IsCrash's list is named too. These have their own count, so ones the game survives can't
// use up the crashes' lines.
[[maybe_unused]] static bool IsOtherError(const EXCEPTION_RECORD* Record)
{
    return (Record->ExceptionCode & 0xC0000000) == 0xC0000000;
}

// Memory that may be anything is read without faulting.
template <typename T>
static bool SafeRead(uintptr_t Address, T& Out)
{
    SIZE_T Read = 0;
    return Address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(Address), &Out, sizeof(T), &Read) && Read == sizeof(T);
}

static std::wstring ReadText(uintptr_t Address)
{
    constexpr size_t MaxLength = 2048;
    std::wstring Text;
    wchar_t Character = 0;
    while (Text.size() < MaxLength && SafeRead(Address + Text.size() * sizeof(wchar_t), Character) && Character)
    {
        Text += Character;
    }
    return Text;
}

// An engine report's message: the argument is an FAssertInfo, whose first member is the text.
static std::wstring EngineErrorMessage(const EXCEPTION_RECORD* Record)
{
    uintptr_t Text = 0;
    if (Record->NumberParameters < 1 || !SafeRead(static_cast<uintptr_t>(Record->ExceptionInformation[0]), Text))
    {
        return {};
    }
    std::wstring Message = ReadText(Text);
    std::replace_if(Message.begin(), Message.end(), [](wchar_t Character) { return Character == L'\r' || Character == L'\n'; }, L' ');
    return Message.empty() ? Message : L": " + Message;
}

static std::wstring ModuleName(HMODULE Module)
{
    wchar_t Path[MAX_PATH] = {};
    if (!GetModuleFileNameW(Module, Path, MAX_PATH))
    {
        return std::format(L"0x{:X}", reinterpret_cast<uintptr_t>(Module));
    }
    const std::wstring_view Name = Path;
    const size_t Slash = Name.find_last_of(L"\\/");
    return std::wstring(Slash == std::wstring_view::npos ? Name : Name.substr(Slash + 1));
}

static std::wstring Describe(DWORD64 Address)
{
    HMODULE Module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(Address), &Module) || !Module)
    {
        return std::format(L"0x{:X}", Address);
    }
    return std::format(L"{}+0x{:X}", ModuleName(Module), Address - reinterpret_cast<DWORD64>(Module));
}

#if WITH_SERVER_CODE
// A C++ throw's type (its ThrowInfo's first catchable type, decorated, e.g. ".?AVout_of_range@std@@") and the module
// that threw it. ExceptionInformation: [0] the MSVC magic, [2] the ThrowInfo, [3] the thrower's image base, which the
// x64 ThrowInfo's offsets are relative to: ThrowInfo { attributes, pmfnUnwind, pForwardCompat, pCatchableTypeArray },
// CatchableTypeArray { count, types[] }, CatchableType { properties, pType, ... }, TypeDescriptor { vftable, spare,
// name[] }.
static std::wstring DescribeCppException(const EXCEPTION_RECORD* Record)
{
    if (Record->NumberParameters < 4 || Record->ExceptionInformation[0] < 0x19930520 || Record->ExceptionInformation[0] > 0x19930522)
    {
        return L" (C++ exception)";
    }
    const auto ImageBase = static_cast<uintptr_t>(Record->ExceptionInformation[3]);
    const auto* ThrowInfo = reinterpret_cast<const int32_t*>(Record->ExceptionInformation[2]);
    std::wstring Type = L"of unknown type";
    if (ImageBase && ThrowInfo && !IsBadReadPtr(ThrowInfo, 4 * sizeof(int32_t)) && ThrowInfo[3])
    {
        const auto* Types = reinterpret_cast<const int32_t*>(ImageBase + ThrowInfo[3]);
        const auto* Catchable = !IsBadReadPtr(Types, 2 * sizeof(int32_t)) && Types[0] > 0 ? reinterpret_cast<const int32_t*>(ImageBase + Types[1]) : nullptr;
        const char* Name = Catchable && !IsBadReadPtr(Catchable, 2 * sizeof(int32_t)) ? reinterpret_cast<const char*>(ImageBase + Catchable[1] + 2 * sizeof(void*)) : nullptr;
        if (Name && !IsBadStringPtrA(Name, 256))
        {
            Type.assign(Name, Name + strnlen(Name, 256));
        }
    }
    return std::format(L" (C++ exception {} thrown by {})", Type, ImageBase ? ModuleName(reinterpret_cast<HMODULE>(ImageBase)) : L"an unknown module");
}
#endif

static std::wstring KindOf(const EXCEPTION_RECORD* Record)
{
    switch (Record->ExceptionCode)
    {
    case EXCEPTION_STACK_OVERFLOW:
        return L" (stack overflow)";
    case EngineErrorReportCode:
        return L" (engine error report: a fatal error, or an ensure or hang report the game carries on from; FortniteGame.log says which)";
    case EngineEnsureCode:
        return L" (engine ensure, the game carries on from it)" + EngineErrorMessage(Record);
    case EngineFatalErrorCode:
    case EngineOldAssertCode:
        return L" (the engine's fatal error, which ends the process)" + EngineErrorMessage(Record);
    case EngineGPUCrashCode:
    case EngineOldGPUCrashCode:
        return L" (the engine's GPU crash, which ends the process)" + EngineErrorMessage(Record);
#if WITH_SERVER_CODE
    case CppExceptionCode:
        return DescribeCppException(Record);
#endif
    default:
        return L"";
    }
}

#if WITH_SERVER_CODE
// The addresses say where a crash happened, not on what. A 6.02 server died in FObjectReplicator::ReplicateProperties
// (0x250DF1B, CoreV2 #413), on an actor channel's replicator that had been freed: the report had the code's
// addresses and five registers, and neither the channel (r12 there) nor its actor, so which actor it was, and
// whether it was destroyed, could not be read from it. After the report, the registers it leaves out and the
// objects that the registers and the faulting frames' stack point to are named: class, name, and whether the object
// is pending kill. An actor channel's actor is named with it.
static constexpr int32_t MaxObjectStackSlots = 512;
static constexpr int32_t MaxListedObjects = 40;

// A live object's address is the one its InternalIndex's entry of GUObjectArray holds (UObjectBase: the vtable,
// ObjectFlags, then InternalIndex at +0xC); a freed object's entry is empty or another object's.
static const FUObjectItem* ObjectItemAt(uintptr_t Value)
{
    constexpr uintptr_t InternalIndexOffset = sizeof(void*) + sizeof(int32_t);
    const FUObjectArray* Array = Natives::GUObjectArray;
    int32_t Index = -1;
    if (!Array || (Value & 7) != 0 || !SafeRead(Value + InternalIndexOffset, Index) || Index < 0 || Index >= Array->GetObjectArrayNum())
    {
        return nullptr;
    }
    const FUObjectItem* Item = Array->IndexToObject(Index);
    uintptr_t Object = 0;
    return Item && SafeRead(reinterpret_cast<uintptr_t>(Item) + offsetof(FUObjectItem, Object), Object) && Object == Value ? Item : nullptr;
}

static std::wstring DescribeObject(uintptr_t Value, const FUObjectItem* Item)
{
    const UObject* Object = reinterpret_cast<const UObject*>(Value);
    const UClass* Class = Object->GetClass();
    const bool bClass = Class && ObjectItemAt(reinterpret_cast<uintptr_t>(Class));
    std::wstring Text = std::format(L"{} {}", bClass ? Class->GetName().ToStdString() : std::wstring(L"(no class)"), Object->GetName().ToStdString());
    if (Item->IsPendingKill())
    {
        Text += L" (pending kill)";
    }
    if (Item->IsUnreachable())
    {
        Text += L" (unreachable)";
    }
    return Text;
}

static void LogObjectsUnguarded(const CONTEXT& Fault)
{
    std::wstring Text = std::format(L"The exception's other registers, and the objects its registers and stack point to:\n    rbx {:X} rbp {:X} rsi {:X} rdi {:X} r10 {:X} r11 {:X} r12 {:X} r13 {:X} r14 {:X} r15 {:X}",
        Fault.Rbx, Fault.Rbp, Fault.Rsi, Fault.Rdi, Fault.R10, Fault.R11, Fault.R12, Fault.R13, Fault.R14, Fault.R15);
    std::vector<uintptr_t> Seen;
    int32_t Listed = 0;
    const auto List = [&Text, &Seen, &Listed](const std::wstring& Where, uintptr_t Value)
    {
        const FUObjectItem* Item = Listed < MaxListedObjects && std::find(Seen.begin(), Seen.end(), Value) == Seen.end() ? ObjectItemAt(Value) : nullptr;
        if (!Item)
        {
            return;
        }
        Seen.push_back(Value);
        ++Listed;
        Text += std::format(L"\n    {} {:X} is {}", Where, Value, DescribeObject(Value, Item));
        // The actor a channel replicates is what a crash in its replication is about.
        UActorChannel* Channel = Cast<UActorChannel>(reinterpret_cast<UObject*>(Value));
        const uintptr_t Actor = Channel ? reinterpret_cast<uintptr_t>(static_cast<AActor*>(Channel->Actor)) : 0;
        if (const FUObjectItem* ActorItem = Actor ? ObjectItemAt(Actor) : nullptr)
        {
            Text += std::format(L", whose actor {:X} is {}", Actor, DescribeObject(Actor, ActorItem));
        }
        else if (Channel)
        {
            Text += Actor ? std::format(L", whose actor {:X} is no live object", Actor) : std::wstring(L", which has no actor");
        }
    };
    const std::pair<const wchar_t*, DWORD64> Registers[] = {
        { L"rax", Fault.Rax }, { L"rbx", Fault.Rbx }, { L"rcx", Fault.Rcx }, { L"rdx", Fault.Rdx }, { L"rsi", Fault.Rsi }, { L"rdi", Fault.Rdi }, { L"rbp", Fault.Rbp },
        { L"r8", Fault.R8 }, { L"r9", Fault.R9 }, { L"r10", Fault.R10 }, { L"r11", Fault.R11 }, { L"r12", Fault.R12 }, { L"r13", Fault.R13 }, { L"r14", Fault.R14 }, { L"r15", Fault.R15 } };
    for (const auto& [Name, Value] : Registers)
    {
        List(Name, static_cast<uintptr_t>(Value));
    }
    for (int32_t Slot = 0; Slot < MaxObjectStackSlots; ++Slot)
    {
        uintptr_t Value = 0;
        if (!SafeRead(static_cast<uintptr_t>(Fault.Rsp) + Slot * sizeof(uintptr_t), Value))
        {
            break;
        }
        List(std::format(L"[rsp+{:X}]", Slot * sizeof(uintptr_t)), Value);
    }
    if (Listed == 0)
    {
        Text += L"\n    none of them is an object";
    }
    Log::Error(L"{}", Text);
}

// Two 14.60 servers on one PC (CoreV2 #1247, an AMD Ryzen 7 1700) died in the significance manager's ParallelFor, in the two
// getters of a vehicle's driver and seat component (IFortVehicleInterface, +0x3B0), in states their code can't reach:
//   0x2054F30  sub rsp,28; mov rax,[rcx]; (+7) call [rax+4A8]; ...      0x1024F70  mov rax,[rcx+888]; (+7) ret
// One faulted at 0x2054F37 with rsp as on entry and rax the seat component: 0x1024F70's first 7 bytes had run there. The
// other had called 0x1024F70 and ran on from a stale stack word, rsp 0x20 below the return address and rax the vtable:
// 0x2054F30's first 7 bytes, then the ret. The vehicles were alive, the image has both functions intact and Core patches
// neither. 🟡 Best guess: that processor ran the wrong instructions. The code as it is in memory settles it: intact
// bytes here mean the processor, changed ones mean something wrote over them.
static std::wstring CodeAt(uintptr_t Address, int32_t Before, int32_t After)
{
    std::wstring Text = Describe(Address) + L":";
    for (int32_t Offset = -Before; Offset < After; ++Offset)
    {
        uint8_t Byte = 0;
        const std::wstring_view Separator = Offset == 0 && Before ? L" | " : L" ";
        Text += SafeRead(Address + Offset, Byte) ? std::format(L"{}{:02X}", Separator, Byte) : std::format(L"{}??", Separator);
    }
    return Text;
}

static void LogCodeUnguarded(const CONTEXT& Fault)
{
    constexpr int32_t NumStackSlots = 32;
    constexpr int32_t MaxCallers = 3;

    int32_t Processor[12] = {};
    for (int32_t Leaf = 0; Leaf < 3; ++Leaf)
    {
        __cpuid(&Processor[Leaf * 4], static_cast<int32_t>(0x80000002 + Leaf));
    }
    const char* Name = reinterpret_cast<const char*>(Processor);
    std::wstring Text = std::format(L"The code in memory at the exception, on {}:\n    rip {}", std::wstring(Name, Name + strnlen(Name, sizeof(Processor))), CodeAt(Fault.Rip, 16, 16));

    const DWORD64 Registers[] = { Fault.Rax, Fault.Rcx, Fault.Rdx, Fault.Rbx, Fault.Rsp, Fault.Rbp, Fault.Rsi, Fault.Rdi };
    int32_t Callers = 0;
    for (int32_t Slot = 0; Slot < NumStackSlots && Callers < MaxCallers; ++Slot)
    {
        uintptr_t Return = 0;
        HMODULE Module = nullptr;
        if (!SafeRead(static_cast<uintptr_t>(Fault.Rsp) + Slot * sizeof(uintptr_t), Return) || !Return
            || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(Return), &Module))
        {
            continue;
        }
        ++Callers;
        Text += std::format(L"\n    [rsp+{:X}] {}", Slot * sizeof(uintptr_t), CodeAt(Return, 16, 8));

        // call [reg+disp32]: what it calls, if the register still holds the vtable.
        uint8_t Opcode = 0;
        uint8_t ModRm = 0;
        int32_t Displacement = 0;
        uintptr_t Callee = 0;
        if (SafeRead(Return - 6, Opcode) && SafeRead(Return - 5, ModRm) && SafeRead(Return - 4, Displacement) && Opcode == 0xFF && (ModRm & 0xF8) == 0x90 && (ModRm & 7) != 4
            && SafeRead(static_cast<uintptr_t>(Registers[ModRm & 7]) + Displacement, Callee))
        {
            Text += std::format(L"\n        calls {}", CodeAt(Callee, 0, 16));
        }
    }
    Log::Error(L"{}", Text);
}

static void LogCode(const CONTEXT* Fault)
{
    __try
    {
        LogCodeUnguarded(*Fault);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

// The names are the game's (FName::ToString, on the game's allocator), in a process that has just faulted: a second
// fault in here ends this part only, the report itself is in the log by then.
static void LogObjects(const CONTEXT* Fault)
{
    __try
    {
        LogObjectsUnguarded(*Fault);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}
#endif

// The stack from the context's frame, unwound with the modules' unwind data (RtlVirtualUnwind); a frame without any
// (a leaf, or code without .pdata) returns to the address at the top of its stack.
static void AppendStack(std::wstring& Text, CONTEXT Context)
{
    for (int Frame = 0; Frame < MaxFrames && Context.Rip; ++Frame)
    {
        Text += std::format(L"\n    #{:02} {}", Frame, Describe(Context.Rip));
        DWORD64 ImageBase = 0;
        PRUNTIME_FUNCTION Function = RtlLookupFunctionEntry(Context.Rip, &ImageBase, nullptr);
        if (Function)
        {
            void* HandlerData = nullptr;
            DWORD64 EstablisherFrame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, ImageBase, Context.Rip, Function, &Context, &HandlerData, &EstablisherFrame, nullptr);
        }
        else
        {
            if (IsBadReadPtr(reinterpret_cast<const void*>(Context.Rsp), sizeof(DWORD64)))
            {
                break;
            }
            Context.Rip = *reinterpret_cast<const DWORD64*>(Context.Rsp);
            Context.Rsp += sizeof(DWORD64);
        }
    }
}

#if WITH_SERVER_CODE
// The C runtime ends the process without raising anything a vectored handler sees: abort() (std::terminate's end, so
// an exception leaving a noexcept function or a joinable std::thread destroyed too), a pure virtual call and an
// invalid parameter go to these handlers or to __fastfail. Core has its own copy of the runtime (/MT), and these are
// its handlers; the game's runtime is ucrtbase.dll, whose abort() Install sets the same handler for.
static std::atomic<int> LoggedRuntimeErrors = 0;

static __declspec(noinline) void LogRuntimeError(const std::wstring& What)
{
    if (bInHandler || LoggedRuntimeErrors.fetch_add(1) >= MaxLoggedExceptions)
    {
        return;
    }
    bInHandler = true;
    CONTEXT Context = {};
    RtlCaptureContext(&Context);
    std::wstring Text = std::format(L"{} (thread {})", What, GetCurrentThreadId());
    AppendStack(Text, Context);
    Log::Error(L"{}", Text);
    bInHandler = false;
}

// abort() ends the process after this returns.
static void __cdecl OnAbort(int)
{
    LogRuntimeError(L"The process is ending: abort() or std::terminate was called");
}

static void __cdecl OnPurecall()
{
    LogRuntimeError(L"A pure virtual function was called");
    // _purecall calls abort() after this returns.
}

static void __cdecl OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t)
{
    LogRuntimeError(L"A C runtime function was given an invalid parameter");
    // What the runtime does without a handler.
    __fastfail(FAST_FAIL_INVALID_ARG);
}
#endif

#if WITH_SERVER_CODE
// FThreadHeartBeat::OnHang (14.20 0x33C0BF0) logs the hung thread's stack from FHeartBeatThread, before it ends the server
// ([Core.System] HangsAreFatal), and the thread runs again by then. From 1.7.2 to 14.20 the report is "Hang detected on %s
// (thread hasn't sent a heartbeat for %.2f seconds):", a line for each frame ("  0x<address> <module>!UnknownFunction []"),
// and "Hang detected on %s:" with the first 512 characters of those lines again. Core's log gets the frames as
// module+offset, as a crash's stack.
class FOutputDeviceHangReport final : public FOutputDevice
{
public:
    void Serialize(const wchar_t* V, int32_t Verbosity, const FName& Category) override
    {
        if (!V)
        {
            return;
        }
        const uint32_t ThreadId = GetCurrentThreadId();
        if (StartsWith(V, L"Hang detected on "))
        {
            if (ReportingThreadId.exchange(0) == ThreadId)
            {
                Log::Error(L"Engine: {}", Report);
                return;
            }
            Report = V;
            NumFrames = 0;
            ReportingThreadId = ThreadId;
        }
        else if (ReportingThreadId == ThreadId && StartsWith(V, L"  0x"))
        {
            Report += std::format(L"\n    #{:02} {}", NumFrames++, Describe(std::wcstoull(V + 2, nullptr, 16)));
        }
    }

    // The log hands such a device each line on the thread that logs it (older engines as OnHang flushes the log). Any other
    // waits for the game thread.
    bool CanBeUsedOnAnyThread() const override { return true; }
    bool CanBeUsedOnMultipleThreads() const override { return true; }

private:
    static bool StartsWith(const wchar_t* Line, std::wstring_view Start)
    {
        return std::wcsncmp(Line, Start.data(), Start.size()) == 0;
    }

    // The thread in the middle of a report (only FHeartBeatThread writes one), the only one that touches the other two.
    std::atomic<uint32_t> ReportingThreadId = 0;
    std::wstring Report;
    int32_t NumFrames = 0;
};

void CrashLog::LogEngineHangs()
{
    if (!Natives::GetGlobalLogSingleton || !Natives::FOutputDeviceRedirector_AddOutputDevice)
    {
        return;
    }
    // The log calls the device for every line: a virtual in another place would end the server.
    if (!Finder::HasOutputDeviceLayout(GLog))
    {
        Log::Warning(L"CrashLog: this build's FOutputDevice isn't laid out as Core's, a hang is only reported in the engine's own log");
        return;
    }
    // Never destroyed: the engine's log keeps it to the end of the process, and only tears it down.
    static FOutputDeviceHangReport* const Device = new FOutputDeviceHangReport();
    GLog->AddOutputDevice(Device);
    Log::Info(L"CrashLog: the engine's report of a hung thread is copied here");
}
#endif

#if WITH_SERVER_CODE
// The stack may be what broke: a second fault in the walk ends this part only.
static void AppendStackGuarded(std::wstring& Text, const CONTEXT* Fault)
{
    __try
    {
        AppendStack(Text, *Fault);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}
#endif

static void Report(const EXCEPTION_RECORD* Record, const CONTEXT& Fault, DWORD ThreadId);

#if WITH_SERVER_CODE
// The report is made on a thread of its own: formatting it and walking the stack takes more stack than a thread that has just
// overflowed has left, and a second fault with no stack left ends the process without a word (exit code 0xC0000005).
static HANDLE ReportAsked = nullptr;
static HANDLE ReportDone = nullptr;
static std::atomic_flag bReportThreadTaken = ATOMIC_FLAG_INIT;
static const EXCEPTION_POINTERS* ReportedException = nullptr;
static DWORD ReportedThreadId = 0;

static DWORD WINAPI ReportThread(void*)
{
    // A fault of its own is not reported again.
    bInHandler = true;
    while (WaitForSingleObject(ReportAsked, INFINITE) == WAIT_OBJECT_0)
    {
        Report(ReportedException->ExceptionRecord, *ReportedException->ContextRecord, ReportedThreadId);
        SetEvent(ReportDone);
    }
    return 0;
}

// False if the thread isn't there or reports another thread's exception. The wait has an end: the faulting thread may hold a
// lock the report needs. The flag then stays taken, as the report may still read the exception.
static bool ReportOnOwnThread(const EXCEPTION_POINTERS* Pointers)
{
    if (!ReportDone || bReportThreadTaken.test_and_set())
    {
        return false;
    }
    ReportedException = Pointers;
    ReportedThreadId = GetCurrentThreadId();
    SetEvent(ReportAsked);
    if (WaitForSingleObject(ReportDone, 10000) == WAIT_OBJECT_0)
    {
        bReportThreadTaken.clear();
    }
    return true;
}
#endif

static LONG CALLBACK OnException(PEXCEPTION_POINTERS Pointers)
{
    const EXCEPTION_RECORD* Record = Pointers ? Pointers->ExceptionRecord : nullptr;
    if (!Record || !Pointers->ContextRecord || bInHandler)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const bool bCrash = IsCrash(Record);
#if WITH_SERVER_CODE
    const bool bOtherError = !bCrash && IsOtherError(Record);
#else
    const bool bOtherError = false;
#endif
    std::atomic<int>& Logged = IsSurvivableEngineReport(Record) ? LoggedEngineErrorReports : bCrash ? LoggedExceptions : LoggedOtherExceptions;
    if ((!bCrash && !bOtherError) || Logged.fetch_add(1) >= MaxLoggedExceptions)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    bInHandler = true;
#if WITH_SERVER_CODE
    if (!ReportOnOwnThread(Pointers))
#endif
    {
        Report(Record, *Pointers->ContextRecord, GetCurrentThreadId());
    }
    bInHandler = false;
    return EXCEPTION_CONTINUE_SEARCH;
}

static void Report(const EXCEPTION_RECORD* Record, const CONTEXT& Fault, DWORD ThreadId)
{
    // Logged when raised, before any handler: one the game catches and survives is logged too, hence "exception",
    // and only the first few are.
    std::wstring Text = std::format(L"Exception 0x{:08X}{} at {} (thread {})", Record->ExceptionCode, KindOf(Record), Describe(reinterpret_cast<DWORD64>(Record->ExceptionAddress)), ThreadId);
    if ((Record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || Record->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && Record->NumberParameters >= 2)
    {
        const ULONG_PTR Operation = Record->ExceptionInformation[0];
        Text += std::format(L", {} 0x{:X}", Operation == 0 ? L"reading" : Operation == 8 ? L"executing" : L"writing", Record->ExceptionInformation[1]);
        MEMORY_BASIC_INFORMATION Page = {};
        if (VirtualQuery(reinterpret_cast<const void*>(Record->ExceptionInformation[1]), &Page, sizeof(Page)))
        {
            Text += std::format(L" (page protection 0x{:X}, state 0x{:X})", Page.Protect, Page.State);
        }
    }

#if WITH_SERVER_CODE
    // Where it was, before anything that may fault or wait.
    Log::Error(L"{}, rsp 0x{:X}", Text, Fault.Rsp);
    AppendStackGuarded(Text, &Fault);
#else
    AppendStack(Text, Fault);
#endif

    // 1.9.1's moved code (Finder::HasMovedCode) has no unwind data and jumps through the stack, so the walk above
    // can stop at its first frame: the module addresses near the top of the stack show where the fault came from.
    Text += std::format(L"\n    rax {:X} rcx {:X} rdx {:X} r8 {:X} r9 {:X} rsp {:X}", Fault.Rax, Fault.Rcx, Fault.Rdx, Fault.R8, Fault.R9, Fault.Rsp);
    int32_t Listed = 0;
    for (int32_t Slot = 0; Slot < 96 && Listed < 12; ++Slot)
    {
        const auto* Value = reinterpret_cast<const DWORD64*>(Fault.Rsp) + Slot;
        if (IsBadReadPtr(Value, sizeof(DWORD64)))
        {
            break;
        }
        HMODULE Module = nullptr;
        if (*Value && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(*Value), &Module))
        {
            Text += std::format(L"\n    [rsp+{:X}] {}", Slot * 8, Describe(*Value));
            ++Listed;
        }
    }

    Log::Error(L"{}", Text);
#if WITH_SERVER_CODE
    // A fault in code (not a stack overflow, which leaves no room for it, nor a report the code raised itself).
    if (IsCrash(Record) && Record->ExceptionCode != EXCEPTION_STACK_OVERFLOW && !IsSurvivableEngineReport(Record) && !IsFatalEngineError(Record) && Record->ExceptionCode != CppExceptionCode)
    {
        LogCode(&Fault);
        LogObjects(&Fault);
    }
#endif
}

#if WITH_SERVER_CODE
void CrashLog::ReserveStack()
{
    ULONG StackGuarantee = 64 * 1024;
    SetThreadStackGuarantee(&StackGuarantee);
}
#endif

void CrashLog::Install()
{
#if WITH_SERVER_CODE
    // On an unpacked build Install runs on the main (game) thread. On a packed one it doesn't: the game thread's start-up
    // (Server/Boot.cpp) calls ReserveStack there.
    ReserveStack();
    ReportAsked = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ReportDone = ReportAsked ? CreateEventW(nullptr, FALSE, FALSE, nullptr) : nullptr;
    if (const HANDLE Thread = ReportDone ? CreateThread(nullptr, 1024 * 1024, &ReportThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr) : nullptr)
    {
        CloseHandle(Thread);
    }
    else
    {
        ReportDone = nullptr;
    }
    std::signal(SIGABRT, &OnAbort);
    _set_purecall_handler(&OnPurecall);
    _set_invalid_parameter_handler(&OnInvalidParameter);
    using FSignal = _crt_signal_t(__cdecl*)(int, _crt_signal_t);
    HMODULE GameRuntime = GetModuleHandleW(L"ucrtbase.dll");
    if (const FSignal GameSignal = GameRuntime ? reinterpret_cast<FSignal>(GetProcAddress(GameRuntime, "signal")) : nullptr)
    {
        // A handler the game set itself stays.
        const _crt_signal_t Previous = GameSignal(SIGABRT, &OnAbort);
        if (Previous != SIG_DFL && Previous != SIG_ERR)
        {
            GameSignal(SIGABRT, Previous);
        }
    }
#endif
    if (!AddVectoredExceptionHandler(1, &OnException))
    {
        Log::Warning(L"CrashLog: AddVectoredExceptionHandler failed ({}), crashes won't be logged", GetLastError());
    }
}
