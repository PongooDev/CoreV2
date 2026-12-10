#pragma once

#include <cstdint>
#include <intrin.h>

// winnt.h's macros for the intrinsics would rename FPlatformAtomics' members (Epic's Windows/MinWindows.h undefines
// them the same way).
#undef InterlockedIncrement
#undef InterlockedDecrement
#undef InterlockedAdd
#undef InterlockedExchange
#undef InterlockedCompareExchange
#undef InterlockedCompareExchangePointer

// Epic's FPlatformAtomics (HAL/PlatformAtomics.h), with its Windows body (FWindowsPlatformAtomics): the Interlocked
// intrinsics, each a full barrier.
struct FPlatformAtomics
{
    static int8_t InterlockedIncrement(volatile int8_t* Value) { return static_cast<int8_t>(_InterlockedExchangeAdd8(reinterpret_cast<volatile char*>(Value), 1) + 1); }
    static int16_t InterlockedIncrement(volatile int16_t* Value) { return _InterlockedIncrement16(reinterpret_cast<volatile short*>(Value)); }
    static int32_t InterlockedIncrement(volatile int32_t* Value) { return static_cast<int32_t>(_InterlockedIncrement(reinterpret_cast<volatile long*>(Value))); }
    static int64_t InterlockedIncrement(volatile int64_t* Value) { return _InterlockedIncrement64(reinterpret_cast<volatile long long*>(Value)); }

    static int8_t InterlockedDecrement(volatile int8_t* Value) { return static_cast<int8_t>(_InterlockedExchangeAdd8(reinterpret_cast<volatile char*>(Value), -1) - 1); }
    static int16_t InterlockedDecrement(volatile int16_t* Value) { return _InterlockedDecrement16(reinterpret_cast<volatile short*>(Value)); }
    static int32_t InterlockedDecrement(volatile int32_t* Value) { return static_cast<int32_t>(_InterlockedDecrement(reinterpret_cast<volatile long*>(Value))); }
    static int64_t InterlockedDecrement(volatile int64_t* Value) { return _InterlockedDecrement64(reinterpret_cast<volatile long long*>(Value)); }

    static int8_t InterlockedAdd(volatile int8_t* Value, int8_t Amount) { return static_cast<int8_t>(_InterlockedExchangeAdd8(reinterpret_cast<volatile char*>(Value), Amount)); }
    static int16_t InterlockedAdd(volatile int16_t* Value, int16_t Amount) { return _InterlockedExchangeAdd16(reinterpret_cast<volatile short*>(Value), Amount); }
    static int32_t InterlockedAdd(volatile int32_t* Value, int32_t Amount) { return static_cast<int32_t>(_InterlockedExchangeAdd(reinterpret_cast<volatile long*>(Value), Amount)); }
    static int64_t InterlockedAdd(volatile int64_t* Value, int64_t Amount) { return _InterlockedExchangeAdd64(reinterpret_cast<volatile long long*>(Value), Amount); }

    static int8_t InterlockedExchange(volatile int8_t* Value, int8_t Exchange) { return static_cast<int8_t>(_InterlockedExchange8(reinterpret_cast<volatile char*>(Value), Exchange)); }
    static int16_t InterlockedExchange(volatile int16_t* Value, int16_t Exchange) { return _InterlockedExchange16(reinterpret_cast<volatile short*>(Value), Exchange); }
    static int32_t InterlockedExchange(volatile int32_t* Value, int32_t Exchange) { return static_cast<int32_t>(_InterlockedExchange(reinterpret_cast<volatile long*>(Value), Exchange)); }
    static int64_t InterlockedExchange(volatile int64_t* Value, int64_t Exchange) { return _InterlockedExchange64(reinterpret_cast<volatile long long*>(Value), Exchange); }

    static void* InterlockedExchangePtr(void* volatile* Dest, void* Exchange) { return _InterlockedExchangePointer(Dest, Exchange); }

    static int8_t InterlockedCompareExchange(volatile int8_t* Dest, int8_t Exchange, int8_t Comparand) { return static_cast<int8_t>(_InterlockedCompareExchange8(reinterpret_cast<volatile char*>(Dest), Exchange, Comparand)); }
    static int16_t InterlockedCompareExchange(volatile int16_t* Dest, int16_t Exchange, int16_t Comparand) { return _InterlockedCompareExchange16(reinterpret_cast<volatile short*>(Dest), Exchange, Comparand); }
    static int32_t InterlockedCompareExchange(volatile int32_t* Dest, int32_t Exchange, int32_t Comparand) { return static_cast<int32_t>(_InterlockedCompareExchange(reinterpret_cast<volatile long*>(Dest), Exchange, Comparand)); }
    static int64_t InterlockedCompareExchange(volatile int64_t* Dest, int64_t Exchange, int64_t Comparand) { return _InterlockedCompareExchange64(reinterpret_cast<volatile long long*>(Dest), Exchange, Comparand); }

    static void* InterlockedCompareExchangePointer(void* volatile* Dest, void* Exchange, void* Comparand) { return _InterlockedCompareExchangePointer(Dest, Exchange, Comparand); }

    // Epic's AtomicRead: a compare-exchange that never swaps, so the read is a full barrier.
    template <typename T>
    static T AtomicRead(volatile const T* Src)
    {
        return InterlockedCompareExchange(const_cast<volatile T*>(Src), T(0), T(0));
    }

    template <typename T>
    static void AtomicStore(volatile T* Src, T Val)
    {
        InterlockedExchange(Src, Val);
    }
};
