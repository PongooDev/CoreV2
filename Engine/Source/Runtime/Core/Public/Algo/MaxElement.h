#pragma once

#include "Templates/UnrealTemplate.h"

namespace Algo
{
    // Epic's Algo::MaxElement (Algo/MaxElement.h): the first largest element of Range by operator<, or nullptr when it
    // is empty.
    template <typename RangeType>
    inline auto MaxElement(RangeType& Range) -> decltype(GetData(Range))
    {
        decltype(GetData(Range)) Result = nullptr;
        for (auto& Element : Range)
        {
            if (!Result || *Result < Element)
            {
                Result = &Element;
            }
        }
        return Result;
    }

}
