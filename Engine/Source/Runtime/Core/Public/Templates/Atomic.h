#pragma once

#include "HAL/PlatformAtomics.h"

#include <cstdint>
#include <cstring>
#include <type_traits>

namespace UE4Atomic_Private
{
    template <int Size> struct TIntegerForSize;
    template <> struct TIntegerForSize<1> { using Type = int8_t; };
    template <> struct TIntegerForSize<2> { using Type = int16_t; };
    template <> struct TIntegerForSize<4> { using Type = int32_t; };
    template <> struct TIntegerForSize<8> { using Type = int64_t; };
}

// Epic's TAtomic (Templates/Atomic.h, UE 4.2x): a value of a trivially copyable type (bool, integers, enums, pointers)
// read and written whole through FPlatformAtomics, every access sequentially consistent. The subset Core uses: Load,
// Store, Exchange, CompareExchange, increments and the conversions.
template <typename T>
class TAtomic
{
    static_assert(std::is_trivially_copyable_v<T> && (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8), "TAtomic is only for 1, 2, 4 or 8 byte trivially copyable types");
    using FStorage = typename UE4Atomic_Private::TIntegerForSize<sizeof(T)>::Type;

public:
    constexpr TAtomic()
        : Element()
    {
    }

    constexpr TAtomic(T Value)
        : Element(Value)
    {
    }

    TAtomic(const TAtomic&) = delete;
    TAtomic& operator=(const TAtomic&) = delete;

    T Load() const
    {
        return FromStorage(FPlatformAtomics::AtomicRead(reinterpret_cast<volatile const FStorage*>(&Element)));
    }

    void Store(T Value)
    {
        FPlatformAtomics::AtomicStore(reinterpret_cast<volatile FStorage*>(&Element), ToStorage(Value));
    }

    T Exchange(T Value)
    {
        return FromStorage(FPlatformAtomics::InterlockedExchange(reinterpret_cast<volatile FStorage*>(&Element), ToStorage(Value)));
    }

    // Epic's: Value becomes NewValue when it was Expected; Expected gets what it was.
    bool CompareExchange(T& Expected, T NewValue)
    {
        const FStorage Was = FPlatformAtomics::InterlockedCompareExchange(reinterpret_cast<volatile FStorage*>(&Element), ToStorage(NewValue), ToStorage(Expected));
        const bool bExchanged = Was == ToStorage(Expected);
        Expected = FromStorage(Was);
        return bExchanged;
    }

    operator T() const
    {
        return Load();
    }

    T operator=(T Value)
    {
        Store(Value);
        return Value;
    }

    T operator++()
    {
        static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>);
        return static_cast<T>(FPlatformAtomics::InterlockedIncrement(reinterpret_cast<volatile FStorage*>(&Element)));
    }

    T operator--()
    {
        static_assert(std::is_integral_v<T> && !std::is_same_v<T, bool>);
        return static_cast<T>(FPlatformAtomics::InterlockedDecrement(reinterpret_cast<volatile FStorage*>(&Element)));
    }

private:
    static FStorage ToStorage(T Value)
    {
        FStorage Result = 0;
        memcpy(&Result, &Value, sizeof(T));
        return Result;
    }

    static T FromStorage(FStorage Value)
    {
        T Result;
        memcpy(&Result, &Value, sizeof(T));
        return Result;
    }

    alignas(sizeof(T)) volatile T Element;
};
