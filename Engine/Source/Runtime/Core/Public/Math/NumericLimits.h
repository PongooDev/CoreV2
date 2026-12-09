#pragma once

#include <cfloat>
#include <climits>
#include <cstdint>

// Epic's TNumericLimits (Math/NumericLimits.h): Min is the smallest positive value for floating point types, Lowest the most negative.
template <typename NumericType>
struct TNumericLimits;

template <>
struct TNumericLimits<float>
{
    static constexpr float Min() { return FLT_MIN; }
    static constexpr float Max() { return FLT_MAX; }
    static constexpr float Lowest() { return -FLT_MAX; }
};

template <>
struct TNumericLimits<double>
{
    static constexpr double Min() { return DBL_MIN; }
    static constexpr double Max() { return DBL_MAX; }
    static constexpr double Lowest() { return -DBL_MAX; }
};

template <>
struct TNumericLimits<int32_t>
{
    static constexpr int32_t Min() { return INT_MIN; }
    static constexpr int32_t Max() { return INT_MAX; }
    static constexpr int32_t Lowest() { return INT_MIN; }
};

template <>
struct TNumericLimits<uint32_t>
{
    static constexpr uint32_t Min() { return 0; }
    static constexpr uint32_t Max() { return UINT_MAX; }
    static constexpr uint32_t Lowest() { return 0; }
};

#define MAX_uint16 (static_cast<uint16_t>(0xffff))
