#pragma once

namespace Algo
{
    // Epic's Algo::AnyOf (Algo/AnyOf.h): whether Predicate holds for any element of Range.
    template <typename RangeType, typename PredicateType>
    inline bool AnyOf(const RangeType& Range, PredicateType Predicate)
    {
        for (const auto& Element : Range)
        {
            if (Predicate(Element))
            {
                return true;
            }
        }
        return false;
    }
}
