#include "pch.h"
#include "Hooks.h"
#include "Finder.h"
#include "Log.h"
#include "../../ThirdParty/MinHook/src/hde/hde64.h"

#include <atomic>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

static std::mutex StubMutex;
static uint8_t* StubPage = nullptr;
static size_t StubUsed = 0;
static constexpr size_t StubPageSize = 0x1000;
static constexpr size_t StubSize = 16;

static uint8_t* AllocatePageNear(void* Near)
{
    SYSTEM_INFO SystemInfo = {};
    GetSystemInfo(&SystemInfo);

    const uintptr_t Granularity = SystemInfo.dwAllocationGranularity;
    const uintptr_t Origin = reinterpret_cast<uintptr_t>(Near) & ~(Granularity - 1);
    const uintptr_t MinAddress = reinterpret_cast<uintptr_t>(SystemInfo.lpMinimumApplicationAddress);
    const uintptr_t MaxAddress = reinterpret_cast<uintptr_t>(SystemInfo.lpMaximumApplicationAddress);
    constexpr uintptr_t Range = 0x7FF00000;

    for (uintptr_t Offset = Granularity; Offset < Range; Offset += Granularity)
    {
        for (const uintptr_t Candidate : { Origin + Offset, Origin - Offset })
        {
            if (Candidate < MinAddress || Candidate > MaxAddress)
            {
                continue;
            }

            if (void* Page = VirtualAlloc(reinterpret_cast<void*>(Candidate), StubPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE))
            {
                return static_cast<uint8_t*>(Page);
            }
        }
    }

    return nullptr;
}

static uint8_t* CreateJumpStub(void* Near, void* Destination)
{
    std::scoped_lock Lock(StubMutex);

    if (!StubPage || StubUsed + StubSize > StubPageSize)
    {
        StubPage = AllocatePageNear(Near);
        StubUsed = 0;
        if (!StubPage)
        {
            return nullptr;
        }
    }

    uint8_t* Stub = StubPage + StubUsed;
    StubUsed += StubSize;

    Stub[0] = 0xFF;
    Stub[1] = 0x25;
    *reinterpret_cast<int32_t*>(Stub + 2) = 0;
    *reinterpret_cast<void**>(Stub + 6) = Destination;
    FlushInstructionCache(GetCurrentProcess(), Stub, StubSize);
    return Stub;
}

static bool IsRel32Reachable(const uint8_t* From, const void* To)
{
    const int64_t Distance = reinterpret_cast<const uint8_t*>(To) - From;
    return Distance >= INT32_MIN && Distance <= INT32_MAX;
}
namespace
{

    // Code changes held back by HoldCode, in the order they were asked for.
    struct FHeldWrite
    {
        std::wstring Name;
        void* Address = nullptr;
        std::vector<uint8_t> Bytes;
    };
}

static std::mutex HeldMutex;
static bool bHoldingCode = false;
static bool bEnableHeld = false;
static std::vector<FHeldWrite> HeldWrites;

static bool Write(std::wstring_view Name, void* Address, std::span<const uint8_t> Bytes)
{
    DWORD OldProtection = 0;
    if (!Address || !VirtualProtect(Address, Bytes.size(), PAGE_EXECUTE_READWRITE, &OldProtection))
    {
        Log::Error(L"Hook {}: cannot write 0x{:X} bytes at 0x{:X}", Name, Bytes.size(), reinterpret_cast<uintptr_t>(Address));
        return false;
    }

    memcpy(Address, Bytes.data(), Bytes.size());
    VirtualProtect(Address, Bytes.size(), OldProtection, &OldProtection);
    FlushInstructionCache(GetCurrentProcess(), Address, Bytes.size());

    Log::Info(L"Hook {}: patched 0x{:X} bytes at 0x{:X}", Name, Bytes.size(), reinterpret_cast<uintptr_t>(Address));
    return true;
}

// Set once EnableAll's detours are in: one that is made later goes in by itself. The server's only: the client DLLs keep theirs as they were.
static std::atomic<bool> bDetoursEnabled = false;

static bool EnableDetours()
{
    const MH_STATUS Status = MH_EnableHook(MH_ALL_HOOKS);
    if (Status != MH_OK)
    {
        Log::Error(L"Hooks: MH_EnableHook failed ({})", static_cast<int32_t>(Status));
        return false;
    }
#if WITH_SERVER_CODE
    bDetoursEnabled = true;
#endif
    return true;
}

// Whether the function's own instructions fill a rel32 jump, none of them a return.
static bool HasRoomForJump(const uint8_t* Function)
{
    uint32_t Length = 0;
    while (Length < 5)
    {
        hde64s Instruction{};
        const uint32_t Size = hde64_disasm(Function + Length, &Instruction);
        if ((Instruction.flags & F_ERROR) || Instruction.opcode == 0xC3 || Instruction.opcode == 0xC2 || Instruction.opcode == 0xCC)
        {
            return false;
        }
        Length += Size;
    }
    return true;
}

bool Hooks::Detour(std::wstring_view Name, void* Target, void* Replacement, void** Original)
{
    if (!Target)
    {
        Log::Error(L"Hook {}: target not found", Name);
        return false;
    }

    // 16.00 (CL 15685441) was linked with whole-program optimisation: the callers of a small function that calls nothing keep
    // values in the volatile registers it leaves alone, which a replacement doesn't. Named here so that its callers get read.
    if (Finder::HasColdPieces())
    {
        const uintptr_t Function = reinterpret_cast<uintptr_t>(Target);
        if (Finder::DirectCalls(Function, Finder::FunctionEnd(Function)).empty())
        {
            Log::Warning(L"Hook {}: 0x{:X} calls nothing directly, its callers may count on registers it doesn't touch", Name, Function - Finder::ImageBase());
        }
    }

    const MH_STATUS Status = MH_CreateHook(Target, Replacement, Original);
    if (Status == MH_ERROR_UNSUPPORTED_FUNCTION && !Original && HasRoomForJump(static_cast<const uint8_t*>(Target)))
    {
        // MinHook decodes one instruction more than the jump needs, which can lie past the function's end: 14.60 fills the
        // gap after CanCreateInCurrentContext (0x370F060, 10 bytes) with bytes that are no instruction. Nobody asks for the
        // original here, so nothing has to be copied and the jump alone does.
        uint8_t* const Function = static_cast<uint8_t*>(Target);
        void* const Destination = IsRel32Reachable(Function + 5, Replacement) ? Replacement : CreateJumpStub(Target, Replacement);
        if (Destination)
        {
            uint8_t Jump[5] = { 0xE9 };
            *reinterpret_cast<int32_t*>(Jump + 1) = static_cast<int32_t>(static_cast<uint8_t*>(Destination) - (Function + 5));
            return WriteBytes(Name, Function, Jump);
        }
    }
    if (Status != MH_OK)
    {
        Log::Error(L"Hook {}: MH_CreateHook failed ({})", Name, static_cast<int32_t>(Status));
        return false;
    }

    // The server's hooks of the first frame with the map come after EnableAll. Party Royale's (#1241) were made and
    // logged there, but never ran.
    if (bDetoursEnabled)
    {
        const MH_STATUS EnableStatus = MH_EnableHook(Target);
        if (EnableStatus != MH_OK)
        {
            Log::Error(L"Hook {}: MH_EnableHook failed ({})", Name, static_cast<int32_t>(EnableStatus));
            return false;
        }
    }

    Log::Info(L"Hook {}: detour at 0x{:X}{}", Name, reinterpret_cast<uintptr_t>(Target), bDetoursEnabled ? L", enabled" : L"");
    return true;
}

bool Hooks::SwapVTable(std::wstring_view Name, void** VTable, int32_t Index, void* Replacement, void** Original)
{
    if (!VTable)
    {
        Log::Error(L"Hook {}: vtable not found", Name);
        return false;
    }

    void** Slot = VTable + Index;
    DWORD OldProtection = 0;
    if (!VirtualProtect(Slot, sizeof(void*), PAGE_READWRITE, &OldProtection))
    {
        Log::Error(L"Hook {}: VirtualProtect failed on vtable slot 0x{:X}", Name, Index);
        return false;
    }

    if (Original)
    {
        *Original = *Slot;
    }
    *Slot = Replacement;
    VirtualProtect(Slot, sizeof(void*), OldProtection, &OldProtection);

    Log::Info(L"Hook {}: vtable 0x{:X} slot 0x{:X}", Name, reinterpret_cast<uintptr_t>(VTable), Index);
    return true;
}

bool Hooks::RedirectCall(std::wstring_view Name, uint8_t* CallSite, void* Destination)
{
    // A rel32 call, a rel32 tail jump (kept as a jump), or a call through an import slot (`call [rip+rel32]`) or a vtable
    // (`call [reg+disp32]`), each made a rel32 call and a nop.
    const bool bVirtualCall = CallSite && CallSite[0] == 0xFF && (CallSite[1] & 0xF8) == 0x90 && (CallSite[1] & 0x07) != 0x04;
    const bool bImportCall = CallSite && CallSite[0] == 0xFF && (CallSite[1] == 0x15 || bVirtualCall);
    if (!CallSite || (CallSite[0] != 0xE8 && CallSite[0] != 0xE9 && !bImportCall))
    {
        Log::Error(L"Hook {}: call site 0x{:X} is not a rel32, import or vtable call, or a rel32 jump", Name, reinterpret_cast<uintptr_t>(CallSite));
        return false;
    }

    void* Target = Destination;
    if (!IsRel32Reachable(CallSite + 5, Target))
    {
        Target = CreateJumpStub(CallSite, Destination);
        if (!Target)
        {
            Log::Error(L"Hook {}: no memory near the call site for a jump stub", Name);
            return false;
        }
    }

    uint8_t Bytes[6] = { bImportCall ? static_cast<uint8_t>(0xE8) : CallSite[0], 0, 0, 0, 0, 0x90 };
    *reinterpret_cast<int32_t*>(Bytes + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(Target) - (CallSite + 5));
    return WriteBytes(Name, CallSite, std::span<const uint8_t>(Bytes, bImportCall ? 6 : 5));
}

bool Hooks::InsertCall(std::wstring_view Name, uint8_t* Site, const uint8_t* Arguments, size_t ArgumentBytes, void* Destination, uint8_t* Return)
{
    uint8_t Bytes[32] = {};
    if (!Site || !Arguments || !Return || ArgumentBytes + 10 > sizeof(Bytes))
    {
        Log::Error(L"Hook {}: no place for its call", Name);
        return false;
    }

    uint8_t* const Call = Site + ArgumentBytes;
    void* const Target = IsRel32Reachable(Call + 5, Destination) ? Destination : CreateJumpStub(Call, Destination);
    if (!Target)
    {
        Log::Error(L"Hook {}: no memory near the call site for a jump stub", Name);
        return false;
    }
    std::memcpy(Bytes, Arguments, ArgumentBytes);
    Bytes[ArgumentBytes] = 0xE8;
    *reinterpret_cast<int32_t*>(Bytes + ArgumentBytes + 1) = static_cast<int32_t>(static_cast<uint8_t*>(Target) - (Call + 5));
    Bytes[ArgumentBytes + 5] = 0xE9;
    *reinterpret_cast<int32_t*>(Bytes + ArgumentBytes + 6) = static_cast<int32_t>(Return - (Call + 10));
    return WriteBytes(Name, Site, std::span<const uint8_t>(Bytes, ArgumentBytes + 10));
}

bool Hooks::CallerRegisters(const void* ReturnAddress, CONTEXT& OutRegisters)
{
    RtlCaptureContext(&OutRegisters);
    // Core's own frames: this one, what the call goes to and what that calls to get here.
    for (int32_t Frame = 0; Frame < 8; ++Frame)
    {
        DWORD64 ImageBase = 0;
        PRUNTIME_FUNCTION const Function = RtlLookupFunctionEntry(OutRegisters.Rip, &ImageBase, nullptr);
        if (!Function)
        {
            return false;
        }
        void* HandlerData = nullptr;
        DWORD64 EstablisherFrame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, ImageBase, OutRegisters.Rip, Function, &OutRegisters, &HandlerData, &EstablisherFrame, nullptr);
        if (OutRegisters.Rip == reinterpret_cast<DWORD64>(ReturnAddress))
        {
            return true;
        }
    }
    return false;
}

bool Hooks::RedirectAddress(std::wstring_view Name, uint8_t* LeaSite, void* Destination)
{
    // lea r64, [rip+rel32]: REX.W (48, or 4C for r8 to r15), 8D, ModRM 00 reg 101; the rel32 at +3 counts from +7.
    if (!LeaSite || (LeaSite[0] != 0x48 && LeaSite[0] != 0x4C) || LeaSite[1] != 0x8D || (LeaSite[2] & 0xC7) != 0x05)
    {
        Log::Error(L"Hook {}: 0x{:X} is not a rip-relative lea", Name, reinterpret_cast<uintptr_t>(LeaSite));
        return false;
    }

    void* Target = Destination;
    if (!IsRel32Reachable(LeaSite + 7, Target))
    {
        Target = CreateJumpStub(LeaSite, Destination);
        if (!Target)
        {
            Log::Error(L"Hook {}: no memory near the lea for a jump stub", Name);
            return false;
        }
    }

    uint8_t Displacement[4] = {};
    *reinterpret_cast<int32_t*>(Displacement) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(Target) - (LeaSite + 7));
    return WriteBytes(Name, LeaSite + 3, Displacement);
}

bool Hooks::WriteBytes(std::wstring_view Name, void* Address, std::span<const uint8_t> Bytes)
{
    {
        std::scoped_lock Lock(HeldMutex);
        if (bHoldingCode)
        {
            if (!Address)
            {
                Log::Error(L"Hook {}: cannot write 0x{:X} bytes at 0x0", Name, Bytes.size());
                return false;
            }
            HeldWrites.push_back({ std::wstring(Name), Address, std::vector<uint8_t>(Bytes.begin(), Bytes.end()) });
            return true;
        }
    }
    return Write(Name, Address, Bytes);
}

bool Hooks::SkipBranch(std::wstring_view Name, uint8_t* Branch)
{
    if (Branch && (Branch[0] & 0xF0) == 0x70)
    {
        const uint8_t Jump[] = { 0xEB };
        return WriteBytes(Name, Branch, Jump);
    }
    if (Branch && Branch[0] == 0x0F && (Branch[1] & 0xF0) == 0x80)
    {
        const uint8_t Jump[] = { 0x90, 0xE9 };
        return WriteBytes(Name, Branch, Jump);
    }
    Log::Error(L"Hook {}: no conditional jump at 0x{:X}", Name, reinterpret_cast<uintptr_t>(Branch));
    return false;
}

bool Hooks::EnableAll()
{
    {
        std::scoped_lock Lock(HeldMutex);
        if (bHoldingCode)
        {
            bEnableHeld = true;
            return true;
        }
    }
    return EnableDetours();
}

void Hooks::HoldCode()
{
    std::scoped_lock Lock(HeldMutex);
    bHoldingCode = true;
}

bool Hooks::ReleaseCode()
{
    std::vector<FHeldWrite> Writes;
    bool bEnable = false;
    {
        std::scoped_lock Lock(HeldMutex);
        if (!bHoldingCode)
        {
            return true;
        }
        bHoldingCode = false;
        Writes.swap(HeldWrites);
        bEnable = std::exchange(bEnableHeld, false);
    }

    Log::Info(L"Hooks: writing the {} held code patches{}", Writes.size(), bEnable ? L" and enabling the detours" : L"");
    bool bWritten = true;
    for (const FHeldWrite& Held : Writes)
    {
        bWritten = Write(Held.Name, Held.Address, Held.Bytes) && bWritten;
    }
    return (!bEnable || EnableDetours()) && bWritten;
}
