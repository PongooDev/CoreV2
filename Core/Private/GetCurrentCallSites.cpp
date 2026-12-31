#include "pch.h"
#include "Finder.h"
#include "Log.h"
#include "Natives.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <string>
#include <vector>

extern "C"
{
#include "../../ThirdParty/MinHook/src/hde/hde64.h"
}

static constexpr uint32_t VolatileRegisters = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11);
static constexpr int32_t Rcx = 1;
static constexpr int32_t Rsp = 4;
static constexpr int32_t Rbp = 5;
namespace
{

    struct FOperand
    {
        bool bMemory = false;
        int32_t Register = -1;
        int32_t Base = -1;
        int32_t Displacement = 0;
        bool bHasDisplacement = false;
    };

    struct FState
    {
        uint32_t Held = 0;
        uint32_t VTables = 0;
        std::set<std::pair<int32_t, int32_t>> Slots;

        std::string Key() const
        {
            std::string Result = std::to_string(Held) + ":" + std::to_string(VTables);
            for (const auto& [Base, Offset] : Slots)
            {
                Result += ":" + std::to_string(Base) + "/" + std::to_string(Offset);
            }
            return Result;
        }

        bool Empty() const { return !Held && !VTables && Slots.empty(); }
    };

    struct FUse
    {
        enum EKind { Offset, VirtualCall, Call } Kind;
        uintptr_t Value;
    };

    struct FVotes
    {
        int32_t GoalManager = 0;
        int32_t Director = 0;
        int32_t Other = 0;
        // Calls of AFortAIDirector::StopEncounter (Natives::AFortAIDirector_StopEncounter) with the result as `this`.
        int32_t StopEncounters = 0;
    };

    struct FContext
    {
        uintptr_t Stub = 0;
        void** GoalManagerVTable = nullptr;
        void** DirectorVTable = nullptr;
        int32_t GoalManagerSize = 0;
        int32_t DirectorSize = 0;
        int32_t ActorSize = 0;
        int32_t ActorSlots = 0;
        int32_t DirectorSlots = 0;
        std::map<uintptr_t, FVotes> Footprints;
    };
}

static FOperand RmOperand(const hde64s& Instruction)
{
    FOperand Operand;
    if (Instruction.modrm_mod == 3)
    {
        Operand.Register = Instruction.modrm_rm | (Instruction.rex_b << 3);
        return Operand;
    }

    Operand.bMemory = true;
    if (Instruction.modrm_rm == 4)
    {
        Operand.Base = Instruction.sib_base == 5 && Instruction.modrm_mod == 0 ? -1 : (Instruction.sib_base | (Instruction.rex_b << 3));
    }
    else if (Instruction.modrm_rm == 5 && Instruction.modrm_mod == 0)
    {
        Operand.Base = -1;
    }
    else
    {
        Operand.Base = Instruction.modrm_rm | (Instruction.rex_b << 3);
    }

    if (Instruction.flags & F_DISP8)
    {
        Operand.Displacement = static_cast<int8_t>(Instruction.disp.disp8);
        Operand.bHasDisplacement = true;
    }
    else if (Instruction.flags & F_DISP32)
    {
        Operand.Displacement = static_cast<int32_t>(Instruction.disp.disp32);
        Operand.bHasDisplacement = true;
    }
    return Operand;
}

static int32_t RegOperand(const hde64s& Instruction)
{
    return Instruction.modrm_reg | (Instruction.rex_r << 3);
}

static bool IsStackBase(int32_t Base)
{
    return Base == Rsp || Base == Rbp;
}

static bool IsTrivial(uintptr_t Function)
{
    return Finder::BodyIs(Function, { 0xC3 })
        || Finder::BodyIs(Function, { 0x33, 0xC0, 0xC3 })
        || Finder::BodyIs(Function, { 0x32, 0xC0, 0xC3 })
        || Finder::BodyIs(Function, { 0xB0, 0x01, 0xC3 })
        || Finder::BodyIs(Function, { 0xC2, 0x00, 0x00 })
        || Finder::BodyIs(Function, { 0x48, 0x33, 0xC0, 0xC3 });
}

// call [r+GetWorld*8] (6 bytes, any base but rsp) at Address.
static bool IsGetWorldCall(const uint8_t* Bytes, int32_t GetWorldIndex)
{
    return Bytes[0] == 0xFF && (Bytes[1] & 0xF8) == 0x90 && (Bytes[1] & 0x07) != 0x04 && *reinterpret_cast<const int32_t*>(Bytes + 2) == GetWorldIndex * 8;
}

// Whether the instruction writes the register.
static bool WritesRegister(const hde64s& Instruction, int32_t Register)
{
    const uint8_t Opcode = Instruction.opcode;
    const bool bTwoByte = Opcode == 0x0F;
    const int32_t ShortRegister = (Opcode & 7) | (Instruction.rex_b << 3);
    if (!bTwoByte && ((Opcode >= 0xB8 && Opcode <= 0xBF) || (Opcode >= 0x58 && Opcode <= 0x5F) || (Opcode >= 0x91 && Opcode <= 0x97)) && ShortRegister == Register)
    {
        return true;
    }
    if (!(Instruction.flags & F_MODRM))
    {
        return false;
    }
    const FOperand Rm = RmOperand(Instruction);
    // reg is the destination: mov, lea, the ALU r, r/m forms, movzx/movsx/cmov/imul.
    const bool bRegDestination = bTwoByte
        ? (Instruction.opcode2 == 0xB6 || Instruction.opcode2 == 0xB7 || Instruction.opcode2 == 0xBE || Instruction.opcode2 == 0xBF || Instruction.opcode2 == 0xAF || (Instruction.opcode2 >= 0x40 && Instruction.opcode2 <= 0x4F))
        : (Opcode == 0x8B || Opcode == 0x8D || Opcode == 0x63 || Opcode == 0x69 || Opcode == 0x6B || (Opcode < 0x40 && (Opcode & 7) == 3 && Opcode != 0x3B) || Opcode == 0x87);
    // r/m (a register) is the destination: mov, the ALU r/m, r forms, the immediate, shift and unary groups.
    const bool bRmDestination = !bTwoByte && !Rm.bMemory
        && (Opcode == 0x89 || Opcode == 0x87 || (Opcode < 0x40 && (Opcode & 7) == 1 && Opcode != 0x39) || ((Opcode == 0x81 || Opcode == 0x83) && Instruction.modrm_reg != 7) || Opcode == 0xC7
            || Opcode == 0xC1 || Opcode == 0xD1 || Opcode == 0xD3 || (Opcode == 0xF7 && Instruction.modrm_reg > 1) || (Opcode == 0xFF && Instruction.modrm_reg <= 1));
    return (bRegDestination && RegOperand(Instruction) == Register) || (bRmDestination && Rm.Register == Register);
}

// The world kept in a callee-saved register from the function's start: 13.00 AFortPawn::PossessedBy (0x277F4B0) does
// "call [rax+150h]; mov r12, rax" first and ends with "mov rcx, r12; call GetCurrent" (0x277F8AB) before
// AFortAIDirector::RegisterPawn. Every write into that register before the site is GetWorld's result: one a branch in
// 13.00's AFortMission_RiftSpawners::SetCalendarAllowsActive (0x253B1C0), whose off branch (0x253B2B3) has the director
// stop spawning (DelayedStopSpawningAndDespawnAI) and whose on branch (0x253B357) lets it spawn again (ToggleAISpawning).
// Classifying only the first left a map's Creature rifts without Creatures once they had been switched off.
// AFortGameMode::GetFriendlyActors (13.00 0x22E9EA0, 13.20 0x2370B80, 5.41-12.61 alike) first hands the world to its
// controller iterator: "call [rax+150h]; mov rcx, rax; lea rdx, [rsp+20h]; mov r12, rax" (GetCurrent at 0x22E9FF9). No
// other instruction is allowed there: 13.00's AI bot affiliation (0x1C95AB0) stores the world later and asks for the bot
// manager (0x1C95B35), whose members the votes can't tell from the director's.
static bool IsWorldInCalleeSavedRegister(uintptr_t Site, uintptr_t Begin, int32_t GetWorldIndex)
{
    constexpr uint32_t CalleeSaved = (1u << 3) | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 12) | (1u << 13) | (1u << 14) | (1u << 15);
    const uint8_t* Move = reinterpret_cast<const uint8_t*>(Site - 3);
    if (!Begin || Begin >= Site || (Move[0] != 0x48 && Move[0] != 0x49) || Move[1] != 0x8B || (Move[2] & 0xF8) != 0xC8)
    {
        return false;
    }
    const int32_t Saved = (Move[2] & 7) | (Move[0] == 0x49 ? 8 : 0);
    if (!(CalleeSaved & (1u << Saved)))
    {
        return false;
    }

    int32_t WorldStores = 0;
    bool bWorldInRax = false;
    for (uintptr_t Address = Begin; Address < Site - 3;)
    {
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR))
        {
            return false;
        }
        const uint8_t Opcode = Instruction.opcode;
        const bool bTwoByte = Opcode == 0x0F;
        if (WritesRegister(Instruction, Saved))
        {
            // mov Saved, rax while rax still holds the result of call [r+GetWorld*8].
            const bool bWorldStore = (Instruction.flags & F_MODRM) && !RmOperand(Instruction).bMemory
                && ((Opcode == 0x8B && RegOperand(Instruction) == Saved && RmOperand(Instruction).Register == 0)
                    || (Opcode == 0x89 && RmOperand(Instruction).Register == Saved && RegOperand(Instruction) == 0));
            if (!bWorldStore || Instruction.rex_w == 0 || !bWorldInRax)
            {
                return false;
            }
            ++WorldStores;
        }
        const bool bKeepsRax = !bTwoByte && (Instruction.flags & F_MODRM)
            && ((Opcode == 0x8B && RegOperand(Instruction) == Rcx && !RmOperand(Instruction).bMemory && RmOperand(Instruction).Register == 0)
                || (Opcode == 0x8D && RegOperand(Instruction) != 0 && RmOperand(Instruction).Base == Rsp));
        bWorldInRax = IsGetWorldCall(reinterpret_cast<const uint8_t*>(Address), GetWorldIndex) || (bWorldInRax && bKeepsRax);
        Address += Length;
    }
    return WorldStores > 0;
}

// The end of the instruction before the register saves (mov [rsp+disp8|disp32], r64) that end at Address.
static uintptr_t BeforeRegisterSaves(uintptr_t Address)
{
    while (true)
    {
        const uint8_t* Save8 = reinterpret_cast<const uint8_t*>(Address - 5);
        const uint8_t* Save32 = reinterpret_cast<const uint8_t*>(Address - 8);
        if ((Save8[0] == 0x48 || Save8[0] == 0x4C) && Save8[1] == 0x89 && (Save8[2] & 0xC7) == 0x44 && Save8[3] == 0x24)
        {
            Address -= 5;
        }
        else if ((Save32[0] == 0x48 || Save32[0] == 0x4C) && Save32[1] == 0x89 && (Save32[2] & 0xC7) == 0x84 && Save32[3] == 0x24)
        {
            Address -= 8;
        }
        else
        {
            return Address;
        }
    }
}

// The world kept in a stack slot and read back into a callee-saved register before the call: 10.40 (CL-9380822)
// ABuildingActor's damage handling (0x136A8B0) does "call [rax+140h]; mov [rbp+180h], rax", uses r13 for other values
// meanwhile, reads the slot into it again (0x136B041, 0x136B165) and ends with "mov rcx, r13; call GetCurrent"
// (0x136B340). The slot is the one the last write into that register before the call reads.
static bool FindSlotOfCalleeSavedRegister(uintptr_t Site, uintptr_t Begin, int32_t& OutBase, int32_t& OutDisplacement)
{
    constexpr uint32_t CalleeSaved = (1u << 3) | (1u << 6) | (1u << 7) | (1u << 12) | (1u << 13) | (1u << 14) | (1u << 15);
    const uint8_t* Move = reinterpret_cast<const uint8_t*>(Site - 3);
    if (!Begin || Begin >= Site || (Move[0] != 0x48 && Move[0] != 0x49) || Move[1] != 0x8B || (Move[2] & 0xF8) != 0xC8)
    {
        return false;
    }
    const int32_t Saved = (Move[2] & 7) | (Move[0] == 0x49 ? 8 : 0);
    if (!(CalleeSaved & (1u << Saved)))
    {
        return false;
    }

    bool bFound = false;
    for (uintptr_t Address = Begin; Address < Site - 3;)
    {
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR))
        {
            return false;
        }
        if (WritesRegister(Instruction, Saved))
        {
            const FOperand Slot = (Instruction.flags & F_MODRM) ? RmOperand(Instruction) : FOperand{};
            bFound = Instruction.opcode == 0x8B && Instruction.rex_w && Slot.bMemory && Slot.bHasDisplacement && IsStackBase(Slot.Base);
            OutBase = Slot.Base;
            OutDisplacement = Slot.Displacement;
        }
        Address += Length;
    }
    return bFound;
}

static bool IsGetCurrentOfWorld(uintptr_t Site, uintptr_t Begin, int32_t GetWorldIndex)
{
    if (GetWorldIndex < 0)
    {
        return false;
    }
    // GetCurrent(GetWorld()): call [r+GetWorld]; mov rcx, rax; call GetCurrent.
    const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Site - 9);
    if (IsGetWorldCall(Bytes, GetWorldIndex) && Bytes[6] == 0x48 && Bytes[7] == 0x8B && Bytes[8] == 0xC8)
    {
        return true;
    }
    // The null-checked world: call [r+GetWorld]; test rax, rax; jz ...; mov rcx, rax; [mov [rsp+disp8|disp32], r64;] call
    // GetCurrent. 8.20 (CL-5625478) AFortMission_RiftSpawners' rift removal (0x1359B50, 8.30 0x1419360) saves rbp to its
    // home slot between the two. 9.20/9.21 save with a disp32 (mov [rsp+90h], rsi) in the mission's rift overlap handler,
    // which starts the rift's encounter as a player comes in range (9.21 CL-6922310 0x165C6C0, site 0x165C765; 9.20
    // 0x166AF10, 0x166AFB5): unclassified, a Creature Spawner's rift never started its encounter (#721).
    // 13.00 AFortPlayerControllerZone::SlowPeriodicUpdate (0x282FE40, site 0x282FE6D) saves one register before the mov
    // and two after it.
    const uintptr_t MoveRcx = BeforeRegisterSaves(Site) - 3;
    const uint8_t* Move = reinterpret_cast<const uint8_t*>(MoveRcx);
    if (Move[0] == 0x48 && Move[1] == 0x8B && Move[2] == 0xC8)
    {
        const uintptr_t JzEnd = BeforeRegisterSaves(MoveRcx);
        const uint8_t* Jz32 = reinterpret_cast<const uint8_t*>(JzEnd - 6);
        const uint8_t* Jz8 = reinterpret_cast<const uint8_t*>(JzEnd - 2);
        const uintptr_t Test = Jz32[0] == 0x0F && Jz32[1] == 0x84 ? JzEnd - 9 : Jz8[0] == 0x74 ? JzEnd - 5 : 0;
        const uint8_t* TestBytes = reinterpret_cast<const uint8_t*>(Test);
        if (Test && TestBytes[0] == 0x48 && TestBytes[1] == 0x85 && TestBytes[2] == 0xC0 && IsGetWorldCall(reinterpret_cast<const uint8_t*>(Test - 6), GetWorldIndex))
        {
            return true;
        }
    }
    // The world kept in a stack slot from the function's start: 6.22 (CL-4543176) ABuildingActor's damage handling
    // (0xD298E0) does "call [rax+140h]; mov [rbp-60h], rax" first, and ends with "mov rcx, [rbp-60h]; call
    // GetCurrent" (0xD2A259), where 6.21 (0xD278F0) called GetWorld again. The slot is read just before the call
    // (mov rcx, [rbp|rsp+disp8|disp32]), and the only store into it before the site is GetWorld's result.
    int32_t SlotBase = -1;
    int32_t SlotDisplacement = 0;
    const uint8_t* RbpDisp8 = reinterpret_cast<const uint8_t*>(Site - 4);   // 48 8B 4D disp8
    const uint8_t* RspDisp8 = reinterpret_cast<const uint8_t*>(Site - 5);   // 48 8B 4C 24 disp8
    const uint8_t* RbpDisp32 = reinterpret_cast<const uint8_t*>(Site - 7);  // 48 8B 8D disp32
    const uint8_t* RspDisp32 = reinterpret_cast<const uint8_t*>(Site - 8);  // 48 8B 8C 24 disp32
    if (RbpDisp8[0] == 0x48 && RbpDisp8[1] == 0x8B && RbpDisp8[2] == 0x4D)
    {
        SlotBase = Rbp;
        SlotDisplacement = static_cast<int8_t>(RbpDisp8[3]);
    }
    else if (RspDisp8[0] == 0x48 && RspDisp8[1] == 0x8B && RspDisp8[2] == 0x4C && RspDisp8[3] == 0x24)
    {
        SlotBase = Rsp;
        SlotDisplacement = static_cast<int8_t>(RspDisp8[4]);
    }
    else if (RbpDisp32[0] == 0x48 && RbpDisp32[1] == 0x8B && RbpDisp32[2] == 0x8D)
    {
        SlotBase = Rbp;
        SlotDisplacement = *reinterpret_cast<const int32_t*>(RbpDisp32 + 3);
    }
    else if (RspDisp32[0] == 0x48 && RspDisp32[1] == 0x8B && RspDisp32[2] == 0x8C && RspDisp32[3] == 0x24)
    {
        SlotBase = Rsp;
        SlotDisplacement = *reinterpret_cast<const int32_t*>(RspDisp32 + 4);
    }
    if (SlotBase < 0 && IsWorldInCalleeSavedRegister(Site, Begin, GetWorldIndex))
    {
        return true;
    }
    if (SlotBase < 0 && !FindSlotOfCalleeSavedRegister(Site, Begin, SlotBase, SlotDisplacement))
    {
        return false;
    }
    if (!Begin || Begin >= Site)
    {
        return false;
    }
    int32_t WorldStores = 0;
    for (uintptr_t Address = Begin; Address < Site;)
    {
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR))
        {
            return false;
        }
        if (Instruction.opcode == 0x89 && (Instruction.flags & F_MODRM))
        {
            const FOperand Rm = RmOperand(Instruction);
            if (Rm.bMemory && Rm.Base == SlotBase && Rm.Displacement == SlotDisplacement)
            {
                const uint8_t* Before = reinterpret_cast<const uint8_t*>(Address - 6);
                if (RegOperand(Instruction) != 0 || Instruction.rex_w == 0 || !IsGetWorldCall(Before, GetWorldIndex))
                {
                    return false;
                }
                ++WorldStores;
            }
        }
        Address += Length;
    }
    return WorldStores == 1;
}

// 5.0+ (UE 4.21) inlines AFortAIGoalManager::FindAssignment into the lookup of an encounter's primary assignment (5.30
// 0xA5CB10, 5.21 0xA4B640), which the encounter's spawn queries, its EQS contexts and its query description use:
//     mov rbx, rcx; call GetCurrent; test rax, rax; jz ...; mov rdi, [rbx+EncounterAssignments]; movsxd rax, [rbx+...+8]
// GetCurrent's result is only null-checked, so the votes see nothing; what marks it is the world context (the encounter,
// saved in a callee-saved register just before the call) having its EncounterAssignments read afterwards. 1.1-4.5 call
// FindAssignment with the goal manager (4.5 0x8DA090 -> 0x911A50), which the votes already classify.
static bool ReadsEncounterAssignmentsOfContext(uintptr_t Site, uintptr_t End, int32_t EncounterAssignmentsOffset)
{
    constexpr uint32_t CalleeSaved = (1u << 3) | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 12) | (1u << 13) | (1u << 14) | (1u << 15);
    const uint8_t* Before = reinterpret_cast<const uint8_t*>(Site - 3);
    if (EncounterAssignmentsOffset < 0 || (Before[0] != 0x48 && Before[0] != 0x4C) || Before[1] != 0x8B || (Before[2] & 0xC7) != 0xC1)
    {
        return false;
    }
    const int32_t Saved = ((Before[2] >> 3) & 7) | (Before[0] == 0x4C ? 8 : 0);
    if (!(CalleeSaved & (1u << Saved)))
    {
        return false;
    }

    for (uintptr_t Address = Site + 5; Address < End && Address < Site + 0x100;)
    {
        hde64s Instruction{};
        const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
        if (!Length || (Instruction.flags & F_ERROR))
        {
            return false;
        }
        if (Instruction.flags & F_MODRM)
        {
            const FOperand Rm = RmOperand(Instruction);
            if (Rm.bMemory && Rm.Base == Saved && Rm.bHasDisplacement
                && (Rm.Displacement == EncounterAssignmentsOffset || Rm.Displacement == EncounterAssignmentsOffset + 8))
            {
                return true;
            }
            // mov/lea into the saved register: it no longer holds the encounter.
            if (Instruction.opcode != 0x0F && (Instruction.opcode == 0x8B || Instruction.opcode == 0x8D) && RegOperand(Instruction) == Saved)
            {
                return false;
            }
        }
        if (Instruction.opcode == 0xC3 || Instruction.opcode == 0xC2)
        {
            return false;
        }
        Address += Length;
    }
    return false;
}

static uintptr_t VTableAt(void** VTable, int32_t Index)
{
    const uintptr_t Entry = VTable ? reinterpret_cast<uintptr_t>(VTable[Index]) : 0;
    return Entry >= Finder::TextBegin() && Entry < Finder::TextEnd() ? Entry : 0;
}

static std::vector<FUse> Walk(uintptr_t Start, uintptr_t FunctionBegin, uintptr_t FunctionEnd, int32_t SeedRegister)
{
    std::vector<FUse> Uses;
    FState Seed;
    Seed.Held = 1u << SeedRegister;
    std::vector<std::pair<uintptr_t, FState>> Work{ { Start, Seed } };
    std::set<std::pair<uintptr_t, std::string>> Seen;
    int32_t Steps = 0;

    while (!Work.empty() && Steps < 1500)
    {
        auto [Address, State] = Work.back();
        Work.pop_back();
        while (Address >= FunctionBegin && Address < FunctionEnd && !State.Empty() && Steps < 1500)
        {
            if (!Seen.insert({ Address, State.Key() }).second)
            {
                break;
            }
            ++Steps;

            hde64s Instruction{};
            const uint32_t Length = hde64_disasm(reinterpret_cast<const void*>(Address), &Instruction);
            if (!Length || (Instruction.flags & F_ERROR))
            {
                break;
            }
            const uintptr_t Next = Address + Length;
            const uint8_t Opcode = Instruction.opcode;
            const bool bTwoByte = Opcode == 0x0F;
            const bool bModRm = (Instruction.flags & F_MODRM) != 0;
            const FOperand Rm = bModRm ? RmOperand(Instruction) : FOperand{};
            const int32_t Reg = bModRm ? RegOperand(Instruction) : -1;

            const bool bCallOrJump = (!bTwoByte && (Opcode == 0xE8 || Opcode == 0xE9 || Opcode == 0xEB)) || (!bTwoByte && Opcode == 0xFF && (Instruction.modrm_reg == 2 || Instruction.modrm_reg == 4));
            if (!bCallOrJump && Rm.bMemory && Rm.Base >= 0 && !IsStackBase(Rm.Base) && (State.Held & (1u << Rm.Base)) && Rm.bHasDisplacement)
            {
                Uses.push_back({ FUse::Offset, static_cast<uint32_t>(Rm.Displacement) });
            }

            const auto Discard = [&State](int32_t Register)
            {
                State.Held &= ~(1u << Register);
                State.VTables &= ~(1u << Register);
            };

            if (!bTwoByte && Opcode == 0x8B && Rm.bMemory && !Rm.bHasDisplacement && Rm.Base >= 0 && (State.Held & (1u << Rm.Base)))
            {
                State.Held &= ~(1u << Reg);
                State.VTables |= 1u << Reg;
            }
            else if (!bTwoByte && Opcode == 0x8B)
            {
                const bool bFromHeld = (!Rm.bMemory && (State.Held & (1u << Rm.Register)))
                    || (Rm.bMemory && IsStackBase(Rm.Base) && State.Slots.count({ Rm.Base, Rm.Displacement }));
                if (bFromHeld)
                {
                    State.Held |= 1u << Reg;
                }
                else
                {
                    Discard(Reg);
                }
            }
            else if (!bTwoByte && Opcode == 0x89 && !Rm.bMemory)
            {
                if (State.Held & (1u << Reg))
                {
                    State.Held |= 1u << Rm.Register;
                }
                else
                {
                    Discard(Rm.Register);
                }
            }
            else if (!bTwoByte && Opcode == 0x89 && Rm.bMemory && IsStackBase(Rm.Base))
            {
                if (State.Held & (1u << Reg))
                {
                    State.Slots.insert({ Rm.Base, Rm.Displacement });
                }
                else
                {
                    State.Slots.erase({ Rm.Base, Rm.Displacement });
                }
            }
            else if (!bTwoByte && Opcode == 0xC7 && Rm.bMemory && IsStackBase(Rm.Base))
            {
                State.Slots.erase({ Rm.Base, Rm.Displacement });
            }
            else if ((!bTwoByte && (Opcode == 0x8D || Opcode == 0x63 || Opcode == 0x8A)) || (bTwoByte && (Instruction.opcode2 == 0xB6 || Instruction.opcode2 == 0xB7)))
            {
                Discard(Reg);
            }
            else if (!bTwoByte && ((Opcode >= 0xB8 && Opcode <= 0xBF)))
            {
                Discard((Opcode - 0xB8) | (Instruction.rex_b << 3));
            }
            else if (!bTwoByte && Opcode == 0xC7 && !Rm.bMemory)
            {
                Discard(Rm.Register);
            }
            else if (!bTwoByte && (Opcode == 0x31 || Opcode == 0x33 || Opcode == 0x29 || Opcode == 0x2B) && !Rm.bMemory && Rm.Register == Reg)
            {
                Discard(Reg);
            }
            else if (!bTwoByte && Opcode >= 0x58 && Opcode <= 0x5F)
            {
                Discard((Opcode - 0x58) | (Instruction.rex_b << 3));
            }
            else if (!bTwoByte && Opcode == 0xFF && (Instruction.modrm_reg == 2 || Instruction.modrm_reg == 4))
            {
                if (Rm.bMemory && Rm.Base >= 0 && (State.VTables & (1u << Rm.Base)) && (State.Held & (1u << Rcx)))
                {
                    Uses.push_back({ FUse::VirtualCall, static_cast<uintptr_t>(static_cast<uint32_t>(Rm.Displacement) / 8) });
                }
                if (Instruction.modrm_reg == 4)
                {
                    break;
                }
                State.Held &= ~VolatileRegisters;
                State.VTables &= ~VolatileRegisters;
            }
            else if (!bTwoByte && Opcode == 0xE8)
            {
                if (State.Held & (1u << Rcx))
                {
                    Uses.push_back({ FUse::Call, Finder::RelativeTarget(Address, 1, 5) });
                }
                State.Held &= ~VolatileRegisters;
                State.VTables &= ~VolatileRegisters;
            }
            else if (!bTwoByte && (Opcode == 0xC3 || Opcode == 0xC2))
            {
                break;
            }
            else if (!bTwoByte && (Opcode == 0xE9 || Opcode == 0xEB))
            {
                const uintptr_t Target = Opcode == 0xE9 ? Finder::RelativeTarget(Address, 1, 5) : Next + static_cast<int8_t>(Instruction.imm.imm8);
                if (Target >= FunctionBegin && Target < FunctionEnd)
                {
                    Address = Target;
                    continue;
                }
                if (State.Held & (1u << Rcx))
                {
                    Uses.push_back({ FUse::Call, Target });
                }
                break;
            }
            else if (!bTwoByte && Opcode >= 0x70 && Opcode <= 0x7F)
            {
                Work.push_back({ Next + static_cast<int8_t>(Instruction.imm.imm8), State });
            }
            else if (bTwoByte && Instruction.opcode2 >= 0x80 && Instruction.opcode2 <= 0x8F)
            {
                Work.push_back({ Next + static_cast<int32_t>(Instruction.imm.imm32), State });
            }

            Address = Next;
        }
    }
    return Uses;
}

static FVotes Footprint(FContext& Context, uintptr_t Function, int32_t Depth);

static FVotes Vote(FContext& Context, const std::vector<FUse>& Uses, int32_t Depth)
{
    FVotes Votes;
    for (const FUse& Use : Uses)
    {
        if (Use.Kind == FUse::Offset)
        {
            if (Use.Value >= static_cast<uintptr_t>(Context.DirectorSize) && Use.Value < 0x2000)
            {
                ++Votes.Other;
            }
            else if (Use.Value >= static_cast<uintptr_t>(Context.GoalManagerSize) && Use.Value < 0x2000)
            {
                ++Votes.Director;
            }
            else if (Use.Value >= static_cast<uintptr_t>(Context.ActorSize) && Use.Value < static_cast<uintptr_t>(Context.GoalManagerSize))
            {
                ++Votes.GoalManager;
            }
        }
        else if (Use.Kind == FUse::VirtualCall)
        {
            const int32_t Slot = static_cast<int32_t>(Use.Value);
            if (Slot >= Context.ActorSlots && Slot < 0x200)
            {
                const uintptr_t DirectorEntry = Slot < Context.DirectorSlots ? VTableAt(Context.DirectorVTable, Slot) : 0;
                if (DirectorEntry && !IsTrivial(DirectorEntry))
                {
                    ++Votes.Director;
                }
                // Inside a callee handed the result, a director slot whose body the build stripped says nothing: 13.00's
                // AFortAIDirector::RegisterPawn (0x1A5ADB0) and UnregisterPawn (0x1A66340) call IsANonPlayerBotPawn
                // (slot 0xCD, a return-false stub) on themselves, which left AFortPawn::PossessedBy's and UnPossessed's
                // GetCurrent calls unclassified and the director's pawn lists empty.
                else if (!DirectorEntry || Depth == 0)
                {
                    ++Votes.Other;
                }
                continue;
            }
            if (Slot >= 0x200 || Depth >= 3)
            {
                continue;
            }
            const uintptr_t GoalManagerEntry = VTableAt(Context.GoalManagerVTable, Slot);
            const uintptr_t DirectorEntry = VTableAt(Context.DirectorVTable, Slot);
            if (!GoalManagerEntry || !DirectorEntry || GoalManagerEntry == DirectorEntry)
            {
                continue;
            }
            const FVotes GoalManagerFoot = IsTrivial(GoalManagerEntry) ? FVotes{} : Footprint(Context, GoalManagerEntry, Depth + 1);
            const FVotes DirectorFoot = IsTrivial(DirectorEntry) ? FVotes{} : Footprint(Context, DirectorEntry, Depth + 1);
            if ((DirectorFoot.Director || DirectorFoot.Other) && !DirectorFoot.GoalManager && !GoalManagerFoot.GoalManager)
            {
                ++(DirectorFoot.Other ? Votes.Other : Votes.Director);
            }
            else if (GoalManagerFoot.GoalManager && !GoalManagerFoot.Director && !GoalManagerFoot.Other && !DirectorFoot.Director && !DirectorFoot.Other)
            {
                ++Votes.GoalManager;
            }
        }
        else if (Depth == 0 && Use.Value == reinterpret_cast<uintptr_t>(Natives::AFortAIDirector_StopEncounter))
        {
            ++Votes.StopEncounters;
        }
        else if (Use.Value != Context.Stub && Depth < 3)
        {
            const FVotes Callee = Footprint(Context, Use.Value, Depth + 1);
            if (Callee.GoalManager && !Callee.Director && !Callee.Other)
            {
                ++Votes.GoalManager;
            }
            else if (Callee.Director && !Callee.GoalManager && !Callee.Other)
            {
                ++Votes.Director;
            }
            else if (Callee.Other && !Callee.GoalManager)
            {
                ++Votes.Other;
            }
        }
    }
    return Votes;
}

static FVotes Footprint(FContext& Context, uintptr_t Function, int32_t Depth)
{
    if (const auto Found = Context.Footprints.find(Function); Found != Context.Footprints.end())
    {
        return Found->second;
    }
    Context.Footprints[Function] = {};
    if (Function < Finder::TextBegin() || Function >= Finder::TextEnd())
    {
        return {};
    }
    const uintptr_t End = Finder::FunctionStart(Function) == Function ? Finder::FunctionEnd(Function) : Function + 0x400;
    const auto Result = Vote(Context, Walk(Function, Function, End, Rcx), Depth);
    Context.Footprints[Function] = Result;
    return Result;
}

std::vector<uint8_t*> Finder::GoalManagerGetCurrentCalls(void** GoalManagerVTable, void** DirectorVTable, int32_t GoalManagerSize, int32_t DirectorSize, int32_t ActorSize, int32_t GetWorldIndex, int32_t EncounterAssignmentsOffset, uintptr_t& OutStub, std::vector<uint8_t*>& OutDirectorCalls, std::vector<uint8_t*>& OutEncounterCalls)
{
    const auto StartTime = std::chrono::steady_clock::now();
    OutStub = 0;
    OutDirectorCalls.clear();
    OutEncounterCalls.clear();
    std::vector<uint8_t*> Result;
    auto AnchorReferences = Finder::StringRefs(L"%s failed due to NULL WorldContextObject.  Without WorldContextObject, cannot find Goal Manager!  Assignment Identifier: %s.");
    if (AnchorReferences.empty())
    {
        // 11.10 (CL-9901083, 0x10B3B10) words it with nullptr.
        AnchorReferences = Finder::StringRefs(L"%s failed due to nullptr WorldContextObject.  Without WorldContextObject, cannot find Goal Manager!  Assignment Identifier: %s.");
    }
    const uintptr_t Anchor = AnchorReferences.empty() ? 0 : Finder::FunctionStart(AnchorReferences.front());
    const uintptr_t AnchorEnd = Anchor ? Finder::FunctionEnd(Anchor) : 0;

    FContext Context;
    for (const auto& [Call, Target] : Anchor ? Finder::DirectCalls(Anchor, AnchorEnd) : std::vector<std::pair<uintptr_t, uintptr_t>>{})
    {
        if (!Context.Stub && Finder::BodyIs(Target, { 0x33, 0xC0, 0xC3 }))
        {
            Context.Stub = Target;
        }
    }
    if (!Context.Stub || !GoalManagerVTable || !DirectorVTable || GoalManagerSize <= ActorSize || DirectorSize <= GoalManagerSize)
    {
        if (!Context.Stub && Finder::HasColdPieces())
        {
            // 16.00 (CL-15685441): the calls were folded away (Finder::ResolveFoldedGoalManagerLive).
            Log::Info(L"Finder: no AFortAIGoalManager::GetCurrent call is left in this build");
            return Result;
        }
        Log::Error(L"Finder: AFortAIGoalManager::GetCurrent call sites: inputs not found");
        return Result;
    }

    OutStub = Context.Stub;
    Context.GoalManagerVTable = GoalManagerVTable;
    Context.DirectorVTable = DirectorVTable;
    Context.GoalManagerSize = GoalManagerSize;
    Context.DirectorSize = DirectorSize;
    Context.ActorSize = ActorSize;
    while (Context.DirectorSlots < 0x200 && VTableAt(DirectorVTable, Context.DirectorSlots))
    {
        ++Context.DirectorSlots;
    }
    for (int32_t Slot = 0; Slot < 0x200; ++Slot)
    {
        const uintptr_t Entry = VTableAt(GoalManagerVTable, Slot);
        const uintptr_t DirectorEntry = VTableAt(DirectorVTable, Slot);
        if (!Entry || !DirectorEntry)
        {
            // The end of either vtable: what follows belongs to other classes (1.7.2 matches again at 0x1E0-0x1FD).
            break;
        }
        if (Entry == DirectorEntry && !IsTrivial(Entry))
        {
            Context.ActorSlots = Slot + 1;
        }
    }

    const uintptr_t ImageBase = Finder::ImageBase();
    const uintptr_t TextEnd = Finder::TextEnd();
    for (uintptr_t Site = Finder::TextBegin(); Site + 5 <= TextEnd; ++Site)
    {
        if (*reinterpret_cast<const uint8_t*>(Site) != 0xE8 || Finder::RelativeTarget(Site, 1, 5) != Context.Stub)
        {
            continue;
        }
        const uintptr_t Begin = Finder::FunctionStart(Site);
        const uintptr_t End = Begin ? Finder::FunctionEnd(Begin) : 0;
        if (!Begin || !End || Site >= End)
        {
            continue;
        }

        FVotes Votes = Vote(Context, Walk(Site + 5, Begin, End, 0), 0);
        if (Begin == Anchor)
        {
            ++Votes.GoalManager;
        }
        if (Votes.GoalManager && !Votes.Director && !Votes.Other)
        {
            Result.push_back(reinterpret_cast<uint8_t*>(Site));
            Log::Info(L"Finder: AFortAIGoalManager::GetCurrent call site +0x{:X} in +0x{:X}", Site - ImageBase, Begin - ImageBase);
        }
        // A director handed to AFortAIDirector::StopEncounter is the director, whatever its other callees' footprints say
        // (8.20's AFortMission_RiftSpawners rift removal, #608: unclassified, it stopped no encounter when its rift went).
        else if (((Votes.Director && !Votes.Other) || Votes.StopEncounters) && !Votes.GoalManager && IsGetCurrentOfWorld(Site, Begin, GetWorldIndex))
        {
            OutDirectorCalls.push_back(reinterpret_cast<uint8_t*>(Site));
            Log::Info(L"Finder: AFortAIDirector::GetCurrent call site +0x{:X} in +0x{:X}", Site - ImageBase, Begin - ImageBase);
        }
        else if (!Votes.GoalManager && !Votes.Director && !Votes.Other && ReadsEncounterAssignmentsOfContext(Site, End, EncounterAssignmentsOffset))
        {
            OutEncounterCalls.push_back(reinterpret_cast<uint8_t*>(Site));
            Log::Info(L"Finder: AFortAIGoalManager::GetCurrent call site +0x{:X} in +0x{:X} (inlined FindAssignment on the encounter's EncounterAssignments)", Site - ImageBase, Begin - ImageBase);
        }
    }
    const auto Milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - StartTime).count();
    Log::Info(L"Finder: {} AFortAIGoalManager::GetCurrent (+{} encounter assignment lookups) and {} AFortAIDirector::GetCurrent call sites classified in {} ms", Result.size(), OutEncounterCalls.size(), OutDirectorCalls.size(), Milliseconds);
    return Result;
}
