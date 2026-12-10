#pragma once

#include <cmath>
#include <cstdint>

struct FVector;

struct FMath
{
    template <class T>
    static constexpr T Max(const T A, const T B)
    {
        return (A >= B) ? A : B;
    }

    template <class T>
    static constexpr T Min(const T A, const T B)
    {
        return (A <= B) ? A : B;
    }

    template <class T>
    static constexpr T Max3(const T A, const T B, const T C)
    {
        return Max(Max(A, B), C);
    }

    template <class T>
    static constexpr T Clamp(const T X, const T MinValue, const T MaxValue)
    {
        return X < MinValue ? MinValue : X < MaxValue ? X : MaxValue;
    }

    template <class T>
    static constexpr T Abs(const T A)
    {
        return (A >= static_cast<T>(0)) ? A : -A;
    }

    template <class T>
    static constexpr T Square(const T A)
    {
        return A * A;
    }

    template <class T, class U>
    static T Lerp(const T& A, const T& B, const U& Alpha)
    {
        return static_cast<T>(A + Alpha * (B - A));
    }

    static int32_t TruncToInt(float F)
    {
        return static_cast<int32_t>(F);
    }

    static float TruncToFloat(float F)
    {
        return std::trunc(F);
    }

    static float FloorToFloat(float F)
    {
        return std::floor(F);
    }

    static float CeilToFloat(float F)
    {
        return std::ceil(F);
    }

    static double FloorToDouble(double F)
    {
        return std::floor(F);
    }

    static int32_t FloorToInt(float F)
    {
        return TruncToInt(FloorToFloat(F));
    }

    static int32_t CeilToInt(float F)
    {
        return TruncToInt(CeilToFloat(F));
    }

    static int32_t RoundToInt(float F)
    {
        return FloorToInt(F + 0.5f);
    }

    static float Modf(const float InValue, float* OutIntPart)
    {
        return std::modf(InValue, OutIntPart);
    }

    // Rounds half away from zero (-1.5 -> -2), as std::round does; RoundToInt rounds half up.
    static float RoundHalfFromZero(float F);

    static float Sin(float Value)
    {
        return std::sin(Value);
    }

    static double Sin(double Value)
    {
        return std::sin(Value);
    }

    static float Cos(float Value)
    {
        return std::cos(Value);
    }

    static double Cos(double Value)
    {
        return std::cos(Value);
    }

    static bool IsFinite(float A)
    {
        return std::isfinite(A);
    }

    static float Atan2(float Y, float X)
    {
        return std::atan2(Y, X);
    }

    static double Atan2(double Y, double X)
    {
        return std::atan2(Y, X);
    }

    static float Asin(float Value)
    {
        return std::asin(Clamp(Value, -1.0f, 1.0f));
    }

    static float Acos(float Value)
    {
        return std::acos(Clamp(Value, -1.0f, 1.0f));
    }

    // Epic's Fmod: X's remainder after dividing by Y (the C library's, as Core's callers had it).
    static float Fmod(float X, float Y)
    {
        return std::fmod(X, Y);
    }

    static double Fmod(double X, double Y)
    {
        return std::fmod(X, Y);
    }

    static float Sqrt(float Value)
    {
        return std::sqrt(Value);
    }

    static double Sqrt(double Value)
    {
        return std::sqrt(Value);
    }

    static float Pow(float A, float B)
    {
        return std::pow(A, B);
    }

    static double Pow(double A, double B)
    {
        return std::pow(A, B);
    }

    static float InvSqrt(float F)
    {
        return 1.0f / std::sqrt(F);
    }

    static int32_t Rand();
    static float FRand();
    static float SRand();

    // Epic's RandHelper and RandRange: an int in [0, A) and in [Min, Max], from FRand.
    static int32_t RandHelper(int32_t A)
    {
        return A > 0 ? Min(TruncToInt(FRand() * A), A - 1) : 0;
    }

    static int32_t RandRange(int32_t Min, int32_t Max)
    {
        const int32_t Range = (Max - Min) + 1;
        return Min + RandHelper(Range);
    }

    // A random unit vector within ConeHalfAngleRad of Dir, as UnrealMath.cpp draws it.
    static FVector VRandCone(const FVector& Dir, float ConeHalfAngleRad);
};

template <>
inline float FMath::Abs(const float A)
{
    return std::fabs(A);
}

template <>
inline double FMath::Abs(const double A)
{
    return std::fabs(A);
}
