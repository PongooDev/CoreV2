#pragma once

#include <new>
#include <utility>

// UE 4.23's TOptional layout (Misc/Optional.h): the value's bytes, then bIsSet.
template <typename OptionalType>
struct TOptional
{
    TOptional() = default;

    TOptional(const OptionalType& InValue)
    {
        new (&Value) OptionalType(InValue);
        bIsSet = true;
    }

    TOptional(const TOptional& InValue)
    {
        if (InValue.bIsSet)
        {
            new (&Value) OptionalType(InValue.GetValue());
            bIsSet = true;
        }
    }

    TOptional& operator=(const TOptional& InValue)
    {
        if (&InValue != this)
        {
            Reset();
            if (InValue.bIsSet)
            {
                new (&Value) OptionalType(InValue.GetValue());
                bIsSet = true;
            }
        }
        return *this;
    }

    ~TOptional()
    {
        Reset();
    }

    void Reset()
    {
        if (bIsSet)
        {
            GetValue().~OptionalType();
            bIsSet = false;
        }
    }

    bool IsSet() const
    {
        return bIsSet;
    }

    const OptionalType& GetValue() const
    {
        return *reinterpret_cast<const OptionalType*>(&Value);
    }

    OptionalType& GetValue()
    {
        return *reinterpret_cast<OptionalType*>(&Value);
    }

private:
    alignas(OptionalType) unsigned char Value[sizeof(OptionalType)] = {};
    bool bIsSet = false;
};
