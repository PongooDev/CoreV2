#include "pch.h"
#include "Engine/EngineBaseTypes.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Engine/Level.h"
#include "Finder.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "Natives.h"
#include "UObject/Class.h"

#include <cstdlib>
#include <cstring>
#include <new>

DEFINE_LOG_CATEGORY_STATIC(LogTick, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogTick)

static uint8_t Byte(uintptr_t Address)
{
    return *reinterpret_cast<const uint8_t*>(Address);
}
namespace
{

    // FTickFunction's bRegistered as the build tests it: cmp byte ptr [reg+Offset], 0 (a byte, 3.2 and 5.40's +0xD; Mask
    // 0) or test byte ptr [reg+Offset], Mask (a bit, 1.8.1's 0x40 of +0xC), with a disp8 and an optional REX.B. 10.20
    // (CL-8456527) has UE 4.24's FTickFunction (0x28 bytes): the flag is bit 0 of its FInternalData, which the struct
    // holds as a TUniquePtr at +0x20 (null until RegisterTickFunction makes it): mov rax, [rcx+20h]; test rax, rax; jz;
    // test byte ptr [rax], 1. InternalData is that pointer's offset then, and Offset the flag's within FInternalData.
    struct FRegisteredFlag
    {
        int32_t Offset = -1;
        uint8_t Mask = 0;
        int32_t InternalData = -1;

        bool operator==(const FRegisteredFlag& Other) const = default;
    };
}

// The ModRM of [reg+disp8] with Reg as its reg field, any base but rsp (a SIB byte) and rbp.
static bool IsDisp8(uint8_t ModRm, uint8_t Reg)
{
    return (ModRm & 0xC0) == 0x40 && ((ModRm >> 3) & 0x07) == Reg && (ModRm & 0x07) != 0x04;
}

static uintptr_t SkipRexB(uintptr_t Site)
{
    return Byte(Site) == 0x41 ? Site + 1 : Site;
}

static bool IsSingleBit(uint8_t Value)
{
    return Value != 0 && (Value & (Value - 1)) == 0;
}

// Set by ResolveNatives where the build's FTickFunction is UE 4.24's (10.20's 0x28 bytes; 0x50 up to 10.10).
static bool bInternalDataLayout = false;

// The flag test among a function's first instructions (after its prologue's pushes and stack frame).
static TOptional<FRegisteredFlag> FlagTestAt(uintptr_t Function)
{
    for (uintptr_t Site = Function; Site < Function + 0x14; ++Site)
    {
        const uintptr_t Op = SkipRexB(Site);
        if (Byte(Op) == 0x80 && IsDisp8(Byte(Op + 1), 7) && Byte(Op + 3) == 0x00)
        {
            return FRegisteredFlag{ Byte(Op + 2), 0 };
        }
        if (Byte(Op) == 0xF6 && IsDisp8(Byte(Op + 1), 0) && IsSingleBit(Byte(Op + 3)))
        {
            return FRegisteredFlag{ Byte(Op + 2), Byte(Op + 3) };
        }
    }
    // 10.20's: mov reg, [rcx+InternalData] (48 8B, ModRM 01 reg 001), then within 0x14 bytes test byte ptr [reg],
    // Mask (F6, ModRM 00 000 reg).
    for (uintptr_t Site = Function; bInternalDataLayout && Site < Function + 0x14; ++Site)
    {
        const uint8_t ModRm = Byte(Site + 2);
        if (Byte(Site) != 0x48 || Byte(Site + 1) != 0x8B || (ModRm & 0xC7) != 0x41)
        {
            continue;
        }
        const uint8_t Reg = (ModRm >> 3) & 0x07;
        if (Reg == 0x04 || Reg == 0x05)
        {
            continue;
        }
        for (uintptr_t Test = Site + 4; Test < Site + 0x18; ++Test)
        {
            if (Byte(Test) == 0xF6 && Byte(Test + 1) == Reg && IsSingleBit(Byte(Test + 2)))
            {
                return FRegisteredFlag{ 0, Byte(Test + 2), Byte(Site + 3) };
            }
        }
    }
    return TOptional<FRegisteredFlag>();
}

// Whether [Begin, End) sets (bSet) or clears the flag: mov byte ptr [reg+Offset], 1 / 0, or or / and byte ptr
// [reg+Offset], Mask / ~Mask.
static bool WritesFlag(uintptr_t Begin, uintptr_t End, const FRegisteredFlag& Flag, bool bSet)
{
    // 10.20's, through FInternalData: or byte ptr [reg], Mask / and byte ptr [reg], ~Mask (ModRM 00, no SIB or rip).
    for (uintptr_t Site = Begin; Flag.InternalData >= 0 && Site + 3 <= End; ++Site)
    {
        const uint8_t ModRm = Byte(Site + 1);
        if (Byte(Site) == 0x80 && (ModRm & 0xC0) == 0x00 && ((ModRm >> 3) & 0x07) == (bSet ? 1 : 4) && (ModRm & 0x07) != 0x04 && (ModRm & 0x07) != 0x05
            && Byte(Site + 2) == static_cast<uint8_t>(bSet ? Flag.Mask : ~Flag.Mask))
        {
            return true;
        }
    }
    for (uintptr_t Site = Begin; Flag.InternalData < 0 && Site + 4 <= End; ++Site)
    {
        const uintptr_t Op = SkipRexB(Site);
        if (Byte(Op + 2) != static_cast<uint8_t>(Flag.Offset))
        {
            continue;
        }
        if (Flag.Mask == 0 && Byte(Op) == 0xC6 && IsDisp8(Byte(Op + 1), 0) && Byte(Op + 3) == (bSet ? 1 : 0))
        {
            return true;
        }
        if (Flag.Mask != 0 && Byte(Op) == 0x80 && IsDisp8(Byte(Op + 1), bSet ? 1 : 4) && Byte(Op + 3) == static_cast<uint8_t>(bSet ? Flag.Mask : ~Flag.Mask))
        {
            return true;
        }
    }
    return false;
}

static TArray<uintptr_t> CallTargets(uintptr_t Function, uintptr_t End)
{
    TArray<uintptr_t> Targets;
    for (const auto& [Call, Target] : Finder::DirectCalls(Function, End))
    {
        Targets.Add(Target);
    }
    return Targets;
}

static TArray<uintptr_t> CallingFunctions(uintptr_t Target)
{
    TArray<uintptr_t> Functions;
    for (const uintptr_t Site : Finder::CallsTo(Target, false))
    {
        if (const uintptr_t Function = Finder::FunctionStart(Site))
        {
            Functions.AddUnique(Function);
        }
    }
    return Functions;
}

// 16.00's (CL-15685441) RegisterTickFunction (0xE83608) calls IsTickFunctionRegistered (0xC20D2C) for the test: mov rdx,
// [rcx+20h] (InternalData); test rdx, rdx; jne; xor al, al; ret; mov al, 1; test byte ptr [rdx], al.
static TOptional<FRegisteredFlag> FlagTestOf(uintptr_t Function, uintptr_t End)
{
    TOptional<FRegisteredFlag> Tested = FlagTestAt(Function);
    if (!Tested && Finder::HasColdPieces())
    {
        const TArray<uintptr_t> Targets = CallTargets(Function, End);
        const uintptr_t Test = Targets.Num() > 0 ? Targets[0] : 0;
        if (Test && Byte(Test) == 0x48 && Byte(Test + 1) == 0x8B && Byte(Test + 2) == 0x51)
        {
            for (uintptr_t Site = Test + 4; Site < Test + 0x14 && !Tested; ++Site)
            {
                if (Byte(Site) == 0xB0 && IsSingleBit(Byte(Site + 1)) && Byte(Site + 2) == 0x84 && Byte(Site + 3) == 0x02)
                {
                    Tested = FRegisteredFlag{ 0, Byte(Site + 1), Byte(Test + 3) };
                }
            }
        }
    }
    return Tested;
}

// Core's tick functions' vtable: the build's FTickFunction vtable with Core's ExecuteTick and DiagnosticMessage.
// Four slots are copied: the build's three (destructor, ExecuteTick, DiagnosticMessage), and a later engine's
// DiagnosticContext where there is one.
static constexpr int32_t VTableSlots = 4;
static void* CoreVTable[VTableSlots] = {};
static bool bCoreVTableMade = false;

bool FTickFunction::ResolveNatives()
{
    static TOptional<bool> bResolved;
    if (bResolved)
    {
        return bResolved.GetValue();
    }
    bResolved = false;
    UScriptStruct* const Struct = FTickFunction::StaticStruct();
    bInternalDataLayout = Struct && Struct->GetStructureSize() <= 0x30;

    // FTickTaskManager::Get makes the manager on first use, and its constructor registers the "dumpticks" console
    // command: 5.40 inlines the constructor into Get (0x28A8720), 3.2 and 1.8.1 call it (3.2's Get 0x23D00D0, 1.8.1's
    // 0x24C38F0). Get is one of the functions holding the string, or calls one. Every FTickFunction function that
    // reaches its level's tick functions through the manager calls Get first:
    //   UnRegisterTickFunction (5.40 0x28C8850, 3.2 0x23D9FA0, 1.8.1 0x24CDAD0): if (bRegistered) { Get();
    //     TickTaskLevel->RemoveTickFunction(this); bRegistered = false; }, two calls and nothing else;
    //   RegisterTickFunction(ULevel*) (5.40 0x28BC9B0, 3.2 0x23D6A60, 1.8.1 0x24C9530): if (!bRegistered) { Get(); ...
    //     add it to the level's TickTaskLevel; bRegistered = true; }.
    // SetTickFunctionEnable(bool) (5.40 0x28C3610, 3.2 0x23D9190) calls RemoveTickFunction and AddTickFunction on its
    // TickTaskLevel when registered, without Get. All three test bRegistered first.
    TSet<uintptr_t> Holders;
    for (const uintptr_t Ref : Finder::StringRefs(L"Dumps all tick functions registered with FTickTaskManager to log."))
    {
        if (const uintptr_t Function = Finder::FunctionStart(Ref))
        {
            Holders.Add(Function);
        }
    }
    // A holder many functions call is Get itself (5.40's, 9 callers); one called from a function or two is the
    // constructor (Get, and 3.2's tick test), or a tick test with Get inlined, whose callers are looked at instead.
    TSet<uintptr_t> Getters;
    for (const uintptr_t Holder : Holders)
    {
        const TArray<uintptr_t> Callers = CallingFunctions(Holder);
        if (Callers.Num() >= 3)
        {
            Getters.Add(Holder);
        }
        else
        {
            for (const uintptr_t Caller : Callers)
            {
                Getters.Add(Caller);
            }
        }
    }

    TSet<uintptr_t> UnRegisters;
    TSet<uintptr_t> Registers;
    uintptr_t Remove = 0;
    TOptional<FRegisteredFlag> Flag;
    bool bConsistent = true;
    for (const uintptr_t Get : Getters)
    {
        for (const uintptr_t Function : CallingFunctions(Get))
        {
            const uintptr_t End = Finder::FunctionEnd(Function);
            const TOptional<FRegisteredFlag> Tested = End ? FlagTestOf(Function, End) : TOptional<FRegisteredFlag>();
            if (!Tested)
            {
                continue;
            }
            TArray<uintptr_t> Targets = CallTargets(Function, End);
            // 16.20's (CL-15987165) UnRegisterTickFunction (0x287E404) calls IsTickFunctionRegistered (0xF02934) too.
            if (Finder::HasColdPieces() && Targets.Num() == 3 && !FlagTestAt(Function))
            {
                Targets.RemoveAt(0);
            }
            if (End - Function <= 0x40 && Targets.Num() == 2 && Targets[0] == Get && WritesFlag(Function, End, Tested.GetValue(), false))
            {
                bConsistent &= (!Flag || Flag.GetValue() == Tested.GetValue()) && (!Remove || Remove == Targets[1]);
                Flag = Tested;
                Remove = Targets[1];
                UnRegisters.Add(Function);
            }
            else if (End - Function <= 0x100 && Targets.Contains(Get) && WritesFlag(Function, End, Tested.GetValue(), true)
                && !WritesFlag(Function, End, Tested.GetValue(), false))
            {
                Registers.Add(Function);
            }
        }
    }
    // The Register candidates test the same flag.
    TArray<uintptr_t> OtherFlags;
    for (const uintptr_t Function : Registers)
    {
        if (!Flag || FlagTestOf(Function, Finder::FunctionEnd(Function)) != Flag)
        {
            OtherFlags.Add(Function);
        }
    }
    for (const uintptr_t Function : OtherFlags)
    {
        Registers.Remove(Function);
    }

    TSet<uintptr_t> Enables;
    for (const uintptr_t Function : Remove ? CallingFunctions(Remove) : TArray<uintptr_t>())
    {
        const uintptr_t End = Finder::FunctionEnd(Function);
        // 10.20's (0x34A5960) is 0x8B bytes: it reaches the flag through FInternalData.
        if (!End || End - Function > (bInternalDataLayout ? 0xC0u : 0x80u) || FlagTestAt(Function) != Flag || UnRegisters.Contains(Function))
        {
            continue;
        }
        const TArray<uintptr_t> Targets = CallTargets(Function, End);
        const bool bCallsGet = Targets.ContainsByPredicate([&](uintptr_t Target) { return Getters.Contains(Target); });
        const bool bCallsOther = Targets.ContainsByPredicate([&](uintptr_t Target) { return Target != Remove; });
        if (!bCallsGet && bCallsOther)
        {
            Enables.Add(Function);
        }
    }
    // 16.10 (CL-15913292): UpdateTickIntervalAndCoolDown (0x5EC8EB0) tests the flag there too and reschedules through a function of
    // its own; SetTickFunctionEnable (0xB97918) calls the AddTickFunction (0xFC2B00) that RegisterTickFunction does.
    if (Enables.Num() > 1 && Registers.Num() == 1)
    {
        const TArray<uintptr_t> RegisterTargets = CallTargets(*Registers.begin(), Finder::FunctionEnd(*Registers.begin()));
        TArray<uintptr_t> Others;
        for (const uintptr_t Function : Enables)
        {
            const TArray<uintptr_t> Targets = CallTargets(Function, Finder::FunctionEnd(Function));
            if (!Targets.ContainsByPredicate([&](uintptr_t Target) { return Target != Remove && !Getters.Contains(Target) && RegisterTargets.Contains(Target); }))
            {
                Others.Add(Function);
            }
        }
        for (const uintptr_t Function : Others.Num() == Enables.Num() - 1 ? Others : TArray<uintptr_t>())
        {
            Enables.Remove(Function);
        }
    }
    // 1.7.2 CL-3700114's SetTickFunctionEnable (0x243F7E0, from AActor::SetActorTickEnabled 0x1ED4B40) calls
    // RemoveTickFunction (0x243DF10) and tail-jumps to AddTickFunction (jmp 0x2431570), so its only call is the remove.
    for (const uintptr_t Function : Enables.Num() == 0 && Remove ? CallingFunctions(Remove) : TArray<uintptr_t>())
    {
        const uintptr_t End = Finder::FunctionEnd(Function);
        if (!End || End - Function > (bInternalDataLayout ? 0xC0u : 0x80u) || FlagTestAt(Function) != Flag || UnRegisters.Contains(Function))
        {
            continue;
        }
        bool bCallsGet = false;
        bool bBranchesElsewhere = false;
        for (const auto& [Site, Target] : Finder::DecodedDirectBranches(Function))
        {
            bCallsGet |= Getters.Contains(Target);
            bBranchesElsewhere |= Byte(Site) == 0xE9 && Target != Remove && Finder::FunctionStart(Target) == Target;
        }
        if (!bCallsGet && bBranchesElsewhere)
        {
            Enables.Add(Function);
        }
    }

    const auto Rva = [](uintptr_t Address) { return Address ? Address - Finder::ImageBase() : 0; };
    if (!bConsistent || UnRegisters.Num() != 1 || Registers.Num() != 1 || Enables.Num() != 1 || !Flag)
    {
        UE_LOG(LogTick, Error, TEXT("Finder: FTickFunction's registration not found (\"dumpticks\" in %d functions, %d getters; %d UnRegisterTickFunction, %d RegisterTickFunction, %d SetTickFunctionEnable%s): Core's tick functions aren't used"),
            Holders.Num(), Getters.Num(), UnRegisters.Num(), Registers.Num(), Enables.Num(), bConsistent ? TEXT("") : TEXT(", their bRegistered tests differ"));
        return false;
    }
    Natives::FTickFunction_UnRegisterTickFunction = reinterpret_cast<decltype(Natives::FTickFunction_UnRegisterTickFunction)>(*UnRegisters.begin());
    Natives::FTickFunction_RegisterTickFunction = reinterpret_cast<decltype(Natives::FTickFunction_RegisterTickFunction)>(*Registers.begin());
    Natives::FTickFunction_SetTickFunctionEnable = reinterpret_cast<decltype(Natives::FTickFunction_SetTickFunctionEnable)>(*Enables.begin());
    Natives::FTickFunction_bRegistered = Flag->Offset;
    Natives::FTickFunction_bRegisteredMask = Flag->Mask;
    Natives::FTickFunction_InternalData = Flag->InternalData;
    UE_LOG(LogTick, Log, TEXT("Finder: FTickFunction::RegisterTickFunction 0x%llX, UnRegisterTickFunction 0x%llX, SetTickFunctionEnable 0x%llX, bRegistered +0x%X%s%s"),
        Rva(*Registers.begin()), Rva(*UnRegisters.begin()), Rva(*Enables.begin()), Flag->Offset, *(Flag->Mask ? FString::Printf(TEXT(" mask 0x%X"), Flag->Mask) : FString()),
        *(Flag->InternalData >= 0 ? FString::Printf(TEXT(" of FInternalData (+0x%X)"), Flag->InternalData) : FString()));
    bResolved = true;
    return true;
}

void FTickFunction::RegisterTickFunction(ULevel* Level)
{
    Natives::FTickFunction_RegisterTickFunction(this, Level);
}

void FTickFunction::UnRegisterTickFunction()
{
    Natives::FTickFunction_UnRegisterTickFunction(this);
}

void FTickFunction::SetTickFunctionEnable(bool bInEnabled)
{
    Natives::FTickFunction_SetTickFunctionEnable(this, bInEnabled);
}

bool FTickFunction::IsTickFunctionRegistered() const
{
    const uint8_t* Flags = reinterpret_cast<const uint8_t*>(this);
    if (Natives::FTickFunction_InternalData >= 0)
    {
        Flags = *reinterpret_cast<const uint8_t* const*>(Flags + Natives::FTickFunction_InternalData);
        if (!Flags)
        {
            return false;
        }
    }
    const uint8_t Value = Flags[Natives::FTickFunction_bRegistered];
    return Natives::FTickFunction_bRegisteredMask ? (Value & Natives::FTickFunction_bRegisteredMask) != 0 : Value != 0;
}

FCoreTickFunction* FCoreTickFunction::OwnerOf(uint8_t* Struct)
{
    // The owner follows the struct, 8-aligned.
    const int32_t Size = FTickFunction::StaticStruct()->GetStructureSize();
    return *reinterpret_cast<FCoreTickFunction**>(Struct + ((Size + 7) & ~7));
}

void FCoreTickFunction::ExecuteTickThunk(uint8_t* This, float DeltaTime, int32_t, int32_t, const void*)
{
    OwnerOf(This)->ExecuteTick(DeltaTime);
}

FString* FCoreTickFunction::DiagnosticMessageThunk(uint8_t* This, FString* Result)
{
    // A virtual returning FString: the caller's buffer comes after this, and is returned.
    return new (Result) FString(OwnerOf(This)->DiagnosticMessage());
}

bool FCoreTickFunction::Initialize()
{
    if (Storage)
    {
        return true;
    }
    UScriptStruct* Struct = FTickFunction::ResolveNatives() ? FTickFunction::StaticStruct() : nullptr;
    const int32_t Size = Struct ? Struct->GetStructureSize() : 0;
    if (Size <= Natives::FTickFunction_bRegistered || Size < 0x10)
    {
        return false;
    }

    // The engine's constructor (TCppStructOps<FTickFunction>::Construct, 5.40 0x28933B0: vtable, tick groups, the
    // flags, Enabled, LastTickGameTimeSeconds -1), then Core's vtable over the build's.
    const int32_t OwnerOffset = (Size + 7) & ~7;
    Storage = static_cast<uint8_t*>(std::calloc(1, OwnerOffset + sizeof(FCoreTickFunction*)));
    Struct->InitializeStruct(Storage);
    void** const BuildVTable = *reinterpret_cast<void***>(Storage);
    if (!BuildVTable || !Finder::IsReadable(BuildVTable, sizeof(void*) * VTableSlots) || GetTickFunction()->IsTickFunctionRegistered())
    {
        UE_LOG(LogTick, Error, TEXT("FTickFunction: the build's struct wasn't constructed (vtable 0x%llx), Core's tick functions aren't used"), reinterpret_cast<uintptr_t>(BuildVTable));
        std::free(Storage);
        Storage = nullptr;
        return false;
    }
    if (!bCoreVTableMade)
    {
        bCoreVTableMade = true;
        FMemory::Memcpy(CoreVTable, BuildVTable, sizeof(CoreVTable));
        CoreVTable[1] = reinterpret_cast<void*>(&ExecuteTickThunk);
        CoreVTable[2] = reinterpret_cast<void*>(&DiagnosticMessageThunk);
    }
    *reinterpret_cast<void***>(Storage) = CoreVTable;
    *reinterpret_cast<FCoreTickFunction**>(Storage + OwnerOffset) = this;
    return true;
}

FCoreTickFunction::~FCoreTickFunction()
{
    if (!Storage)
    {
        return;
    }
    // While the engine exits its tick task manager and levels go first (and a process ending leaves this to the OS).
    if (Natives::GIsRequestingExit && *Natives::GIsRequestingExit)
    {
        return;
    }
    // ~FTickFunction (through the struct's DestroyStruct) unregisters it as well; it is unregistered first so the
    // engine's destructor runs on a function no level holds.
    GetTickFunction()->UnRegisterTickFunction();
    FTickFunction::StaticStruct()->DestroyStruct(Storage);
    std::free(Storage);
    Storage = nullptr;
}
