#pragma once

namespace Algo
{
    // Epic's Algo::Find (Algo/Find.h): the first element of Range equal to Value, or nullptr.
    template <typename RangeType, typename ValueType>
    inline auto Find(RangeType& Range, const ValueType& Value) -> decltype(&*Range.begin())
    {
        for (auto& Element : Range)
        {
            if (Element == Value)
            {
                return &Element;
            }
        }
        return nullptr;
    }

    // Epic's Algo::FindByPredicate: the first element of Range Predicate holds for, or nullptr.
    template <typename RangeType, typename PredicateType>
    inline auto FindByPredicate(RangeType& Range, PredicateType Predicate) -> decltype(&*Range.begin())
    {
        for (auto& Element : Range)
        {
            if (Predicate(Element))
            {
                return &Element;
            }
        }
        return nullptr;
    }
}
