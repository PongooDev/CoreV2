#pragma once

namespace Algo
{
    // Epic's Algo::AllOf (Algo/AllOf.h): whether Predicate holds for every element of Range.
    template <typename RangeType, typename PredicateType>
    inline bool AllOf(const RangeType& Range, PredicateType Predicate)
    {
        for (const auto& Element : Range)
        {
            if (!Predicate(Element))
            {
                return false;
            }
        }
        return true;
    }
}
