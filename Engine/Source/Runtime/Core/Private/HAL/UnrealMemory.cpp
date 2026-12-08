#include "pch.h"
#include "HAL/UnrealMemory.h"
#include "Natives.h"

namespace
{
    constexpr int32_t MallocSlot = 2;

    void* Instance()
    {
        return Natives::GMalloc ? *reinterpret_cast<void**>(Natives::GMalloc) : nullptr;
    }

    void** VTable(void* Allocator)
    {
        return *reinterpret_cast<void***>(Allocator);
    }

    // 12.00 (CL-11556442) has UE 4.25's FMalloc: TryMalloc follows Malloc and TryRealloc follows Realloc, so Realloc is
    // slot 4 and Free slot 6 (FMallocBinned2's vtable 0x606C1F0), not 3 and 4. FMalloc::TryMalloc's default body just
    // forwards to Malloc (mov rax, [rcx]; jmp [rax+10h], 0x6173D0), which tells the layouts apart; before 12.00 slot 3 is
    // Realloc itself. Calling slot 3 as Realloc there allocated the old pointer's value as a size (an out-of-memory fatal).
    // Read on every call, not cached: Core allocates on the engine's thread and its own at once during a packed build's
    // boot (#1001), and an unsynchronised table/result pair could hand one of them the other layout's slot.
    bool HasTryMalloc(void** Table)
    {
        const uint8_t* Body = static_cast<const uint8_t*>(Table[MallocSlot + 1]);
        const uint8_t* Jump = Body[3] == 0x48 ? Body + 4 : Body + 3;
        return Body[0] == 0x48 && Body[1] == 0x8B && Body[2] == 0x01 && Jump[0] == 0xFF && Jump[1] == 0x60 && Jump[2] == MallocSlot * sizeof(void*);
    }

    int32_t ReallocSlot(void** Table)
    {
        return HasTryMalloc(Table) ? 4 : 3;
    }

    int32_t FreeSlot(void** Table)
    {
        return HasTryMalloc(Table) ? 6 : 4;
    }
}

void* FMemory::Malloc(size_t Count, uint32_t Alignment)
{
    void* Allocator = Instance();
    if (!Allocator)
    {
        return nullptr;
    }
    using FMalloc = void* (*)(void*, size_t, uint32_t);
    return reinterpret_cast<FMalloc>(VTable(Allocator)[MallocSlot])(Allocator, Count, Alignment);
}

void* FMemory::Realloc(void* Original, size_t Count, uint32_t Alignment)
{
    void* Allocator = Instance();
    if (!Allocator)
    {
        return nullptr;
    }
    using FRealloc = void* (*)(void*, void*, size_t, uint32_t);
    void** Table = VTable(Allocator);
    return reinterpret_cast<FRealloc>(Table[ReallocSlot(Table)])(Allocator, Original, Count, Alignment);
}

void FMemory::Free(void* Original)
{
    void* Allocator = Instance();
    if (!Original || !Allocator)
    {
        return;
    }
    using FFree = void (*)(void*, void*);
    void** Table = VTable(Allocator);
    reinterpret_cast<FFree>(Table[FreeSlot(Table)])(Allocator, Original);
}
