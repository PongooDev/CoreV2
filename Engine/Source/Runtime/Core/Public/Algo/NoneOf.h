#pragma once

namespace Algo
{
    // Epic's Algo::NoneOf (Algo/NoneOf.h): whether Predicate holds for no element of Range.
    template <typename RangeType, typename PredicateType>
    inline bool NoneOf(const RangeType& Range, PredicateType Predicate)
    {
        for (const auto& Element : Range)
        {
            if (Predicate(Element))
            {
                return false;
            }
        }
        return true;
    }
}
