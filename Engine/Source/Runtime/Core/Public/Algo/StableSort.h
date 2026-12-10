#pragma once

#include "Templates/Sorting.h"
#include "Templates/UnrealTemplate.h"

namespace Algo
{
    // Epic's Algo::StableSort (Algo/StableSort.h): Range sorted by Predicate (given the elements themselves), elements it
    // calls equal keeping their order, so the result is the one std::stable_sort gives.
    template <typename RangeType, typename PredicateType>
    inline void StableSort(RangeType& Range, PredicateType Predicate)
    {
        StableSortInternal(GetData(Range), static_cast<int32_t>(GetNum(Range)), Predicate);
    }

    template <typename RangeType>
    inline void StableSort(RangeType& Range)
    {
        StableSort(Range, [](const auto& A, const auto& B) { return A < B; });
    }
}
