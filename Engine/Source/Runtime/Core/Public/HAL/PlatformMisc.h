#pragma once

#include <cstdint>
#include <xmmintrin.h>

struct FPlatformMisc
{
    static const wchar_t* GameDir();

    // Asks the processor for the memory at X ahead of its use. Any address will do: a bad one is ignored.
    static void Prefetch(const void* X, int32_t Offset = 0) { _mm_prefetch(static_cast<const char*>(X) + Offset, _MM_HINT_T0); }
};
