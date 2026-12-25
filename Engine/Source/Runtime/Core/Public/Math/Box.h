#pragma once

#include "Math/Transform.h"
#include "Math/Vector.h"

#include <cmath>

// An axis aligned box (Engine's FBox: Min, Max and IsValid, 0x1C).
struct FBox
{
    FVector Min;
    FVector Max;
    uint8_t IsValid = 0;

    FBox() = default;

    FBox(const FVector& InMin, const FVector& InMax)
        : Min(InMin), Max(InMax), IsValid(1)
    {
    }

    FVector GetCenter() const { return (Min + Max) * 0.5f; }
    FVector GetExtent() const { return (Max - Min) * 0.5f; }

    FBox& operator+=(const FVector& Point)
    {
        if (!IsValid)
        {
            Min = Max = Point;
            IsValid = 1;
            return *this;
        }
        Min = FVector(FMath::Min(Min.X, Point.X), FMath::Min(Min.Y, Point.Y), FMath::Min(Min.Z, Point.Z));
        Max = FVector(FMath::Max(Max.X, Point.X), FMath::Max(Max.Y, Point.Y), FMath::Max(Max.Z, Point.Z));
        return *this;
    }

    FBox& operator+=(const FBox& Other)
    {
        if (Other.IsValid)
        {
            *this += Other.Min;
            *this += Other.Max;
        }
        return *this;
    }

    // Epic's: the box around this one moved by M (an invalid box stays invalid).
    FBox TransformBy(const FTransform& M) const
    {
        if (!IsValid)
        {
            return FBox();
        }
        const FMatrix Matrix = M.ToMatrixWithScale();
        const FVector Origin = GetCenter();
        const FVector Extent = GetExtent();
        const FVector NewOrigin = Matrix.TransformPosition(Origin);
        const auto AbsAxis = [&Matrix](int32_t Axis, float Scale)
        {
            const FVector Row = Matrix.GetScaledAxis(Axis) * Scale;
            return FVector(FMath::Abs(Row.X), FMath::Abs(Row.Y), FMath::Abs(Row.Z));
        };
        const FVector NewExtent = AbsAxis(0, Extent.X) + AbsAxis(1, Extent.Y) + AbsAxis(2, Extent.Z);
        return FBox(NewOrigin - NewExtent, NewOrigin + NewExtent);
    }

    bool Intersect(const FBox& Other) const
    {
        return !(Min.X > Other.Max.X || Other.Min.X > Max.X || Min.Y > Other.Max.Y || Other.Min.Y > Max.Y || Min.Z > Other.Max.Z || Other.Min.Z > Max.Z);
    }

    bool IsInside(const FVector& Point) const
    {
        return IsValid && Point.X > Min.X && Point.X < Max.X && Point.Y > Min.Y && Point.Y < Max.Y && Point.Z > Min.Z && Point.Z < Max.Z;
    }
};

static_assert(sizeof(FBox) == 0x1C);

// A 2D axis aligned box (Engine's FBox2D: Min, Max and bIsValid, 0x14).
struct FBox2D
{
    float MinX = 0.0f;
    float MinY = 0.0f;
    float MaxX = 0.0f;
    float MaxY = 0.0f;
    uint8_t bIsValid = 0;
};

static_assert(sizeof(FBox2D) == 0x14);
