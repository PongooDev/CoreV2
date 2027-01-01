#include "pch.h"
#include "Finder.h"
#include "Packed.h"
#include "Log.h"
#include "UObject/Class.h"
#include "../../ThirdParty/MinHook/src/hde/hde64.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <emmintrin.h>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_map>

static Memcury::PE::Section TextSection()
{
    return Memcury::PE::Section::GetSection(".text");
}
namespace
{

    struct FStringReference
    {
        uint32_t Target;
        uint32_t Site;
    };

    // One .pdata entry under a function it belongs to: its own start, and the start of each entry its unwind chain names.
    struct FFunctionChunk
    {
        uint32_t Function;
        uint32_t Entry;

        bool operator<(const FFunctionChunk& Other) const
        {
            return Function != Other.Function ? Function < Other.Function : Entry < Other.Entry;
        }
        bool operator==(const FFunctionChunk& Other) const = default;
    };
}

// A byte of an instruction searched for: the one at Offset, with Mask, is Value.
namespace
{
    struct FCodeByte
    {
        size_t Offset;
        uint8_t Mask;
        uint8_t Value;
    };
}

// Calls Visit(Address) for each Address in order with Address + Length <= End whose bytes are First and Second, until it
// returns false. Sixteen addresses at a time: the code is 100 MB on 14.20 and is searched some hundreds of times as a
// server starts.
template <typename VisitorType>
static void ForEachCodeMatch(uintptr_t Begin, uintptr_t End, size_t Length, const FCodeByte& First, const FCodeByte& Second, VisitorType&& Visit)
{
    const auto Matches = [](uintptr_t Address, const FCodeByte& Byte)
    {
        const __m128i Bytes = _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(Address + Byte.Offset)), _mm_set1_epi8(static_cast<char>(Byte.Mask)));
        return static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(Bytes, _mm_set1_epi8(static_cast<char>(Byte.Value)))));
    };
    const auto MatchesOne = [](uintptr_t Address, const FCodeByte& Byte)
    {
        return (*reinterpret_cast<const uint8_t*>(Address + Byte.Offset) & Byte.Mask) == Byte.Value;
    };

    uintptr_t Address = Begin;
    for (; Address + Length + 16 <= End; Address += 16)
    {
        for (uint32_t Bits = Matches(Address, First) & Matches(Address, Second); Bits; Bits &= Bits - 1)
        {
            unsigned long Bit = 0;
            _BitScanForward(&Bit, Bits);
            if (!Visit(Address + Bit))
            {
                return;
            }
        }
    }
    for (; Address + Length <= End; ++Address)
    {
        if (MatchesOne(Address, First) && MatchesOne(Address, Second) && !Visit(Address))
        {
            return;
        }
    }
}

static std::vector<FStringReference> ScanStringReferences()
{
    std::vector<FStringReference> Found;
    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uintptr_t Base = Memcury::PE::GetModuleBase();
    const uintptr_t ReadOnlyBegin = ReadOnly.GetSectionStart().Get();
    const uintptr_t ReadOnlyEnd = ReadOnly.GetSectionEnd().Get();
    // .text's references come first; 1.9.1's moved code holds others (Finder::HasMovedCode).
    for (const auto& [Begin, End] : Finder::ExecutableSections())
    {
        const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Begin);
        const size_t Size = End - Begin;
        for (size_t Index = 0; Index + 7 <= Size; ++Index)
        {
            if ((Bytes[Index] != 0x48 && Bytes[Index] != 0x4C) || Bytes[Index + 1] != 0x8D || (Bytes[Index + 2] & 0xC7) != 0x05)
            {
                continue;
            }

            const uintptr_t Site = reinterpret_cast<uintptr_t>(Bytes + Index);
            const uintptr_t Target = Site + 7 + *reinterpret_cast<const int32_t*>(Bytes + Index + 3);
            if (Target >= ReadOnlyBegin && Target < ReadOnlyEnd)
            {
                Found.push_back({ static_cast<uint32_t>(Target - Base), static_cast<uint32_t>(Site - Base) });
            }
        }
    }
    return Found;
}

// 16.00 (CL-15685441) copies a short string into its FString with inlined SSE loads (movups xmm0, [rip+X], 0F 10, or movaps,
// 0F 28) where 15.50 passes its address to a copy: "playlistId" in AFortGameMode::InitGame's option reader (0x18A50C1), a
// credential in ConfigurePlatformServicePermissions (0x2EA0066). The load of the string's first bytes is a reference to it.
static std::vector<FStringReference> ScanStringCopies()
{
    std::vector<FStringReference> Found;
    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uintptr_t Base = Memcury::PE::GetModuleBase();
    const uintptr_t ReadOnlyBegin = ReadOnly.GetSectionStart().Get();
    const uintptr_t ReadOnlyEnd = ReadOnly.GetSectionEnd().Get();
    for (const auto& [Begin, End] : Finder::ExecutableSections())
    {
        ForEachCodeMatch(Begin, End, 7, { 0, 0xFF, 0x0F }, { 2, 0xC7, 0x05 }, [&](uintptr_t Site)
        {
            const uint8_t Opcode = *reinterpret_cast<const uint8_t*>(Site + 1);
            const uintptr_t Target = Opcode == 0x10 || Opcode == 0x28 ? Finder::RelativeTarget(Site, 3, 7) : 0;
            if (Target >= ReadOnlyBegin && Target < ReadOnlyEnd)
            {
                Found.push_back({ static_cast<uint32_t>(Target - Base), static_cast<uint32_t>(Site - Base) });
            }
            return true;
        });
    }
    return Found;
}

// Read on first use, which on a packed exe is just after its stub hands over, and again by Finder::RescanStringRefs.
static std::mutex StringReferencesMutex;
static std::optional<std::vector<FStringReference>> StringReferenceTable;

// Every .pdata entry by function, sorted. Finders decode thousands of functions one by one, and 14.20's .pdata has
// half a million entries: read anew for each function, that took about 5 ms each. A packed exe's is only kept from
// Finder::RescanStringRefs on: 14.20's and 14.30's stubs leave .pdata and the unwind data alone, the older ones weren't
// checked, and a table made while a stub still decrypts would stay wrong.
static std::mutex FunctionChunksMutex;
static std::vector<FFunctionChunk> FunctionChunkTable;
static bool bCodeRescanned = false;

static void ForgetFunctionChunks()
{
    const std::lock_guard<std::mutex> Lock(FunctionChunksMutex);
    FunctionChunkTable.clear();
    bCodeRescanned = true;
}

template <typename TChar>
static std::vector<uintptr_t> FindStringReferences(const TChar* Text)
{
    std::vector<uintptr_t> Result;
    const uintptr_t Base = Memcury::PE::GetModuleBase();
    const std::lock_guard<std::mutex> Lock(StringReferencesMutex);
    if (!StringReferenceTable)
    {
        StringReferenceTable = ScanStringReferences();
        if (Finder::HasColdPieces())
        {
            // After the leas, so a string's first reference stays its first lea.
            const std::vector<FStringReference> Copies = ScanStringCopies();
            StringReferenceTable->insert(StringReferenceTable->end(), Copies.begin(), Copies.end());
        }
    }
    for (const FStringReference& Reference : *StringReferenceTable)
    {
        const TChar* Candidate = reinterpret_cast<const TChar*>(Base + Reference.Target);
        if (Candidate[0] != Text[0])
        {
            continue;
        }

        bool bMatch = false;
        if constexpr (sizeof(TChar) == sizeof(wchar_t))
        {
            bMatch = wcscmp(Candidate, Text) == 0;
        }
        else
        {
            bMatch = strcmp(Candidate, Text) == 0;
        }

        if (bMatch)
        {
            Result.push_back(Base + Reference.Site);
        }
    }
    return Result;
}

uintptr_t Finder::OutlinedLogf()
{
    // The call after UGameEngine::Tick's log, whose body is a function of its own on 16.00 (0x5C770C0). Asked again while
    // it isn't found: the first finders may run before the packer's stub has decrypted it.
    static std::atomic<uintptr_t> Logf = 0;
    if (!Logf)
    {
        const std::vector<uintptr_t> Refs = FindStringReferences(L"Issuing initial cause event passed from URL: %s");
        Logf = Refs.size() == 1 ? NextCall(Refs.front(), 0x20) : 0;
    }
    return Logf;
}

// 16.00 (CL-15685441, profile-guided code) puts each UE_LOG's body in a function of its own: it only passes the format
// and its arguments to FMsg::Logf (0xF00DFC), and the function that logs calls it, mostly from a cold piece far from the
// rest (StaticFindObject 0xBEB720 calls 0x4FE8F94 from 0x2CFAC88). Every finder that starts from a log's text wants the
// function that logs, so a reference in such a body is given as the calls to it. About 7,000 bodies; the logs whose
// body stays in place are left as they are.
static std::vector<uintptr_t> OutlinedLogCalls(uintptr_t Ref)
{
    constexpr size_t MaxBody = 0x200;
    constexpr size_t MaxCalls = 16;
    const uintptr_t Logf = Finder::OutlinedLogf();
    const uintptr_t Body = Logf ? Finder::FunctionStart(Ref) : 0;
    if (!Body || Ref - Body >= MaxBody)
    {
        return {};
    }
    // Straight on from the start to the return or the jump to what a fatal log does next, with one call to Logf.
    bool bLogs = false;
    for (uintptr_t At = Body; ;)
    {
        hde64s Instruction{};
        const uint32_t Length = At - Body < MaxBody ? hde64_disasm(reinterpret_cast<const void*>(At), &Instruction) : 0;
        const uint8_t Opcode = static_cast<uint8_t>(Instruction.opcode);
        if (!Length || (Instruction.flags & F_ERROR) || (Opcode >= 0x70 && Opcode <= 0x7F) || (Opcode == 0x0F && Instruction.opcode2 >= 0x80 && Instruction.opcode2 <= 0x8F))
        {
            return {};
        }
        if (Opcode == 0xE8 && At > Ref && Finder::RelativeTarget(At, 1, 5) == Logf)
        {
            bLogs = true;
        }
        else if (Opcode == 0xE8 && !bLogs)
        {
            return {};
        }
        if (Opcode == 0xC3 || Opcode == 0xCC || Opcode == 0xE9 || Opcode == 0xEB)
        {
            break;
        }
        At += Length;
    }
    std::vector<uintptr_t> Calls = bLogs ? Finder::CallsTo(Body, true) : std::vector<uintptr_t>{};
    return Calls.size() <= MaxCalls ? Calls : std::vector<uintptr_t>{};
}

// The calls StringRefs gave for outlined logs, each with the end of what follows it in its cold piece and where that jumps.
namespace
{
    struct FLogCall
    {
        uintptr_t End;
        uintptr_t Resume;
    };
}
static std::mutex LogCallsMutex;
static std::map<uintptr_t, FLogCall> LogCalls;

static void RememberLogCall(uintptr_t Call)
{
    constexpr size_t MaxFollowing = 0x40;
    for (uintptr_t At = Call; At < Call + MaxFollowing;)
    {
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(At), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR) || Instruction.opcode == 0xC3 || Instruction.opcode == 0xCC || Instruction.opcode == 0xEB)
        {
            return;
        }
        if (Instruction.opcode == 0xE9)
        {
            const uintptr_t Resume = Finder::RelativeTarget(At, 1, 5);
            if (Resume >= Finder::TextBegin() && Resume < Finder::TextEnd())
            {
                const std::lock_guard<std::mutex> Lock(LogCallsMutex);
                LogCalls[Call] = { At, Resume };
            }
            return;
        }
        At += Length;
    }
}

template <typename TChar>
static std::vector<uintptr_t> StringRefsOrLogCalls(const TChar* Text)
{
    std::vector<uintptr_t> Refs = FindStringReferences(Text);
    if (!Finder::HasColdPieces())
    {
        return Refs;
    }
    std::vector<uintptr_t> Result;
    for (const uintptr_t Ref : Refs)
    {
        const std::vector<uintptr_t> Calls = OutlinedLogCalls(Ref);
        for (const uintptr_t Call : Calls)
        {
            RememberLogCall(Call);
        }
        Result.insert(Result.end(), Calls.begin(), Calls.end());
        if (Calls.empty())
        {
            Result.push_back(Ref);
        }
    }
    return Result;
}

const std::vector<std::pair<uintptr_t, uintptr_t>>& Finder::ExecutableSections()
{
    static const std::vector<std::pair<uintptr_t, uintptr_t>> Sections = []
    {
        Memcury::PE::Section Text = TextSection();
        std::vector<std::pair<uintptr_t, uintptr_t>> Found = { { Text.GetSectionStart().Get(), Text.GetSectionEnd().Get() } };
        const uintptr_t Base = Memcury::PE::GetModuleBase();
        const IMAGE_NT_HEADERS* Headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(Base + reinterpret_cast<const IMAGE_DOS_HEADER*>(Base)->e_lfanew);
        const IMAGE_SECTION_HEADER* Section = IMAGE_FIRST_SECTION(Headers);
        for (WORD Index = 0; Index < Headers->FileHeader.NumberOfSections; ++Index, ++Section)
        {
            const uintptr_t Begin = Base + Section->VirtualAddress;
            if ((Section->Characteristics & IMAGE_SCN_MEM_EXECUTE) && Begin != Found.front().first)
            {
                Found.push_back({ Begin, Begin + Section->Misc.VirtualSize });
            }
        }
        return Found;
    }();
    return Sections;
}

bool Finder::HasMovedCode()
{
    // 1.1 to 1.9 have one executable section. 1.9.1's exe has a second one (also named .text) that holds the bodies of
    // about 1,300 functions moved out of the first: their starts there jump to bodies split into pieces joined by jumps,
    // with no .pdata, whose calls, branches and returns are rewritten (Core-Docs/Build-1.9.1-Audit.md).
    return ExecutableSections().size() > 1;
}

static bool IsExecutable(uintptr_t Address)
{
    for (const auto& [Begin, End] : Finder::ExecutableSections())
    {
        if (Address >= Begin && Address + 16 <= End)
        {
            return true;
        }
    }
    return false;
}

// push r64; lea r64, [rip+X]; xchg r64, [rsp]; ret: a moved function's jump to X.
static uintptr_t PushReturnTarget(const uint8_t* Code)
{
    size_t At = 0;
    const bool bHighPush = Code[At] == 0x41;
    At += bHighPush ? 1 : 0;
    if (Code[At] < 0x50 || Code[At] > 0x57)
    {
        return 0;
    }
    const uint8_t Register = static_cast<uint8_t>((Code[At] - 0x50) | (bHighPush ? 8 : 0));
    ++At;
    const uint8_t Rex = static_cast<uint8_t>(0x48 | (Register >= 8 ? 0x04 : 0x00));
    const uint8_t ModRm = static_cast<uint8_t>(0x05 | ((Register & 7) << 3));
    if (Code[At] != Rex || Code[At + 1] != 0x8D || Code[At + 2] != ModRm)
    {
        return 0;
    }
    const uintptr_t Target = reinterpret_cast<uintptr_t>(Code + At) + 7 + *reinterpret_cast<const int32_t*>(Code + At + 3);
    At += 7;
    if (Code[At] != Rex || Code[At + 1] != 0x87 || Code[At + 2] != static_cast<uint8_t>(0x04 | ((Register & 7) << 3)) || Code[At + 3] != 0x24 || Code[At + 4] != 0xC3)
    {
        return 0;
    }
    return Target;
}

// ret, ret 0, or moved code's lea rsp, [rsp+8]; jmp qword ptr [rsp-8].
static bool IsReturn(const uint8_t* Code)
{
    static constexpr uint8_t Moved[] = { 0x48, 0x8D, 0x64, 0x24, 0x08, 0xFF, 0x64, 0x24, 0xF8 };
    return Code[0] == 0xC3 || (Code[0] == 0xC2 && Code[1] == 0x00 && Code[2] == 0x00) || std::equal(std::begin(Moved), std::end(Moved), Code);
}

uintptr_t Finder::Unthunk(uintptr_t Address)
{
    for (int32_t Hop = 0; HasMovedCode() && Hop < 32 && IsExecutable(Address); ++Hop)
    {
        const uint8_t* Code = reinterpret_cast<const uint8_t*>(Address);
        uintptr_t Next = 0;
        if (Code[0] == 0xE9)
        {
            Next = Address + 5 + *reinterpret_cast<const int32_t*>(Code + 1);
        }
        else if (Code[0] == 0xEB)
        {
            Next = Address + 2 + static_cast<int8_t>(Code[1]);
        }
        else
        {
            Next = PushReturnTarget(Code);
        }
        if (!Next || !IsExecutable(Next))
        {
            break;
        }
        Address = Next;
    }
    return Address;
}

uintptr_t Finder::ParameterlessExecTarget(uintptr_t Exec)
{
    // 16.00 (CL-15685441 0x4C1856C): xor eax, eax; cmp [rdx+20h], rax; setne al; add [rdx+20h], rax; jmp rel32
    if (Exec && BodyIs(Exec, { 0x33, 0xC0, 0x48, 0x39, 0x42, 0x20, 0x0F, 0x95, 0xC0, 0x48, 0x01, 0x42, 0x20, 0xE9 }))
    {
        return Unthunk(Exec + 18 + *reinterpret_cast<const int32_t*>(Exec + 14));
    }
    // mov rax, [rdx+20h]; xor r8d, r8d; test rax, rax; setnz r8b; add r8, rax; mov [rdx+20h], r8; jmp rel32
    if (!Exec || !BodyIs(Exec, { 0x48, 0x8B, 0x42, 0x20, 0x45, 0x33, 0xC0, 0x48, 0x85, 0xC0, 0x41, 0x0F, 0x95, 0xC0, 0x4C, 0x03, 0xC0, 0x4C, 0x89, 0x42, 0x20, 0xE9 }))
    {
        return 0;
    }
    const uintptr_t Jump = Exec + 21;
    return Unthunk(Jump + 5 + *reinterpret_cast<const int32_t*>(Jump + 1));
}

bool Finder::BodyIs(uintptr_t Function, std::initializer_list<uint8_t> Bytes)
{
    const bool bInText = Function >= TextBegin() && Function + Bytes.size() <= TextEnd();
    if (!Function || !Bytes.size() || (!bInText && !IsReadable(reinterpret_cast<const void*>(Function), Bytes.size())))
    {
        return false;
    }
    if (std::equal(Bytes.begin(), Bytes.end(), reinterpret_cast<const uint8_t*>(Function)))
    {
        return true;
    }
    if (!HasMovedCode())
    {
        return false;
    }

    // Moved code rewrites a stub's return and puts its body behind jumps: compare what comes before the return.
    size_t Length = Bytes.size();
    if (Bytes.end()[-1] == 0xC3)
    {
        Length -= 1;
    }
    else if (Length >= 3 && Bytes.end()[-3] == 0xC2 && Bytes.end()[-2] == 0x00 && Bytes.end()[-1] == 0x00)
    {
        Length -= 3;
    }
    else
    {
        return false;
    }
    const uintptr_t Body = Unthunk(Function);
    if (!IsExecutable(Body) || !std::equal(Bytes.begin(), Bytes.begin() + Length, reinterpret_cast<const uint8_t*>(Body)))
    {
        return false;
    }
    const uintptr_t Return = Unthunk(Body + Length);
    return IsExecutable(Return) && IsReturn(reinterpret_cast<const uint8_t*>(Return));
}

bool Finder::IsCallThenReturnZeroStub(uintptr_t Function)
{
    // sub rsp, 28h; call rel32; xor eax, eax; add rsp, 28h; ret
    const uintptr_t Body = Unthunk(Function);
    static constexpr uint8_t Prologue[] = { 0x48, 0x83, 0xEC, 0x28, 0xE8 };
    if (!IsExecutable(Body) || !IsExecutable(Body + sizeof(Prologue) + 4) || !std::equal(std::begin(Prologue), std::end(Prologue), reinterpret_cast<const uint8_t*>(Body)))
    {
        return false;
    }
    static constexpr uint8_t Epilogue[] = { 0x33, 0xC0, 0x48, 0x83, 0xC4, 0x28 };
    const uintptr_t AfterCall = Unthunk(Body + sizeof(Prologue) + 4);
    if (!IsExecutable(AfterCall) || !IsExecutable(AfterCall + sizeof(Epilogue)) || !std::equal(std::begin(Epilogue), std::end(Epilogue), reinterpret_cast<const uint8_t*>(AfterCall)))
    {
        return false;
    }
    const uintptr_t Return = Unthunk(AfterCall + sizeof(Epilogue));
    return IsExecutable(Return) && IsReturn(reinterpret_cast<const uint8_t*>(Return));
}

uintptr_t Finder::TraceFind(uintptr_t From, size_t MaxInstructions, const std::function<bool(uintptr_t Instruction)>& Match)
{
    uintptr_t Address = From;
    for (size_t Count = 0; Address && Count < MaxInstructions && IsExecutable(Address); ++Count)
    {
        const uint8_t* Code = reinterpret_cast<const uint8_t*>(Address);
        if (Code[0] == 0xE9 || Code[0] == 0xEB || PushReturnTarget(Code))
        {
            const uintptr_t Next = Unthunk(Address);
            if (Next == Address)
            {
                return 0;
            }
            Address = Next;
            continue;
        }
        if (Match(Address))
        {
            return Address;
        }
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(Code, &Instruction);
        if (!Length || (Instruction.flags & F_ERROR) || Code[0] == 0xC3 || Code[0] == 0xC2 || Code[0] == 0xCC || (Code[0] == 0xFF && (Instruction.modrm_reg == 4 || Instruction.modrm_reg == 5)))
        {
            return 0;
        }
        Address += Length;
    }
    return 0;
}

int32_t Finder::RunsInto(uintptr_t From, uintptr_t Goal, size_t MaxInstructions, bool bWholeImage)
{
    const uintptr_t Base = ImageBase();
    const uintptr_t ImageEnd = Base + reinterpret_cast<const IMAGE_NT_HEADERS*>(Base + reinterpret_cast<const IMAGE_DOS_HEADER*>(Base)->e_lfanew)->OptionalHeader.SizeOfImage;
    const auto IsCode = [bWholeImage, Base, ImageEnd](uintptr_t Address) { return IsExecutable(Address) || (bWholeImage && Address >= Base && Address + 16 <= ImageEnd); };
    // Every way on from each instruction: both sides of a branch, and the code addresses moved code loads (mov r64,
    // imm64 or lea r64, [rip+X]) to branch or jump through the stack. Calls return to the next instruction.
    std::unordered_map<uintptr_t, int32_t> Steps = { { From, 0 } };
    std::vector<uintptr_t> Queue = { From };
    for (size_t Next = 0; Next < Queue.size() && Next < MaxInstructions; ++Next)
    {
        const uintptr_t Address = Queue[Next];
        const int32_t Step = Steps[Address];
        if (Address == Goal)
        {
            return Step;
        }
        const uint8_t* Code = reinterpret_cast<const uint8_t*>(Address);
        hde64s Instruction{};
        const uint32_t Length = IsCode(Address) ? hde64_disasm(Code, &Instruction) : 0;
        if (!Length || (Instruction.flags & F_ERROR))
        {
            continue;
        }

        const uintptr_t After = Address + Length;
        const uint8_t Opcode = static_cast<uint8_t>(Instruction.opcode);
        const bool bShortBranch = Opcode == 0xEB || (Opcode >= 0x70 && Opcode <= 0x7F);
        const bool bNearBranch = Opcode == 0xE9 || (Opcode == 0x0F && Instruction.opcode2 >= 0x80 && Instruction.opcode2 <= 0x8F);
        const bool bEnd = Opcode == 0xC3 || Opcode == 0xC2 || Opcode == 0xCC || (Opcode == 0xFF && (Instruction.modrm_reg == 4 || Instruction.modrm_reg == 5));
        uintptr_t Ways[2] = { bEnd || Opcode == 0xE9 || Opcode == 0xEB ? 0 : After, 0 };
        if (bShortBranch)
        {
            Ways[1] = After + static_cast<int8_t>(Instruction.imm.imm8);
        }
        else if (bNearBranch)
        {
            Ways[1] = After + static_cast<int32_t>(Instruction.imm.imm32);
        }
        else if (Instruction.rex_w && Opcode >= 0xB8 && Opcode <= 0xBF)
        {
            Ways[1] = static_cast<uintptr_t>(Instruction.imm.imm64);
        }
        else if (Instruction.rex_w && Opcode == 0x8D && Instruction.modrm_mod == 0 && Instruction.modrm_rm == 5)
        {
            // Outside the executable sections it is data's address, not code's.
            const uintptr_t Loaded = After + static_cast<int32_t>(Instruction.disp.disp32);
            Ways[1] = IsExecutable(Loaded) ? Loaded : 0;
        }
        for (const uintptr_t Way : Ways)
        {
            if (Way && IsCode(Way) && Steps.emplace(Way, Step + 1).second)
            {
                Queue.push_back(Way);
            }
        }
    }
    return -1;
}

uintptr_t Finder::MostReferencedFunction()
{
    // The shared empty function is what most vtable slots hold: on 1.9.1 76,716 .rdata pointers (the next, a
    // return-zero stub, 26,127). Its body there is a jump into the second section's guard code.
    static const uintptr_t Most = []
    {
        Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
        const auto* Begin = reinterpret_cast<const uintptr_t*>(ReadOnly.GetSectionStart().Get());
        const auto* End = reinterpret_cast<const uintptr_t*>(ReadOnly.GetSectionEnd().Get() & ~static_cast<uintptr_t>(7));
        std::unordered_map<uintptr_t, uint32_t> Counts;
        Counts.reserve(1 << 18);
        for (const uintptr_t* Slot = Begin; Slot < End; ++Slot)
        {
            if (*Slot >= TextBegin() && *Slot < TextEnd())
            {
                ++Counts[*Slot];
            }
        }
        // 15.20 (CL-15070882) holds more return-false stubs (0x9DBB60, 233,427) than empty functions (0x9DBAF0,
        // 228,916), so functions that only return false, true or 0 are passed over.
        while (!Counts.empty())
        {
            const auto Best = std::max_element(Counts.begin(), Counts.end(), [](const auto& Left, const auto& Right) { return Left.second < Right.second; });
            const uintptr_t Function = Best->first;
            if (!BodyIs(Function, { 0x32, 0xC0, 0xC3 }) && !BodyIs(Function, { 0xB0, 0x01, 0xC3 }) && !BodyIs(Function, { 0x33, 0xC0, 0xC3 }))
            {
                return Function;
            }
            Counts.erase(Best);
        }
        return uintptr_t(0);
    }();
    return Most;
}

uintptr_t Finder::ImageBase()
{
    return Memcury::PE::GetModuleBase();
}

uintptr_t Finder::TextBegin()
{
    static const uintptr_t Begin = TextSection().GetSectionStart().Get();
    return Begin;
}

uintptr_t Finder::TextEnd()
{
    static const uintptr_t End = TextSection().GetSectionEnd().Get();
    return End;
}

std::vector<uintptr_t> Finder::StringRefs(const wchar_t* Text)
{
    return StringRefsOrLogCalls(Text);
}

std::vector<uintptr_t> Finder::StringRefs(const char* Text)
{
    return StringRefsOrLogCalls(Text);
}

void Finder::RescanStringRefs()
{
    // Measured on 5.40 (CL-4352937, #385): as the entry wrapper's handover bytes appear, a few hundred of the code's
    // 249,589 references to .rdata (219 to 292 over our runs) are still ciphertext in the second .text, UFortGameInstance::
    // Init's lea of "TeamChatroom" (0x5CD0E6A) among them, and the stub's worker threads finish them within about a tenth
    // of a second. They don't change after that, so whether a read at the handover has them comes down to which thread
    // wins: the reporter's server read without them and found no Init. Read again later, the table has them all.
    ForgetFunctionChunks();
    std::vector<FStringReference> Scanned = ScanStringReferences();
    if (HasColdPieces())
    {
        const std::vector<FStringReference> Copies = ScanStringCopies();
        Scanned.insert(Scanned.end(), Copies.begin(), Copies.end());
    }
    const std::lock_guard<std::mutex> Lock(StringReferencesMutex);
    const size_t Before = StringReferenceTable ? StringReferenceTable->size() : 0;
    StringReferenceTable = std::move(Scanned);
    if (Before && StringReferenceTable->size() != Before)
    {
        Log::Info(L"Finder: string references read again now the packer's stub has finished: {} found, {} at its handover", StringReferenceTable->size(), Before);
    }
}

void Finder::WaitForDecryptedCode(void (*WhileDecrypting)())
{
    // 16.00 (CL-15685441) hands over with a third of its code still ciphertext: 317,073 of the references to .rdata could
    // be read then, 409,022 after 4 s, and Core stopped without GMalloc or UGameEngine::Tick. 15.50's last 5,000 of
    // 526,713 don't matter to the first finders. The count rises with every read until the stub's threads are through.
    constexpr ULONGLONG MaxWaitMs = 60000;
    constexpr int32_t SettledReads = 3;
    const ULONGLONG Started = GetTickCount64();
    const size_t AtHandover = ScanStringReferences().size();
    size_t Found = AtHandover;
    int32_t Unchanged = 0;
    while (Unchanged < SettledReads && GetTickCount64() - Started < MaxWaitMs)
    {
        if (WhileDecrypting)
        {
            WhileDecrypting();
        }
        Sleep(100);
        const size_t Now = ScanStringReferences().size();
        Unchanged = Now == Found ? Unchanged + 1 : 0;
        Found = Now;
    }
    Log::Info(L"Finder: the packer's stub finished decrypting the code {}ms after its handover: {} string references, {} at the handover", GetTickCount64() - Started, Found, AtHandover);
}

std::vector<uintptr_t> Finder::AddressRefs(uintptr_t Target)
{
    std::vector<uintptr_t> Result;
    if (!Target)
    {
        return Result;
    }

    for (const auto& [Begin, End] : ExecutableSections())
    {
        // lea r64, [rip+X]: 48 or 4C, 8D, then the modrm byte.
        ForEachCodeMatch(Begin, End, 7, { 1, 0xFF, 0x8D }, { 2, 0xC7, 0x05 }, [&Result, Target](uintptr_t Site)
        {
            if ((*reinterpret_cast<const uint8_t*>(Site) & 0xFB) == 0x48 && Finder::RelativeTarget(Site, 3, 7) == Target)
            {
                Result.push_back(Site);
            }
            return true;
        });
    }
    return Result;
}

uintptr_t Finder::FindReadOnly(const void* Bytes, size_t Size)
{
    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uint8_t* const Begin = reinterpret_cast<const uint8_t*>(ReadOnly.GetSectionStart().Get());
    const uint8_t* const End = reinterpret_cast<const uint8_t*>(ReadOnly.GetSectionEnd().Get());
    const uint8_t* const Found = Size && End - Begin >= static_cast<ptrdiff_t>(Size) ? std::search(Begin, End, static_cast<const uint8_t*>(Bytes), static_cast<const uint8_t*>(Bytes) + Size) : End;
    return Found != End ? reinterpret_cast<uintptr_t>(Found) : 0;
}

uintptr_t Finder::FindReadOnlyAfter(const void* Bytes, size_t Size, uintptr_t After)
{
    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uint8_t* const SectionBegin = reinterpret_cast<const uint8_t*>(ReadOnly.GetSectionStart().Get());
    const uint8_t* const End = reinterpret_cast<const uint8_t*>(ReadOnly.GetSectionEnd().Get());
    const uint8_t* const Begin = (std::max)(SectionBegin, reinterpret_cast<const uint8_t*>(After + 1));
    const uint8_t* const Found = Size && Begin < End && End - Begin >= static_cast<ptrdiff_t>(Size) ? std::search(Begin, End, static_cast<const uint8_t*>(Bytes), static_cast<const uint8_t*>(Bytes) + Size) : End;
    return Found != End ? reinterpret_cast<uintptr_t>(Found) : 0;
}

uintptr_t Finder::FunctionStart(uintptr_t Address)
{
    if (!Address)
    {
        return 0;
    }
    return Memcury::Scanner(Memcury::PE::Address(Address)).FindFunctionStart().Get();
}

uintptr_t Finder::FunctionEnd(uintptr_t Start)
{
    if (!Start)
    {
        return 0;
    }
    return Memcury::Scanner(Memcury::PE::Address(Start)).FindFunctionEnd().Get();
}

// Whether forward-decoding from Begin lands exactly on Site: Site is a real instruction boundary of the block at Begin.
static bool DecodeReaches(uintptr_t Begin, uintptr_t Site)
{
    for (uintptr_t Address = Begin; Address <= Site;)
    {
        if (Address == Site)
        {
            return true;
        }
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR))
        {
            return false;
        }
        Address += Length;
    }
    return false;
}

// The start of the moved-code block holding Site: the instruction just after the nearest preceding unconditional
// terminator (jmp rel8/rel32, ret, ret imm16) whose block decodes forward onto Site. Moved blocks are chained by such
// terminators, so the entry the owning body jumps to is this address. 0 when none is found within the window.
static uintptr_t MovedBlockStart(uintptr_t Site)
{
    constexpr size_t MaxBack = 64;
    for (size_t Back = 1; Back <= MaxBack; ++Back)
    {
        const uintptr_t Terminator = Site - Back;
        if (!IsExecutable(Terminator))
        {
            break;
        }
        const uint8_t* const Bytes = reinterpret_cast<const uint8_t*>(Terminator);
        uintptr_t Block = 0;
        switch (Bytes[0])
        {
        case 0xE9: Block = Terminator + 5; break; // jmp rel32
        case 0xEB: Block = Terminator + 2; break; // jmp rel8
        case 0xC3: Block = Terminator + 1; break; // ret
        case 0xC2: Block = Terminator + 3; break; // ret imm16
        default: continue;
        }
        if (Block <= Site && DecodeReaches(Block, Site))
        {
            return Block;
        }
    }
    return 0;
}

static void ResolveOwningFunctions(uintptr_t Address, int32_t Depth, std::vector<uintptr_t>& Out)
{
    if (!Address || Depth > 8)
    {
        return;
    }
    if (const uintptr_t Start = Finder::FunctionStart(Address))
    {
        if (std::find(Out.begin(), Out.end(), Start) == Out.end())
        {
            Out.push_back(Start);
        }
        return;
    }
    // Address has no .pdata of its own: it's in a relocated block. Follow the rel32 jmp that enters the block back to
    // the owning body (which lives in the first .text, where CallsTo scans).
    const uintptr_t Block = MovedBlockStart(Address);
    if (!Block)
    {
        return;
    }
    for (const uintptr_t Enter : Finder::CallsTo(Block, true))
    {
        ResolveOwningFunctions(Enter, Depth + 1, Out);
    }
}

std::vector<uintptr_t> Finder::OwningFunctions(uintptr_t Address)
{
    std::vector<uintptr_t> Result;
    ResolveOwningFunctions(Address, 0, Result);
    return Result;
}

std::vector<uintptr_t> Finder::ParkedPieceOwners(uintptr_t Address)
{
    std::vector<uintptr_t> Owners;
    const uintptr_t Start = FunctionStart(Address);
    const uintptr_t Block = Start && HasMovedCode() ? MovedBlockStart(Address) : 0;
    if (!Block)
    {
        return Owners;
    }
    for (const uintptr_t Enter : CallsTo(Block, true))
    {
        for (const uintptr_t Owner : OwningFunctions(Enter))
        {
            if (Owner == Start)
            {
                // The block is entered from the function whose .pdata covers it: an ordinary piece of that function.
                return {};
            }
            if (std::find(Owners.begin(), Owners.end(), Owner) == Owners.end())
            {
                Owners.push_back(Owner);
            }
        }
    }
    return Owners;
}

// Calls Visit with the start of each function a .pdata entry belongs to, its own first, until it returns false.
template <typename VisitorType>
static void ForEachFunctionOfEntry(uintptr_t Base, const IMAGE_RUNTIME_FUNCTION_ENTRY* Entry, size_t ImageSize, VisitorType&& Visit)
{
    // UNWIND_INFO: version and flags, prologue size, code count, frame register, then the codes (padded to an even
    // count), then the chained RUNTIME_FUNCTION when the flags have UNW_FLAG_CHAININFO (4).
    for (int32_t Depth = 0; Depth < 8 && Visit(static_cast<uint32_t>(Entry->BeginAddress)); ++Depth)
    {
        const size_t UnwindRva = Entry->UnwindData & ~1u;
        if (UnwindRva + 4 > ImageSize)
        {
            return;
        }
        const auto* Unwind = reinterpret_cast<const uint8_t*>(Base + UnwindRva);
        const size_t Codes = (static_cast<size_t>(Unwind[2]) + 1) & ~static_cast<size_t>(1);
        if (!((Unwind[0] >> 3) & 0x4) || UnwindRva + 4 + Codes * 2 + sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY) > ImageSize)
        {
            return;
        }
        Entry = reinterpret_cast<const IMAGE_RUNTIME_FUNCTION_ENTRY*>(Unwind + 4 + Codes * 2);
    }
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::FunctionChunks(uintptr_t Start)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> Chunks;
    const uintptr_t Base = ImageBase();
    if (!Start || Start < Base)
    {
        return Chunks;
    }
    const auto* Dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
    const auto* Nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(Base + Dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& Directory = Nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    const auto* Entries = reinterpret_cast<const IMAGE_RUNTIME_FUNCTION_ENTRY*>(Base + Directory.VirtualAddress);
    const size_t Count = Directory.Size / sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY);
    const size_t ImageSize = Nt->OptionalHeader.SizeOfImage;
    const uint32_t StartRva = static_cast<uint32_t>(Start - Base);
    if (!Directory.VirtualAddress)
    {
        return Chunks;
    }
    const auto AddChunk = [&Chunks, Base, Entries](size_t Index)
    {
        Chunks.emplace_back(Base + Entries[Index].BeginAddress, Base + Entries[Index].EndAddress);
    };

    static const bool bPacked = Packed::IsPacked();
    const std::lock_guard<std::mutex> Lock(FunctionChunksMutex);
    if (bPacked && !bCodeRescanned)
    {
        for (size_t Index = 0; Index < Count; ++Index)
        {
            ForEachFunctionOfEntry(Base, &Entries[Index], ImageSize, [&AddChunk, StartRva, Index](uint32_t Function)
            {
                if (Function == StartRva)
                {
                    AddChunk(Index);
                }
                return Function != StartRva;
            });
        }
    }
    else
    {
        if (FunctionChunkTable.empty())
        {
            FunctionChunkTable.reserve(Count + Count / 4);
            for (size_t Index = 0; Index < Count; ++Index)
            {
                ForEachFunctionOfEntry(Base, &Entries[Index], ImageSize, [Index](uint32_t Function)
                {
                    FunctionChunkTable.push_back({ Function, static_cast<uint32_t>(Index) });
                    return true;
                });
            }
            std::sort(FunctionChunkTable.begin(), FunctionChunkTable.end());
            FunctionChunkTable.erase(std::unique(FunctionChunkTable.begin(), FunctionChunkTable.end()), FunctionChunkTable.end());
        }
        for (auto Chunk = std::lower_bound(FunctionChunkTable.begin(), FunctionChunkTable.end(), FFunctionChunk{ StartRva, 0 }); Chunk != FunctionChunkTable.end() && Chunk->Function == StartRva; ++Chunk)
        {
            AddChunk(Chunk->Entry);
        }
    }
    std::sort(Chunks.begin(), Chunks.end());
    return Chunks;
}

uintptr_t Finder::RelativeTarget(uintptr_t Instruction, uint32_t OperandOffset, uint32_t InstructionLength)
{
    return Instruction + InstructionLength + *reinterpret_cast<const int32_t*>(Instruction + OperandOffset);
}

// `lea r64, [base+disp32]` off a register that isn't rsp or rbp (a member of an object, not a local): the destination
// register (0-15), or -1.
static int32_t MemberLeaDestination(const hde64s& Instruction)
{
    const bool bLea = Instruction.opcode == 0x8D && Instruction.rex_w && Instruction.modrm_mod == 2 && Instruction.modrm_rm != 4;
    const int32_t Base = Instruction.modrm_rm | (Instruction.rex_b << 3);
    return bLea && Base != 4 && Base != 5 ? Instruction.modrm_reg | (Instruction.rex_r << 3) : -1;
}

// MemberLeaDestination's base-only SIB form: lea r64, [base+disp32] with no index (SIB index 100 without REX.X), the
// way a base of r12 is encoded. Off rsp (the stack) is left out.
static int32_t MemberSibLeaDestination(const hde64s& Instruction)
{
    const bool bLea = Instruction.opcode == 0x8D && Instruction.rex_w && Instruction.modrm_mod == 2 && Instruction.modrm_rm == 4
        && (Instruction.flags & F_SIB) && Instruction.sib_index == 4 && !Instruction.rex_x;
    const int32_t Base = Instruction.sib_base | (Instruction.rex_b << 3);
    return bLea && Base != 4 && Base != 5 ? Instruction.modrm_reg | (Instruction.rex_r << 3) : -1;
}

// Calls Visit(Address, Instruction) for each instruction of the function's pieces, in order, until one doesn't
// decode.
template <typename VisitorType>
static void ForEachInstruction(uintptr_t Function, VisitorType&& Visit)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> Pieces = Finder::FunctionChunks(Function);
    if (Pieces.empty() && Function)
    {
        Pieces.emplace_back(Function, Finder::FunctionEnd(Function));
    }
    for (const auto& [Begin, End] : Pieces)
    {
        for (uintptr_t Address = Begin; Address < End;)
        {
            hde64s Instruction{};
            const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
            if (!Length || (Instruction.flags & F_ERROR))
            {
                break;
            }
            Visit(Address, Instruction);
            Address += Length;
        }
    }
}

std::vector<std::pair<ptrdiff_t, uintptr_t>> Finder::MemberThisCalls(uintptr_t Function, bool bSibBase)
{
    std::vector<std::pair<ptrdiff_t, uintptr_t>> Calls;
    int32_t LeaDestination = -1;
    ptrdiff_t LeaDisplacement = 0;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        if (Instruction.opcode == 0xE8 && LeaDestination == 1)
        {
            Calls.emplace_back(LeaDisplacement, RelativeTarget(Address, 1, 5));
        }
        LeaDestination = MemberLeaDestination(Instruction);
        LeaDestination = LeaDestination < 0 && bSibBase ? MemberSibLeaDestination(Instruction) : LeaDestination;
        LeaDisplacement = static_cast<int32_t>(Instruction.disp.disp32);
    });
    return Calls;
}

std::vector<std::pair<ptrdiff_t, uintptr_t>> Finder::MemberThisCallsThroughRegister(uintptr_t Function)
{
    constexpr int32_t MaxInstructionsBeforeCall = 3;
    const auto IsCalleeSaved = [](int32_t Register)
    {
        return Register == 3 || Register == 6 || Register == 7 || Register >= 12;
    };
    std::vector<std::pair<ptrdiff_t, uintptr_t>> Calls;
    // The member each callee-saved register holds, -1 when none.
    ptrdiff_t Held[16];
    std::fill(std::begin(Held), std::end(Held), static_cast<ptrdiff_t>(-1));
    ptrdiff_t ThisDisplacement = -1;
    int32_t SinceThis = 0;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        const int32_t Reg = Instruction.modrm_reg | (Instruction.rex_r << 3);
        const int32_t Rm = Instruction.modrm_rm | (Instruction.rex_b << 3);
        const bool bModRm = (Instruction.flags & F_MODRM) != 0;
        if (Instruction.opcode == 0xE8 && !Instruction.opcode2)
        {
            if (ThisDisplacement >= 0)
            {
                Calls.emplace_back(ThisDisplacement, RelativeTarget(Address, 1, 5));
            }
            ThisDisplacement = -1;
            return;
        }
        // The register an instruction writes: reg-field destinations (mov, lea, movsxd, the ALU r64 forms) and
        // register-direct rm destinations (mov, the ALU and immediate forms, inc/dec, shifts).
        int32_t Written = -1;
        if (bModRm && !Instruction.opcode2)
        {
            switch (Instruction.opcode)
            {
            case 0x8B: case 0x8D: case 0x63: case 0x03: case 0x0B: case 0x13: case 0x1B: case 0x23: case 0x2B: case 0x33:
                Written = Reg;
                break;
            case 0x89: case 0x01: case 0x09: case 0x11: case 0x19: case 0x21: case 0x29: case 0x31: case 0x81: case 0x83:
            case 0xC7: case 0xFF: case 0xC1: case 0xD1: case 0xD3: case 0xF7:
                Written = Instruction.modrm_mod == 3 ? Rm : -1;
                break;
            default:
                break;
            }
        }
        else if (bModRm && (Instruction.modrm_mod == 3 || Instruction.opcode2 == 0xB6 || Instruction.opcode2 == 0xB7 || Instruction.opcode2 == 0xBE
            || Instruction.opcode2 == 0xBF || Instruction.opcode2 == 0xAF || (Instruction.opcode2 & 0xF0) == 0x40))
        {
            Written = Reg;
        }
        else if (!bModRm && Instruction.opcode >= 0x58 && Instruction.opcode <= 0x5F)
        {
            Written = (Instruction.opcode - 0x58) | (Instruction.rex_b << 3);
        }
        else if (!bModRm && Instruction.opcode >= 0xB8 && Instruction.opcode <= 0xBF)
        {
            Written = (Instruction.opcode - 0xB8) | (Instruction.rex_b << 3);
        }

        const bool bThisMove = Instruction.opcode == 0x8B && !Instruction.opcode2 && Instruction.rex_w && Instruction.modrm_mod == 3 && Reg == 1;
        if (bThisMove)
        {
            ThisDisplacement = IsCalleeSaved(Rm) ? Held[Rm] : -1;
            SinceThis = 0;
        }
        else if (ThisDisplacement >= 0 && (Written == 1 || ++SinceThis > MaxInstructionsBeforeCall))
        {
            ThisDisplacement = -1;
        }

        const int32_t LeaDestination = MemberLeaDestination(Instruction);
        if (LeaDestination >= 0 && IsCalleeSaved(LeaDestination))
        {
            Held[LeaDestination] = static_cast<int32_t>(Instruction.disp.disp32);
        }
        else if (Written >= 0 && Written < 16)
        {
            Held[Written] = -1;
        }
    });
    return Calls;
}

ptrdiff_t Finder::LastBroadcastDelegateOffset(uintptr_t Function)
{
    // The invocation list's lock count: +0x14 in the heap layout (4.2 on), +0x64 in the inline one (TInlineAllocator<1>).
    // The call may come a few moves after the lea (the other arguments: mov rdx, rbx), as long as none writes rcx.
    constexpr int32_t MaxMovesBeforeCall = 3;
    ptrdiff_t Inlined = -1;
    ptrdiff_t InlinedAfterOne = -1;
    // 8.50 (CL-6058028) bases the lea on r12, a SIB form: lea r14, [r12+1F8h]; inc dword ptr [r14+14h]
    // (FActiveGameplayEffectsContainer::AddActiveGameplayEffectGrantedTagsAndModifiers 0x8ACD33). Taken after the plain forms.
    ptrdiff_t InlinedSib = -1;
    int32_t SibLeaDestination = -1;
    ptrdiff_t SibLeaDisplacement = 0;
    ptrdiff_t Called = -1;
    int32_t LeaDestination = -1;
    ptrdiff_t LeaDisplacement = 0;
    // 7.00 (CL-4629139) puts an unrelated instruction between the lea and the increment: lea r14, [rbx+2F8h];
    // xor r15b, r15b; inc dword ptr [r14+14h] (UWorld::SpawnActor 0x27AD266). The lea one instruction back, kept while
    // the instruction in between doesn't name its register; taken only when no increment follows a lea directly.
    int32_t EarlierLeaDestination = -1;
    ptrdiff_t EarlierLeaDisplacement = 0;
    const auto IsLockIncrement = [](const hde64s& Instruction, int32_t Register)
    {
        const int32_t Base = Instruction.modrm_rm == 4 && (Instruction.flags & F_SIB) ? (Instruction.sib_base | (Instruction.rex_b << 3)) : (Instruction.modrm_rm | (Instruction.rex_b << 3));
        return Instruction.opcode == 0xFF && Instruction.modrm_reg == 0 && !Instruction.rex_w && Instruction.modrm_mod == 1 && Base == Register
            && (Instruction.disp.disp8 == 0x14 || Instruction.disp.disp8 == 0x64);
    };
    int32_t ThisLoaded = -1;
    ptrdiff_t ThisDisplacement = 0;
    // 15.10 AFortGameplayEffectDeliveryActor::BroadcastExplosion_Implementation (0x2F4C670) keeps `this` in rbp, which the
    // forms above take for a frame pointer: mov rbp, rcx; ...; lea rsi, [rbp+450h]; xor r14b, r14b; inc dword ptr
    // [rsi+14h]. Only after that move, and only when nothing else matched.
    ptrdiff_t InlinedRbp = -1;
    bool bThisInRbp = false;
    int32_t RbpLeaDestination = -1;
    int32_t RbpLeaAge = 0;
    ptrdiff_t RbpLeaDisplacement = 0;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        if (RbpLeaDestination >= 0 && IsLockIncrement(Instruction, RbpLeaDestination))
        {
            InlinedRbp = RbpLeaDisplacement;
        }
        if (++RbpLeaAge > 1)
        {
            RbpLeaDestination = -1;
        }
        // mov rbp, rcx (48 8B E9 or 48 89 CD).
        const bool bRegisterMove = Instruction.rex_w && !Instruction.rex_b && !Instruction.rex_r && Instruction.modrm_mod == 3;
        bThisInRbp = bThisInRbp || (bRegisterMove && ((Instruction.opcode == 0x8B && Instruction.modrm_reg == 5 && Instruction.modrm_rm == 1)
            || (Instruction.opcode == 0x89 && Instruction.modrm_reg == 1 && Instruction.modrm_rm == 5)));
        if (bThisInRbp && Instruction.opcode == 0x8D && Instruction.rex_w && !Instruction.rex_b && Instruction.modrm_mod == 2 && Instruction.modrm_rm == 5)
        {
            RbpLeaDestination = Instruction.modrm_reg | (Instruction.rex_r << 3);
            RbpLeaDisplacement = static_cast<int32_t>(Instruction.disp.disp32);
            RbpLeaAge = 0;
        }
        if (LeaDestination >= 0 && IsLockIncrement(Instruction, LeaDestination))
        {
            Inlined = LeaDisplacement;
        }
        if (EarlierLeaDestination >= 0 && IsLockIncrement(Instruction, EarlierLeaDestination))
        {
            InlinedAfterOne = EarlierLeaDisplacement;
        }
        if (SibLeaDestination >= 0 && IsLockIncrement(Instruction, SibLeaDestination))
        {
            InlinedSib = SibLeaDisplacement;
        }
        const bool bNamesLeaRegister = (Instruction.flags & F_MODRM) && ((Instruction.modrm_reg | (Instruction.rex_r << 3)) == LeaDestination
            || (Instruction.modrm_rm | (Instruction.rex_b << 3)) == LeaDestination);
        EarlierLeaDestination = LeaDestination >= 0 && (Instruction.flags & F_MODRM) && !bNamesLeaRegister && Instruction.opcode != 0xE8 ? LeaDestination : -1;
        EarlierLeaDisplacement = LeaDisplacement;
        if (ThisLoaded >= 0)
        {
            // mov/lea r64 into another register (8B, 8D, or 89 register to register), or xor r32, r32 (31, 33).
            const int32_t Reg = Instruction.modrm_reg | (Instruction.rex_r << 3);
            const int32_t Rm = Instruction.modrm_rm | (Instruction.rex_b << 3);
            const int32_t Written = Instruction.opcode == 0x8B || Instruction.opcode == 0x8D || Instruction.opcode == 0x33 ? Reg
                : (Instruction.opcode == 0x89 || Instruction.opcode == 0x31) && Instruction.modrm_mod == 3 ? Rm : 1;
            if (Instruction.opcode == 0xE8)
            {
                Called = ThisDisplacement;
                ThisLoaded = -1;
            }
            else if (Written == 1 || ++ThisLoaded > MaxMovesBeforeCall)
            {
                ThisLoaded = -1;
            }
        }
        LeaDestination = MemberLeaDestination(Instruction);
        LeaDisplacement = static_cast<int32_t>(Instruction.disp.disp32);
        SibLeaDestination = MemberSibLeaDestination(Instruction);
        SibLeaDisplacement = LeaDisplacement;
        if (LeaDestination == 1)
        {
            ThisLoaded = 0;
            ThisDisplacement = LeaDisplacement;
        }
    });
    return Inlined >= 0 ? Inlined : InlinedAfterOne >= 0 ? InlinedAfterOne : InlinedSib >= 0 ? InlinedSib : Called >= 0 ? Called : InlinedRbp;
}

ptrdiff_t Finder::CalledBroadcastDelegateOffset(uintptr_t Function, ptrdiff_t Above, ptrdiff_t Below)
{
    // 16.00 (CL-15685441) FActiveGameplayEffectsContainer::AddActiveGameplayEffectGrantedTagsAndModifiers 0xF6F760: mov r9, [r14+0Ch];
    // lea rcx, [rbx+1B0h]; mov r8, r15; mov rdx, rbx; call 0xF6FCD8, whose first step is inc dword ptr [rcx+14h].
    constexpr int32_t MaxMovesBeforeCall = 3;
    ptrdiff_t Found = -1;
    bool bAmbiguous = false;
    int32_t ThisLoaded = -1;
    ptrdiff_t ThisDisplacement = 0;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        if (Instruction.opcode == 0xE8 && ThisLoaded >= 0)
        {
            const uintptr_t Broadcast = RelativeTarget(Address, 1, 5);
            bool bTakesLock = false;
            for (uintptr_t At = Broadcast; At < Broadcast + 0x28 && At >= TextBegin() && At + 3 < TextEnd() && !bTakesLock; ++At)
            {
                const uint8_t* const Code = reinterpret_cast<const uint8_t*>(At);
                bTakesLock = Code[0] == 0xFF && Code[1] == 0x41 && Code[2] == 0x14;
            }
            if (bTakesLock)
            {
                bAmbiguous |= Found >= 0 && Found != ThisDisplacement;
                Found = ThisDisplacement;
            }
            ThisLoaded = -1;
        }
        else if (ThisLoaded >= 0)
        {
            // Only moves into other registers.
            const bool bMove = Instruction.opcode == 0x8B || Instruction.opcode == 0x8D;
            ThisLoaded = bMove && (Instruction.modrm_reg | (Instruction.rex_r << 3)) != 1 && ThisLoaded < MaxMovesBeforeCall ? ThisLoaded + 1 : -1;
        }
        if (MemberLeaDestination(Instruction) == 1)
        {
            ThisDisplacement = static_cast<int32_t>(Instruction.disp.disp32);
            ThisLoaded = ThisDisplacement > Above && ThisDisplacement < Below ? 0 : -1;
        }
    });
    return bAmbiguous ? -1 : Found;
}

ptrdiff_t Finder::UserIslandLoadingFlagOffset(uintptr_t PlotLoadComplete, uintptr_t DecrementExec)
{
    // UFortLevelSaveComponent::OnPlotLoadComplete's end (10.40 0x1623070, 11.40 0x1A7D990): cmp byte ptr [rdi+disp32], 0;
    // (restores); jz; mov rcx, [rdi+0A0h]; call (the volume manager); test rax, rax; jz; mov rcx, rax; call
    // AFortVolumeManager::DecrementUserIslandLoading; lea rcx, [rdi+...]; mov byte ptr [rdi+disp32], 0. The decrement is the
    // target of the UFunction's exec's tail jump that the function also calls. 11.40: disp32 0x430.
    if (!PlotLoadComplete || !DecrementExec)
    {
        return -1;
    }
    // The exec is a leaf thunk without unwind data (11.40 0x258D180: steps the frame's Code, jmp the function), so it is
    // decoded straight from its start rather than by its function bounds.
    std::vector<uintptr_t> Targets;
    for (uintptr_t At = DecrementExec; At < DecrementExec + 0x40 && IsReadable(reinterpret_cast<const void*>(At), 16);)
    {
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(At), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR))
        {
            break;
        }
        if ((Instruction.opcode == 0xE8 || Instruction.opcode == 0xE9) && !(Instruction.flags & F_PREFIX_66))
        {
            Targets.push_back(RelativeTarget(At, 1, 5));
        }
        if (Instruction.opcode == 0xE9 || Instruction.opcode == 0xC3)
        {
            break;
        }
        At += Length;
    }
    const std::vector<std::pair<uintptr_t, uintptr_t>> Calls = DecodedDirectCalls(PlotLoadComplete);
    for (const uintptr_t Decrement : Targets)
    {
        for (const auto& [Site, Target] : Calls)
        {
            if (Target != Decrement)
            {
                continue;
            }
            for (uintptr_t At = Site - 7; At + 0x48 > Site && At >= PlotLoadComplete; --At)
            {
                const uint8_t* const Compare = reinterpret_cast<const uint8_t*>(At);
                if (!IsReadable(Compare, 7) || Compare[0] != 0x80 || Compare[1] < 0xB8 || Compare[1] > 0xBF || Compare[1] == 0xBC || Compare[6] != 0x00)
                {
                    continue;
                }
                const int32_t Displacement = *reinterpret_cast<const int32_t*>(At + 2);
                // 12.00 (CL-11556442 0x1CD54C8) looks the volume up again after the decrement, so the clear comes 0x50 later
                // (0x1CD5518: mov byte ptr [rdi+430h], 0).
                for (uintptr_t Clear = Site + 5; Clear < Site + 0x60; ++Clear)
                {
                    const uint8_t* const Store = reinterpret_cast<const uint8_t*>(Clear);
                    if (IsReadable(Store, 7) && Store[0] == 0xC6 && Store[1] == Compare[1] - 0x38 && *reinterpret_cast<const int32_t*>(Clear + 2) == Displacement && Store[6] == 0x00)
                    {
                        return Displacement > 0 ? Displacement : -1;
                    }
                }
            }
        }
    }
    // 16.00 (CL 15685441): the exec has the decrement inlined, and OnPlotLoadComplete (0x46B6024) compares and clears with a
    // zeroed register: cmp byte ptr [rbx+478h], r13b; je; mov rcx, [rbx+0A0h]; call; ...; call the decrement; lea rcx;
    // mov byte ptr [rbx+478h], r13b (0x46B6496 to 0x46B64C4).
    ptrdiff_t Found = -1;
    for (const auto& [Begin, End] : HasColdPieces() ? FunctionChunks(PlotLoadComplete) : std::vector<std::pair<uintptr_t, uintptr_t>>())
    {
        for (uintptr_t At = Begin; At + 14 <= End; ++At)
        {
            const uint8_t* const Compare = reinterpret_cast<const uint8_t*>(At);
            if (Compare[0] != 0x44 || Compare[1] != 0x38 || (Compare[2] & 0xC0) != 0x80 || (Compare[2] & 7) == 4)
            {
                continue;
            }
            int32_t CallsBetween = 0;
            for (uintptr_t Next = At + 7; Next < At + 0x40 && Next + 7 <= End; ++Next)
            {
                const uint8_t* const Store = reinterpret_cast<const uint8_t*>(Next);
                CallsBetween += std::any_of(Calls.begin(), Calls.end(), [Next](const auto& Call) { return Call.first == Next; }) ? 1 : 0;
                if (Store[0] == 0x44 && Store[1] == 0x88 && Store[2] == Compare[2] && memcmp(Store + 3, Compare + 3, sizeof(int32_t)) == 0 && CallsBetween == 2)
                {
                    const int32_t Displacement = *reinterpret_cast<const int32_t*>(Compare + 3);
                    if (Found >= 0 && Found != Displacement)
                    {
                        return -1;
                    }
                    Found = Displacement;
                }
            }
        }
    }
    return Found;
}

uintptr_t Finder::NextCall(uintptr_t From, size_t MaxDistance)
{
    if (!From)
    {
        return 0;
    }
    const std::vector<std::pair<uintptr_t, uintptr_t>> Ranges = CodeRanges(From, From + MaxDistance);
    for (const auto& [Begin, End] : Ranges)
    {
        // FindNextCall starts one byte on. A log's call in a cold piece counts, as the call after a log's text does.
        Memcury::Scanner Call = Memcury::Scanner(Memcury::PE::Address(Ranges.size() > 1 ? Begin - 1 : Begin)).FindNextCall(End - Begin + (Ranges.size() > 1 ? 1 : 0));
        if (Call.IsValid())
        {
            return Call.GetRelativeTarget(1, 5).Get();
        }
    }
    return 0;
}

bool Finder::OnlyCallsSuper(uintptr_t Own, uintptr_t Super)
{
    if (Own == Super || !IsReadable(reinterpret_cast<const void*>(Own), 5))
    {
        return false;
    }
    if (*reinterpret_cast<const uint8_t*>(Own) == 0xE9)
    {
        return RelativeTarget(Own, 1, 5) == Super;
    }
    if (!HasColdPieces() || FunctionStart(Own) != Own || FunctionStart(Super) != Super)
    {
        return false;
    }
    // 16.00 (CL-15685441): the component overrides that only call UActorComponent::OnUnregister (0x1452998) are a copy of it
    // (0x3A34230) without its cold piece: the same bytes up to the first jump and the same calls in the same order.
    constexpr size_t SameBytes = 0x10;
    const auto Targets = [](uintptr_t Function)
    {
        std::vector<uintptr_t> Result;
        for (const auto& [Site, Target] : DecodedDirectCalls(Function))
        {
            Result.push_back(Target);
        }
        return Result;
    };
    const std::vector<uintptr_t> SuperTargets = Targets(Super);
    return !SuperTargets.empty() && std::memcmp(reinterpret_cast<const void*>(Own), reinterpret_cast<const void*>(Super), SameBytes) == 0 && Targets(Own) == SuperTargets;
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::DecodedDirectCalls(uintptr_t Function)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> Calls;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        if (Instruction.opcode == 0xE8 && !(Instruction.flags & F_PREFIX_66))
        {
            Calls.emplace_back(Address, RelativeTarget(Address, 1, 5));
        }
    });
    return Calls;
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::DecodedDirectBranches(uintptr_t Function)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> Branches;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        if ((Instruction.opcode == 0xE8 || Instruction.opcode == 0xE9) && !(Instruction.flags & F_PREFIX_66))
        {
            Branches.emplace_back(Address, RelativeTarget(Address, 1, 5));
        }
    });
    return Branches;
}

bool Finder::FreesArgumentsOnly(uintptr_t Function)
{
    const uintptr_t End = IsExecutable(Function) && FunctionStart(Function) == Function ? FunctionEnd(Function) : 0;
    if (!End || End - Function > 0x60 || !Natives::GMalloc)
    {
        return false;
    }
    uintptr_t Free = 0;
    bool bOnly = true;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        const uint8_t Opcode = Instruction.opcode;
        if (Opcode == 0xE8 || Opcode == 0xE9)
        {
            const uintptr_t Target = RelativeTarget(Address, 1, 5);
            bOnly = bOnly && (!Free || Free == Target);
            Free = Target;
            return;
        }
        const bool bRegisters = Instruction.modrm_mod == 3;
        // push, pop; add/sub rsp, imm8; mov reg, r/m; test and xor of registers; jz/jnz; ret; padding.
        bOnly = bOnly && ((Opcode >= 0x50 && Opcode <= 0x5F) || (Opcode == 0x83 && bRegisters && Instruction.modrm_rm == 4 && !Instruction.rex_b) || Opcode == 0x8B
            || ((Opcode == 0x85 || Opcode == 0x33) && bRegisters) || Opcode == 0x74 || Opcode == 0x75 || (Opcode == 0x0F && (Instruction.opcode2 == 0x84 || Instruction.opcode2 == 0x85))
            || Opcode == 0xC3 || Opcode == 0x90 || Opcode == 0xCC);
    });
    if (!bOnly || !IsExecutable(Free) || FunctionStart(Free) != Free)
    {
        return false;
    }
    // FMemory::Free: mov rcx, [GMalloc].
    bool bReadsGMalloc = false;
    ForEachInstruction(Free, [&](uintptr_t Address, const hde64s& Instruction)
    {
        bReadsGMalloc = bReadsGMalloc || (Instruction.opcode == 0x8B && Instruction.modrm_mod == 0 && Instruction.modrm_rm == 5
            && Address + Instruction.len + static_cast<int32_t>(Instruction.disp.disp32) == reinterpret_cast<uintptr_t>(Natives::GMalloc));
    });
    return bReadsGMalloc;
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::DecodedAddressesTaken(uintptr_t Function)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> Taken;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        // lea r64, [rip+disp32]: modrm mod 0, rm 5.
        if (Instruction.opcode == 0x8D && Instruction.rex_w && (Instruction.flags & F_MODRM) && Instruction.modrm_mod == 0 && Instruction.modrm_rm == 5)
        {
            Taken.emplace_back(Address, Address + Instruction.len + static_cast<int32_t>(Instruction.disp.disp32));
        }
    });
    return Taken;
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::DecodedRipReferences(uintptr_t Function)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> References;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        if ((Instruction.flags & F_MODRM) && Instruction.modrm_mod == 0 && Instruction.modrm_rm == 5)
        {
            References.emplace_back(Address, Address + Instruction.len + static_cast<int32_t>(Instruction.disp.disp32));
        }
    });
    return References;
}

std::vector<int32_t> Finder::DecodedVirtualCallDisplacements(uintptr_t Function)
{
    std::vector<int32_t> Displacements;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        // call qword ptr [reg+disp8/disp32]: FF /2, not rip-relative or SIB.
        if (Instruction.opcode == 0xFF && (Instruction.flags & F_MODRM) && Instruction.modrm_reg == 2 && (Instruction.modrm_mod == 1 || Instruction.modrm_mod == 2)
            && Instruction.modrm_rm != 4)
        {
            Displacements.push_back(Instruction.modrm_mod == 1 ? static_cast<int8_t>(Instruction.disp.disp8) : static_cast<int32_t>(Instruction.disp.disp32));
        }
    });
    return Displacements;
}

std::vector<int32_t> Finder::DecodedMemberCompareDisplacements(uintptr_t Function, int32_t Immediate)
{
    std::vector<int32_t> Displacements;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        if ((Instruction.opcode != 0x83 && Instruction.opcode != 0x81) || !(Instruction.flags & F_MODRM) || Instruction.modrm_reg != 7 || Instruction.modrm_mod != 2
            || Instruction.rex_w || Instruction.p_66)
        {
            return;
        }
        // [reg+disp32]; a SIB form only with a base and no index, never rsp or rbp as the base.
        const bool bSib = Instruction.modrm_rm == 4;
        const int32_t Base = bSib ? (Instruction.sib_base | (Instruction.rex_b << 3)) : (Instruction.modrm_rm | (Instruction.rex_b << 3));
        if ((bSib && (!(Instruction.flags & F_SIB) || Instruction.sib_index != 4 || Instruction.rex_x)) || Base == 4 || Base == 5)
        {
            return;
        }
        const int32_t Value = Instruction.opcode == 0x83 ? static_cast<int8_t>(Instruction.imm.imm8) : static_cast<int32_t>(Instruction.imm.imm32);
        if (Value == Immediate)
        {
            Displacements.push_back(static_cast<int32_t>(Instruction.disp.disp32));
        }
    });
    return Displacements;
}

int32_t Finder::InterfaceImplementationIndex(UFunction* Function)
{
    int32_t Index = -1;
    int32_t Calls = 0;
    ForEachInstruction(Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0, [&](uintptr_t, const hde64s& Instruction)
    {
        // call qword ptr [reg], [reg+disp8] or [reg+disp32]: FF /2, not rip-relative (mod 0, rm 5) or SIB.
        if (Instruction.opcode != 0xFF || !(Instruction.flags & F_MODRM) || Instruction.modrm_reg != 2 || Instruction.modrm_mod == 3 || Instruction.modrm_rm == 4
            || (Instruction.modrm_mod == 0 && Instruction.modrm_rm == 5))
        {
            return;
        }
        const int32_t Displacement = Instruction.modrm_mod == 0 ? 0 : Instruction.modrm_mod == 1 ? static_cast<int8_t>(Instruction.disp.disp8) : static_cast<int32_t>(Instruction.disp.disp32);
        Index = Displacement >= 0 && Displacement % 8 == 0 ? Displacement / 8 : -1;
        ++Calls;
    });
    // 12.21 (CL-12353830) tail-calls a void interface event without parameters: ILevelSaveSpawnable's
    // execPostLevelSaveSpawnCleanup (0x77FF80, folded, a leaf without .pdata) is "add [rdx+20h] (the code pointer);
    // mov rax, [rcx]; jmp qword ptr [rax+8]". Only for an exec without .pdata (no call was decoded above): read up to its
    // first jump or return.
    const uintptr_t Exec = Function ? reinterpret_cast<uintptr_t>(Function->GetNativeFunc()) : 0;
    int32_t JumpIndex = -1;
    int32_t Jumps = 0;
    if (Calls == 0 && Exec && !FunctionEnd(Exec))
    {
        for (uintptr_t Address = Exec; Address < Exec + 0x40;)
        {
            hde64s Instruction{};
            const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
            if (!Length || (Instruction.flags & F_ERROR) || Instruction.opcode == 0xC3 || Instruction.opcode == 0xC2 || Instruction.opcode == 0xE9 || Instruction.opcode == 0xEB
                || Instruction.opcode == 0xE8)
            {
                break;
            }
            if (Instruction.opcode == 0xFF && (Instruction.flags & F_MODRM) && Instruction.modrm_reg == 4 && Instruction.modrm_mod != 3 && Instruction.modrm_rm != 4
                && !(Instruction.modrm_mod == 0 && Instruction.modrm_rm == 5))
            {
                const int32_t Displacement = Instruction.modrm_mod == 0 ? 0 : Instruction.modrm_mod == 1 ? static_cast<int8_t>(Instruction.disp.disp8) : static_cast<int32_t>(Instruction.disp.disp32);
                JumpIndex = Displacement >= 0 && Displacement % 8 == 0 ? Displacement / 8 : -1;
                Jumps = 1;
                break;
            }
            if (Instruction.opcode == 0xFF && (Instruction.flags & F_MODRM) && (Instruction.modrm_reg == 2 || Instruction.modrm_reg == 4))
            {
                break;
            }
            Address += Length;
        }
    }
    return Calls == 1 ? Index : Calls == 0 && Jumps == 1 ? JumpIndex : -1;
}

std::vector<uintptr_t> Finder::RipReferencesTo(uintptr_t Target)
{
    // Any instruction whose last four bytes are a rip-relative disp32 to Target (no immediate after it), with the
    // modrm byte before it: mod 0, rm 5.
    std::vector<uintptr_t> References;
    for (const auto& [Begin, End] : ExecutableSections())
    {
        ForEachCodeMatch(Begin, End, 5, { 0, 0xC7, 0x05 }, { 0, 0xC7, 0x05 }, [&References, Target](uintptr_t ModRm)
        {
            if (RelativeTarget(ModRm, 1, 5) == Target)
            {
                References.push_back(ModRm);
            }
            return true;
        });
    }
    return References;
}

bool Finder::ReadsMemberAt(uintptr_t Function, int32_t Displacement, bool bR13Base)
{
    bool bReads = false;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        const bool bMemory = (Instruction.flags & F_MODRM) && Instruction.modrm_mod == 2 && (Instruction.modrm_rm != 5 || (bR13Base && Instruction.rex_b));
        bReads = bReads || (bMemory && static_cast<int32_t>(Instruction.disp.disp32) == Displacement);
    });
    return bReads;
}

std::vector<int32_t> Finder::DecodedMemberArrayDisplacements(uintptr_t Function)
{
    std::vector<int32_t> Displacements;
    int32_t Taken = 0;
    int32_t TakenRegister = -1;
    bool bReadsData = false;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        if (!(Instruction.flags & F_MODRM) || !Instruction.rex_w || Instruction.modrm_mod == 3 || Instruction.modrm_rm == 4)
        {
            return;
        }
        const int32_t Base = Instruction.modrm_rm | (Instruction.rex_b << 3);
        if (Instruction.opcode == 0x8D && Instruction.modrm_mod == 2)
        {
            Taken = static_cast<int32_t>(Instruction.disp.disp32);
            TakenRegister = Instruction.modrm_reg | (Instruction.rex_r << 3);
            bReadsData = false;
        }
        else if (Instruction.opcode == 0x8B && Instruction.modrm_mod == 0 && Base == TakenRegister)
        {
            bReadsData = true;
        }
        else if (bReadsData && Instruction.opcode == 0x63 && Instruction.modrm_mod == 1 && Instruction.disp.disp8 == 8 && Base == TakenRegister)
        {
            Displacements.push_back(Taken);
            TakenRegister = -1;
            bReadsData = false;
        }
    });
    return Displacements;
}

bool Finder::KeepsSecondArgument(uintptr_t Function)
{
    // Up to the first call or return: mov r64, rdx (8B /r, rm rdx) or mov r/m64, rdx (89 /r, reg rdx: a home-space spill).
    bool bDone = false;
    bool bKeeps = false;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        if (bDone || bKeeps)
        {
            return;
        }
        if (Instruction.opcode == 0xE8 || Instruction.opcode == 0xC3)
        {
            bDone = true;
            return;
        }
        const bool bModRm = (Instruction.flags & F_MODRM) && Instruction.rex_w;
        bKeeps = bModRm && ((Instruction.opcode == 0x8B && Instruction.modrm_mod == 3 && Instruction.modrm_rm == 2 && !Instruction.rex_b)
            || (Instruction.opcode == 0x89 && Instruction.modrm_reg == 2 && !Instruction.rex_r));
    });
    return bKeeps;
}

bool Finder::LoadsSecondArgumentFromMemory(uintptr_t Function, uintptr_t CallSite)
{
    uintptr_t LastWrite = 0;
    bool bFromMemory = false;
    ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
    {
        if (Address >= CallSite || Address < LastWrite || !(Instruction.flags & F_MODRM))
        {
            return;
        }
        // mov r64, r/m64 (8B) or lea r64, m (8D) into rdx (reg 2 without REX.R).
        if ((Instruction.opcode == 0x8B || Instruction.opcode == 0x8D) && Instruction.rex_w && Instruction.modrm_reg == 2 && !Instruction.rex_r)
        {
            LastWrite = Address;
            bFromMemory = Instruction.opcode == 0x8B && Instruction.modrm_mod != 3;
        }
    });
    return bFromMemory;
}

bool Finder::TakesMemberAddressAt(uintptr_t Function, int32_t Displacement, bool bRbpBase)
{
    bool bTakes = false;
    ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
    {
        const bool bLea = Instruction.opcode == 0x8D && (Instruction.flags & F_MODRM) && Instruction.modrm_mod == 2 && (Instruction.modrm_rm != 5 || bRbpBase);
        // add r64, imm32: the object pointer itself moved onto the member (8.20 0xC16FA9 add rdi, 8F0h, where 8.00 has lea).
        const bool bAddImm = Instruction.opcode == 0x81 && (Instruction.flags & F_MODRM) && Instruction.rex_w && Instruction.modrm_mod == 3 && Instruction.modrm_reg == 0;
        bTakes = bTakes || (bLea && static_cast<int32_t>(Instruction.disp.disp32) == Displacement)
            || (bAddImm && static_cast<int32_t>(Instruction.imm.imm32) == Displacement);
    });
    return bTakes;
}

bool Finder::ResolveFortSafeZoneIndicatorLive(ptrdiff_t GameModeIndicatorOffset, ptrdiff_t GameStateIndicatorOffset, ptrdiff_t NextNextCenterOffset, ptrdiff_t NextNextRadiusOffset,
    FFortSafeZoneIndicatorCalls& OutCalls)
{
    // 13.20 (CL-13777676). Offset then duration: the phase's times 0x1DD6C70 (0x1DD71A8, 0x1DD7620), the shrink-now test
    // 0x1DBDA00, the console commands 0x1DB0C70 (two pairs, then STARTSHRINKSAFEZONE's offset alone), the SpecialEvent
    // mutator's ShrinkSafeZone 0x1FA51D0. Pause: AFortGameStateAthena's 0x1E18000, 0x1DFD58E and 0x1E19FA7. A function
    // that loads the indicator and calls the empty function with xmm1 set calls a setter (a float), with dl set the
    // pause change (a bool); every function that sets both times sets the offset first.
    const uintptr_t SharedEmpty = reinterpret_cast<uintptr_t>(Natives::SharedEmptyFunction);
    std::vector<uintptr_t> Functions;
    for (const uintptr_t Site : SharedEmpty ? CallsTo(SharedEmpty, true) : std::vector<uintptr_t>())
    {
        if (const uintptr_t Function = FunctionStart(Site))
        {
            Functions.push_back(Function);
        }
    }
    std::sort(Functions.begin(), Functions.end());
    Functions.erase(std::unique(Functions.begin(), Functions.end()), Functions.end());

    for (const uintptr_t Function : Functions)
    {
        // mov r64, [base+offset], any base: the phase's times keep the game mode in rbp.
        bool bLoadsIndicator = false;
        ForEachInstruction(Function, [&](uintptr_t, const hde64s& Instruction)
        {
            const int32_t Displacement = static_cast<int32_t>(Instruction.disp.disp32);
            bLoadsIndicator = bLoadsIndicator || (Instruction.opcode == 0x8B && Instruction.rex_w && Instruction.modrm_mod == 2
                && (Displacement == GameModeIndicatorOffset || Displacement == GameStateIndicatorOffset));
        });
        if (!bLoadsIndicator)
        {
            continue;
        }
        // 14.40 (CL-14550713): the game mode sets NextNextCenter and NextNextRadius (in 0x208D660, at 0x208D796 and 0x208DBF7) and then
        // calls RequestFutureReplication (0x208E179). It takes no argument, but xmm1 still holds one of the compares before
        // it, so the test below would take it for OffsetShrinkTimesFromServerTime.
        uintptr_t LastCenterStore = 0;
        uintptr_t LastRadiusStore = 0;
        if (NextNextCenterOffset > 0 && NextNextRadiusOffset > 0)
        {
            ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
            {
                // movss or movsd [r64+disp32], xmm
                if (Instruction.opcode == 0x0F && Instruction.opcode2 == 0x11 && Instruction.modrm_mod == 2)
                {
                    const int32_t Displacement = static_cast<int32_t>(Instruction.disp.disp32);
                    LastCenterStore = Displacement == NextNextCenterOffset ? std::max(LastCenterStore, Address) : LastCenterStore;
                    LastRadiusStore = Displacement == NextNextRadiusOffset ? std::max(LastRadiusStore, Address) : LastRadiusStore;
                }
            });
        }
        const uintptr_t LastNextNextStore = LastCenterStore && LastRadiusStore ? std::max(LastCenterStore, LastRadiusStore) : 0;
        uintptr_t FutureReplicationCall = 0;
        if (LastNextNextStore)
        {
            ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
            {
                if ((Instruction.opcode == 0xE8 || Instruction.opcode == 0xE9) && Address > LastNextNextStore && (!FutureReplicationCall || Address < FutureReplicationCall)
                    && RelativeTarget(Address, 1, 5) == SharedEmpty)
                {
                    FutureReplicationCall = Address;
                }
            });
        }
        if (FutureReplicationCall)
        {
            OutCalls.RequestFutureReplication.push_back(reinterpret_cast<uint8_t*>(FutureReplicationCall));
        }

        enum class EArgument { None, Float, Bool };
        EArgument Argument = EArgument::None;
        bool bOffsetSet = false;
        ForEachInstruction(Function, [&](uintptr_t Address, const hde64s& Instruction)
        {
            const bool bRel32 = Instruction.opcode == 0xE8 || Instruction.opcode == 0xE9;
            if (bRel32 && RelativeTarget(Address, 1, 5) == SharedEmpty && Argument != EArgument::None && Address != FutureReplicationCall)
            {
                std::vector<uint8_t*>& Calls = Argument == EArgument::Bool ? OutCalls.OnSafeZoneTimerPauseChanged : bOffsetSet ? OutCalls.SetShrinkDuration : OutCalls.OffsetShrinkTimesFromServerTime;
                Calls.push_back(reinterpret_cast<uint8_t*>(Address));
                bOffsetSet = Argument == EArgument::Float ? !bOffsetSet : bOffsetSet;
            }
            const bool bIndirectCall = Instruction.opcode == 0xFF && Instruction.modrm_reg == 2;
            if (bRel32 || bIndirectCall)
            {
                Argument = EArgument::None;
                return;
            }
            const uint8_t Second = Instruction.opcode2;
            const bool bModRm = (Instruction.flags & F_MODRM) != 0;
            // movss/movaps/xorps/movd/cvtdq2ps xmm1, ...
            if (Instruction.opcode == 0x0F && bModRm && Instruction.modrm_reg == 1 && !Instruction.rex_r
                && (Second == 0x10 || Second == 0x28 || Second == 0x57 || Second == 0x5B || Second == 0x6E))
            {
                Argument = EArgument::Float;
            }
            // mov dl, imm8; xor edx, edx; setcc dl
            if ((Instruction.opcode == 0xB2 && !Instruction.rex_b) || (Instruction.opcode == 0x33 && Instruction.modrm == 0xD2 && !Instruction.rex_r && !Instruction.rex_b)
                || (Instruction.opcode == 0x0F && (Second & 0xF0) == 0x90 && Instruction.modrm == 0xC2 && !Instruction.rex_b))
            {
                Argument = EArgument::Bool;
            }
        });
    }

    const auto List = [](const std::vector<uint8_t*>& Calls)
    {
        std::wstring Text;
        for (const uint8_t* const Call : Calls)
        {
            Text += std::format(L" 0x{:X}", reinterpret_cast<uintptr_t>(Call) - ImageBase());
        }
        return Text;
    };
    if (OutCalls.OffsetShrinkTimesFromServerTime.empty() || OutCalls.SetShrinkDuration.empty())
    {
        if (HasColdPieces())
        {
            // 16.00 (CL-15685441): inlined away with their calls (AFortSafeZoneIndicator::bPhaseTimesMissing).
            Log::Info(L"Finder: AFortSafeZoneIndicator's stripped setters have no calls left, the storm's times are Core's");
            return false;
        }
        Log::Error(L"Finder: AFortSafeZoneIndicator's stripped setters have {} and {} calls (at least 1 of each expected): the storm has no times", OutCalls.OffsetShrinkTimesFromServerTime.size(),
            OutCalls.SetShrinkDuration.size());
        return false;
    }
    Log::Info(L"Finder: AFortSafeZoneIndicator's members are stripped: OffsetShrinkTimesFromServerTime called at{}, SetShrinkDuration at{}, OnSafeZoneTimerPauseChanged at{}",
        List(OutCalls.OffsetShrinkTimesFromServerTime), List(OutCalls.SetShrinkDuration), List(OutCalls.OnSafeZoneTimerPauseChanged));
    if (NextNextCenterOffset > 0)
    {
        Log::Info(L"Finder: AFortSafeZoneIndicator::RequestFutureReplication is stripped: called at{}", OutCalls.RequestFutureReplication.empty() ? std::wstring(L" no place found") : List(OutCalls.RequestFutureReplication));
    }
    return true;
}

bool Finder::HasColdPieces()
{
    static const bool bCold = Packed::Changelist() >= 15685441;
    return bCold;
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::CodeRanges(uintptr_t Begin, uintptr_t End)
{
    const std::vector<std::pair<uintptr_t, uintptr_t>> Whole = { { Begin, End } };
    if (!Begin || !End || !HasColdPieces())
    {
        return Whole;
    }
    constexpr size_t MaxWindow = 0x400;
    {
        const std::lock_guard<std::mutex> Lock(LogCallsMutex);
        auto Log = LogCalls.lower_bound(End);
        if (Log != LogCalls.begin() && End - (--Log)->first <= MaxWindow && End > Log->second.End)
        {
            const FLogCall& Call = Log->second;
            const uintptr_t ResumeEnd = Call.Resume + (End - Call.End);
            if (Begin >= Log->first && Begin <= Call.End)
            {
                return { { Begin, Call.End }, { Call.Resume, ResumeEnd } };
            }
            if (Begin >= Call.Resume && Begin <= ResumeEnd)
            {
                return { { Begin, ResumeEnd } };
            }
        }
    }

    // Each split function's cold pieces by the end of its first ones.
    static std::mutex PiecesMutex;
    static std::unordered_map<uintptr_t, std::vector<std::pair<uintptr_t, uintptr_t>>> PiecesByEnd;
    std::vector<std::pair<uintptr_t, uintptr_t>> Pieces;
    {
        const std::lock_guard<std::mutex> Lock(PiecesMutex);
        const auto Known = PiecesByEnd.find(End);
        if (Known != PiecesByEnd.end())
        {
            Pieces = Known->second;
        }
        else
        {
            const uintptr_t Function = End > TextBegin() && End <= TextEnd() ? FunctionStart(End - 1) : 0;
            if (Function && Function < End && FunctionEnd(Function) == End)
            {
                for (const auto& [PieceBegin, PieceEnd] : FunctionChunks(Function))
                {
                    if (PieceBegin < Function || PieceBegin >= End)
                    {
                        Pieces.emplace_back(PieceBegin, PieceEnd);
                    }
                }
                PiecesByEnd.emplace(End, Pieces);
            }
        }
    }
    if (Pieces.empty())
    {
        return Whole;
    }
    const auto Current = std::find_if(Pieces.begin(), Pieces.end(), [Begin](const auto& Piece) { return Begin >= Piece.first && Begin <= Piece.second; });
    if (Current != Pieces.end())
    {
        Current->first = Begin;
        Pieces.erase(Pieces.begin(), Current);
        return Pieces;
    }
    if (Begin >= End || FunctionStart(Begin) != FunctionStart(End - 1))
    {
        return Whole;
    }
    Pieces.insert(Pieces.begin(), { Begin, End });
    return Pieces;
}

std::vector<std::pair<uintptr_t, uintptr_t>> Finder::DirectCalls(uintptr_t Begin, uintptr_t End)
{
    std::vector<std::pair<uintptr_t, uintptr_t>> Calls;
    for (const auto& [RangeBegin, RangeEnd] : CodeRanges(Begin, End))
    {
        const std::vector<std::pair<uintptr_t, uintptr_t>> Found = Memcury::Scanner::FindDirectCalls(RangeBegin, RangeEnd);
        Calls.insert(Calls.end(), Found.begin(), Found.end());
    }
    return Calls;
}

std::vector<uintptr_t> Finder::CallsTo(uintptr_t Target, bool bIncludeJumps)
{
    std::vector<uintptr_t> Result;
    // call rel32 (E8), and jmp rel32 (E9) with bIncludeJumps.
    const FCodeByte Opcode = { 0, static_cast<uint8_t>(bIncludeJumps ? 0xFE : 0xFF), 0xE8 };
    ForEachCodeMatch(TextBegin(), TextEnd(), 5, Opcode, Opcode, [&Result, Target](uintptr_t Site)
    {
        if (RelativeTarget(Site, 1, 5) == Target)
        {
            Result.push_back(Site);
        }
        return true;
    });
    return Result;
}

uintptr_t Finder::FindBytes(uintptr_t Begin, uintptr_t End, const int32_t* Pattern, size_t Length)
{
    // The first two bytes that aren't wildcards pick the places to compare.
    FCodeByte Fixed[2] = { { 0, 0x00, 0x00 }, { 0, 0x00, 0x00 } };
    for (size_t Index = 0, Count = 0; Index < Length && Count < 2; ++Index)
    {
        if (Pattern[Index] >= 0)
        {
            Fixed[Count++] = { Index, 0xFF, static_cast<uint8_t>(Pattern[Index]) };
        }
    }
    uintptr_t Found = 0;
    ForEachCodeMatch(Begin, End, Length, Fixed[0], Fixed[1], [&Found, Pattern, Length](uintptr_t Address)
    {
        for (size_t Index = 0; Index < Length; ++Index)
        {
            if (Pattern[Index] >= 0 && *reinterpret_cast<const uint8_t*>(Address + Index) != static_cast<uint8_t>(Pattern[Index]))
            {
                return true;
            }
        }
        Found = Address;
        return false;
    });
    return Found;
}

int32_t Finder::VTableIndex(void** VTable, void* Function, int32_t MaxSlots)
{
    if (!VTable || !Function)
    {
        return -1;
    }

    const uintptr_t Begin = TextSection().GetSectionStart().Get();
    const uintptr_t End = TextSection().GetSectionEnd().Get();

    int32_t Found = -1;
    for (int32_t Index = 0; Index < MaxSlots; ++Index)
    {
        const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Index]);
        if (Entry < Begin || Entry >= End)
        {
            break;
        }
        if (VTable[Index] == Function)
        {
            if (Found != -1)
            {
                return -1;
            }
            Found = Index;
        }
    }
    return Found;
}

std::vector<void**> Finder::ReadOnlySlotsHolding(uintptr_t Function)
{
    std::vector<void**> Slots;
    if (!Function)
    {
        return Slots;
    }

    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uintptr_t Begin = ReadOnly.GetSectionStart().Get();
    const uintptr_t End = ReadOnly.GetSectionEnd().Get();
    for (uintptr_t At = (Begin + 7) & ~static_cast<uintptr_t>(7); At + sizeof(uintptr_t) <= End; At += sizeof(uintptr_t))
    {
        if (*reinterpret_cast<const uintptr_t*>(At) == Function)
        {
            Slots.push_back(reinterpret_cast<void**>(At));
        }
    }
    return Slots;
}

std::vector<void**> Finder::VTablesSharing(void** VTable, int32_t First, int32_t Count, int32_t MinShared)
{
    // Not the functions it holds more than once: those are the shared empty ones, which .rdata is full of.
    std::unordered_map<uintptr_t, int32_t> Slots;
    for (int32_t Slot = First; Slot < First + Count; ++Slot)
    {
        if (std::count(VTable + First, VTable + First + Count, VTable[Slot]) == 1)
        {
            Slots.emplace(reinterpret_cast<uintptr_t>(VTable[Slot]), Slot);
        }
    }

    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uintptr_t Begin = ReadOnly.GetSectionStart().Get();
    const uintptr_t End = ReadOnly.GetSectionEnd().Get();
    std::unordered_map<uintptr_t, int32_t> Shared;
    for (uintptr_t At = (Begin + 7) & ~static_cast<uintptr_t>(7); At + sizeof(uintptr_t) <= End; At += sizeof(uintptr_t))
    {
        if (const auto Slot = Slots.find(*reinterpret_cast<const uintptr_t*>(At)); Slot != Slots.end())
        {
            ++Shared[At - Slot->second * sizeof(void*)];
        }
    }

    std::vector<void**> Tables;
    for (const auto& [Table, Num] : Shared)
    {
        if (Num >= MinShared && Table >= Begin)
        {
            Tables.push_back(reinterpret_cast<void**>(Table));
        }
    }
    return Tables;
}

void** Finder::VTableContaining(uintptr_t Function, int32_t Slot, int32_t Slots)
{
    if (!Function)
    {
        return nullptr;
    }

    Memcury::PE::Section ReadOnly = Memcury::PE::Section::GetSection(".rdata");
    const uintptr_t Begin = ReadOnly.GetSectionStart().Get();
    const uintptr_t End = ReadOnly.GetSectionEnd().Get();
    const uintptr_t CodeBegin = TextBegin();
    const uintptr_t CodeEnd = TextEnd();

    void** Found = nullptr;
    for (uintptr_t At = (Begin + 7) & ~static_cast<uintptr_t>(7); At + sizeof(uintptr_t) <= End; At += sizeof(uintptr_t))
    {
        if (*reinterpret_cast<const uintptr_t*>(At) != Function || At < Begin + Slot * sizeof(uintptr_t))
        {
            continue;
        }

        void** VTable = reinterpret_cast<void**>(At - Slot * sizeof(uintptr_t));
        if (reinterpret_cast<uintptr_t>(VTable + Slots) > End)
        {
            continue;
        }

        bool bCode = true;
        for (int32_t Index = 0; Index < Slots && bCode; ++Index)
        {
            const uintptr_t Entry = reinterpret_cast<uintptr_t>(VTable[Index]);
            bCode = Entry >= CodeBegin && Entry < CodeEnd;
        }
        if (!bCode)
        {
            continue;
        }
        if (Found)
        {
            return nullptr;
        }
        Found = VTable;
    }
    return Found;
}

uintptr_t Finder::ImportSlot(const char* Module, const char* Symbol)
{
    const uintptr_t Base = ImageBase();
    const auto* DosHeader = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
    const auto* NtHeaders = reinterpret_cast<const IMAGE_NT_HEADERS*>(Base + DosHeader->e_lfanew);
    const IMAGE_DATA_DIRECTORY& Directory = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!Directory.VirtualAddress)
    {
        return 0;
    }

    const auto* First = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(Base + Directory.VirtualAddress);

    for (auto* Import = First; Import->Name; ++Import)
    {
        const char* Name = reinterpret_cast<const char*>(Base + Import->Name);
        if (_stricmp(Name, Module) != 0)
        {
            continue;
        }

        if (!Import->OriginalFirstThunk) continue;
        const auto* Thunk = reinterpret_cast<const IMAGE_THUNK_DATA*>(Base + Import->OriginalFirstThunk);
        auto* Entry = reinterpret_cast<const IMAGE_THUNK_DATA*>(Base + Import->FirstThunk);
        for (; Thunk->u1.AddressOfData; ++Thunk, ++Entry)
        {
            if (Thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG)
            {
                continue;
            }
            const auto* ByName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(Base + Thunk->u1.AddressOfData);
            if (strcmp(ByName->Name, Symbol) == 0)
            {
                return reinterpret_cast<uintptr_t>(Entry);
            }
        }
    }

    // Fallback: the import directory may name a DLL differently than the caller
    // (API-set vs. host name, or a function forwarded to another DLL).  Search
    // every descriptor for the symbol by name.
    for (auto* Import = First; Import->Name; ++Import)
    {
        if (!Import->OriginalFirstThunk) continue;
        const auto* Thunk = reinterpret_cast<const IMAGE_THUNK_DATA*>(Base + Import->OriginalFirstThunk);
        auto* Entry = reinterpret_cast<const IMAGE_THUNK_DATA*>(Base + Import->FirstThunk);
        for (; Thunk->u1.AddressOfData; ++Thunk, ++Entry)
        {
            if (Thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG)
            {
                continue;
            }
            const auto* ByName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(Base + Thunk->u1.AddressOfData);
            if (strcmp(ByName->Name, Symbol) == 0)
            {
                return reinterpret_cast<uintptr_t>(Entry);
            }
        }
    }

    return 0;
}

bool Finder::IsReadable(const void* Pointer, size_t Size)
{
    if (!Pointer)
    {
        return false;
    }

    MEMORY_BASIC_INFORMATION Info = {};
    const auto* Cursor = static_cast<const uint8_t*>(Pointer);
    const uint8_t* End = Cursor + Size;

    while (Cursor < End)
    {
        if (!VirtualQuery(Cursor, &Info, sizeof(Info)))
        {
            return false;
        }

        const DWORD Readable = PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY;
        if (Info.State != MEM_COMMIT || (Info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || !(Info.Protect & Readable))
        {
            return false;
        }

        Cursor = static_cast<const uint8_t*>(Info.BaseAddress) + Info.RegionSize;
    }
    return true;
}
