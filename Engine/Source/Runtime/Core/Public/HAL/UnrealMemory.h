#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

struct FMemory
{
    static void* Malloc(size_t Count, uint32_t Alignment = 0);
    static void* Realloc(void* Original, size_t Count, uint32_t Alignment = 0);
    static void Free(void* Original);

    // Epic's Memcpy / Memcmp: the CRT's.
    static void* Memcpy(void* Dest, const void* Src, size_t Count)
    {
        return memcpy(Dest, Src, Count);
    }

    static int32_t Memcmp(const void* Buf1, const void* Buf2, size_t Count)
    {
        return memcmp(Buf1, Buf2, Count);
    }
};
