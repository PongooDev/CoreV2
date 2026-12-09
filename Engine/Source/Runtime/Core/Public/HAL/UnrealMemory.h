#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

struct FMemory
{
    static void* Malloc(size_t Count, uint32_t Alignment = 0);
    static void* Realloc(void* Original, size_t Count, uint32_t Alignment = 0);
    static void Free(void* Original);

    // Epic's Memcpy / Memmove / Memset / Memzero / Memcmp: the CRT's.
    static void* Memmove(void* Dest, const void* Src, size_t Count)
    {
        return memmove(Dest, Src, Count);
    }

    static void* Memset(void* Dest, uint8_t Char, size_t Count)
    {
        return memset(Dest, Char, Count);
    }

    static void* Memzero(void* Dest, size_t Count)
    {
        return memset(Dest, 0, Count);
    }

    static void* Memcpy(void* Dest, const void* Src, size_t Count)
    {
        return memcpy(Dest, Src, Count);
    }

    static int32_t Memcmp(const void* Buf1, const void* Buf2, size_t Count)
    {
        return memcmp(Buf1, Buf2, Count);
    }

    // Epic's Memswap: the two ranges' bytes exchanged.
    static void Memswap(void* Ptr1, void* Ptr2, size_t Size)
    {
        uint8_t* const Bytes1 = static_cast<uint8_t*>(Ptr1);
        uint8_t* const Bytes2 = static_cast<uint8_t*>(Ptr2);
        for (size_t Index = 0; Index < Size; ++Index)
        {
            const uint8_t Byte = Bytes1[Index];
            Bytes1[Index] = Bytes2[Index];
            Bytes2[Index] = Byte;
        }
    }
};
