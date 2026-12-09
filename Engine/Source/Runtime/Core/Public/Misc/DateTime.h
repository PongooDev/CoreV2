#pragma once

#include <cstdint>

// A date and time: 100-nanosecond ticks since 0001-01-01 (Misc/DateTime.h). Core reads the current one with
// UKismetMathLibrary::UtcNow.
struct FDateTime
{
    int64_t Ticks = 0;

    int64_t GetTicks() const { return Ticks; }
    // The greatest date, 9999-12-31 23:59:59.9999999 (Epic's FDateTime::MaxValue).
    static FDateTime MaxValue() { return FDateTime{ 3652059LL * 864000000000LL - 1 }; }
    // Seconds from Other to this one (FTimespan's GetTotalSeconds of the difference).
    double SecondsSince(const FDateTime& Other) const { return static_cast<double>(Ticks - Other.Ticks) / 10000000.0; }
    // Epic's UtcNow (FPlatformTime::UtcTime, the system clock on Windows), for code off the game thread or before the
    // engine (UKismetMathLibrary::UtcNow needs both). FILETIME counts 100 ns from 1601-01-01, 504911232000000000 ticks
    // after FDateTime's 0001-01-01.
    static FDateTime UtcNow()
    {
        FILETIME FileTime;
        GetSystemTimeAsFileTime(&FileTime);
        return FDateTime{ static_cast<int64_t>((static_cast<uint64_t>(FileTime.dwHighDateTime) << 32) | FileTime.dwLowDateTime) + 504911232000000000LL };
    }
    // Milliseconds since 1970-01-01 (Epic's ToUnixTimestamp is whole seconds; JavaScript's Date.now() is this).
    int64_t ToUnixTimestampMilliseconds() const { return (Ticks - 621355968000000000LL) / 10000; }
};

static_assert(sizeof(FDateTime) == 0x8);
