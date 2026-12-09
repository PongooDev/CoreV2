#pragma once

// Epic's FPlatformTime::Seconds (HAL/PlatformTime.h), with its Windows body (FWindowsPlatformTime): the performance
// counter in seconds, monotonic.
struct FPlatformTime
{
    static double Seconds()
    {
        LARGE_INTEGER Cycles;
        LARGE_INTEGER Frequency;
        QueryPerformanceCounter(&Cycles);
        QueryPerformanceFrequency(&Frequency);
        return static_cast<double>(Cycles.QuadPart) / static_cast<double>(Frequency.QuadPart);
    }
};
