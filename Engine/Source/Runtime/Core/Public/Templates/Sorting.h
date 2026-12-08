#pragma once

#include <cstdint>
#include <utility>

template <typename T, class PREDICATE_CLASS>
struct TDereferenceWrapper
{
    const PREDICATE_CLASS& Predicate;

    explicit TDereferenceWrapper(const PREDICATE_CLASS& InPredicate)
        : Predicate(InPredicate)
    {
    }

    bool operator()(const T& A, const T& B) const
    {
        return Predicate(A, B);
    }
};

template <typename T, class PREDICATE_CLASS>
struct TDereferenceWrapper<T*, PREDICATE_CLASS>
{
    const PREDICATE_CLASS& Predicate;

    explicit TDereferenceWrapper(const PREDICATE_CLASS& InPredicate)
        : Predicate(InPredicate)
    {
    }

    bool operator()(T* A, T* B) const
    {
        return Predicate(*A, *B);
    }
};

template <class T, class PREDICATE_CLASS>
void SortInternal(T* First, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    if (Num < 2)
    {
        return;
    }

    struct FRange
    {
        T* Min;
        T* Max;
    };

    FRange Pending[32] = { { First, First + Num - 1 } };
    for (FRange* Top = Pending; Top >= Pending; --Top)
    {
        FRange Range = *Top;
        for (;;)
        {
            const ptrdiff_t Count = Range.Max - Range.Min + 1;
            if (Count <= 8)
            {
                while (Range.Max > Range.Min)
                {
                    T* Largest = Range.Min;
                    for (T* Item = Range.Min + 1; Item <= Range.Max; ++Item)
                    {
                        if (Predicate(*Largest, *Item))
                        {
                            Largest = Item;
                        }
                    }
                    std::swap(*Largest, *Range.Max);
                    --Range.Max;
                }
                break;
            }

            std::swap(Range.Min[Count / 2], Range.Min[0]);
            T* Low = Range.Min;
            T* High = Range.Max + 1;
            for (;;)
            {
                while (++Low <= Range.Max && !Predicate(*Range.Min, *Low))
                {
                }
                while (--High > Range.Min && !Predicate(*High, *Range.Min))
                {
                }
                if (Low > High)
                {
                    break;
                }
                std::swap(*Low, *High);
            }
            std::swap(*Range.Min, *High);

            if (High - 1 - Range.Min >= Range.Max - Low)
            {
                if (Range.Min + 1 < High)
                {
                    *Top++ = { Range.Min, High - 1 };
                }
                if (Range.Max > Low)
                {
                    Range.Min = Low;
                    continue;
                }
            }
            else
            {
                if (Range.Max > Low)
                {
                    *Top++ = { Low, Range.Max };
                }
                if (Range.Min + 1 < High)
                {
                    Range.Max = High - 1;
                    continue;
                }
            }
            break;
        }
    }
}

template <class T, class PREDICATE_CLASS>
void Sort(T* First, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    SortInternal(First, Num, TDereferenceWrapper<T, PREDICATE_CLASS>(Predicate));
}

template <class T, class PREDICATE_CLASS>
void Sort(T** First, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    SortInternal(First, Num, TDereferenceWrapper<T*, PREDICATE_CLASS>(Predicate));
}

// Epic's StableSort (Templates/Sorting.h, AlgoImpl's StableSortInternal): equal elements keep their order. Runs merged in
// place by rotation (Merge, UpperBound/LowerBound, RotateInternal), so nothing is allocated.
template <class T, class PREDICATE_CLASS>
int32_t StableSortLowerBound(const T* First, const int32_t Num, const T& Value, const PREDICATE_CLASS& Predicate)
{
    int32_t Start = 0;
    int32_t Size = Num;
    while (Size > 0)
    {
        const int32_t Half = Size / 2;
        if (Predicate(First[Start + Half], Value))
        {
            Start += Half + 1;
            Size -= Half + 1;
        }
        else
        {
            Size = Half;
        }
    }
    return Start;
}

template <class T, class PREDICATE_CLASS>
int32_t StableSortUpperBound(const T* First, const int32_t Num, const T& Value, const PREDICATE_CLASS& Predicate)
{
    int32_t Start = 0;
    int32_t Size = Num;
    while (Size > 0)
    {
        const int32_t Half = Size / 2;
        if (!Predicate(Value, First[Start + Half]))
        {
            Start += Half + 1;
            Size -= Half + 1;
        }
        else
        {
            Size = Half;
        }
    }
    return Start;
}

// The Num elements from First rotated left by Count.
template <class T>
void StableSortRotate(T* First, const int32_t Num, const int32_t Count)
{
    const auto Reverse = [](T* Begin, T* End)
    {
        while (Begin < End)
        {
            std::swap(*Begin++, *--End);
        }
    };
    Reverse(First, First + Count);
    Reverse(First + Count, First + Num);
    Reverse(First, First + Num);
}

template <class T, class PREDICATE_CLASS>
void StableSortMerge(T* First, const int32_t Mid, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    int32_t AStart = 0;
    int32_t BStart = Mid;
    while (AStart < BStart && BStart < Num)
    {
        AStart += StableSortUpperBound(First + AStart, BStart - AStart, First[BStart], Predicate);
        if (AStart >= BStart)
        {
            break;
        }
        const int32_t NewBOffset = StableSortLowerBound(First + BStart, Num - BStart, First[AStart], Predicate);
        StableSortRotate(First + AStart, NewBOffset + BStart - AStart, BStart - AStart);
        BStart += NewBOffset;
        AStart += NewBOffset + 1;
    }
}

template <class T, class PREDICATE_CLASS>
void StableSortInternal(T* First, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    for (int32_t SubgroupSize = 1; SubgroupSize < Num; SubgroupSize *= 2)
    {
        for (int32_t Start = 0; Start + SubgroupSize < Num; Start += SubgroupSize * 2)
        {
            const int32_t MergeNum = Num - Start < SubgroupSize * 2 ? Num - Start : SubgroupSize * 2;
            StableSortMerge(First + Start, SubgroupSize, MergeNum, Predicate);
        }
    }
}

template <class T, class PREDICATE_CLASS>
void StableSort(T* First, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    StableSortInternal(First, Num, TDereferenceWrapper<T, PREDICATE_CLASS>(Predicate));
}

template <class T, class PREDICATE_CLASS>
void StableSort(T** First, const int32_t Num, const PREDICATE_CLASS& Predicate)
{
    StableSortInternal(First, Num, TDereferenceWrapper<T*, PREDICATE_CLASS>(Predicate));
}
