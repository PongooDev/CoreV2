#pragma once

#include <cstdint>

// Epic's TStaticArray (Containers/StaticArray.h): NumElements elements held inline, value-initialized.
template <typename InElementType, uint32_t NumElements>
class TStaticArray
{
public:
    TStaticArray()
        : Elements()
    {
    }

    InElementType& operator[](uint32_t Index) { return Elements[Index]; }
    const InElementType& operator[](uint32_t Index) const { return Elements[Index]; }

    static constexpr int32_t Num() { return NumElements; }

    InElementType* begin() { return Elements; }
    InElementType* end() { return Elements + NumElements; }
    const InElementType* begin() const { return Elements; }
    const InElementType* end() const { return Elements + NumElements; }

private:
    InElementType Elements[NumElements];
};
