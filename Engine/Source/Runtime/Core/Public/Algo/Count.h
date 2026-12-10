#pragma once

#include <cstddef>

namespace Algo
{
    // Epic's Algo::Count (Algo/Count.h): how many elements of Input equal Value.
    template <typename InT, typename ValueT>
    inline size_t Count(const InT& Input, const ValueT& Value)
    {
        size_t Result = 0;
        for (const auto& Element : Input)
        {
            if (Element == Value)
            {
                ++Result;
            }
        }
        return Result;
    }

    // Epic's Algo::CountIf: how many elements of Input Predicate holds for.
    template <typename InT, typename PredicateT>
    inline size_t CountIf(const InT& Input, PredicateT Predicate)
    {
        size_t Result = 0;
        for (const auto& Element : Input)
        {
            if (Predicate(Element))
            {
                ++Result;
            }
        }
        return Result;
    }
}
