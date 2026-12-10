#pragma once

#include "Templates/Sorting.h"
#include "Templates/UnrealTemplate.h"

namespace Algo
{
    // Epic's Algo::Sort (Algo/Sort.h): Range sorted by Predicate, which gets the elements themselves (no dereference of
    // pointers, unlike TArray::Sort). Epic's body is Algo::IntroSort; Core's is the quicksort under Templates/Sorting.h's
    // Sort. Both are unstable: the order of elements Predicate calls equal is the sort's own, so use Algo::StableSort
    // unless Predicate is a strict total order.
    template <typename RangeType, typename PredicateType>
    inline void Sort(RangeType& Range, PredicateType Predicate)
    {
        SortInternal(GetData(Range), static_cast<int32_t>(GetNum(Range)), Predicate);
    }

    template <typename RangeType>
    inline void Sort(RangeType& Range)
    {
        Sort(Range, [](const auto& A, const auto& B) { return A < B; });
    }
}
