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

    TOptional(OptionalType&& InValue)
    {
        new (&Value) OptionalType(std::move(InValue));
        bIsSet = true;
    }

    TOptional(TOptional&& InValue)
    {
        if (InValue.bIsSet)
        {
            new (&Value) OptionalType(std::move(InValue.GetValue()));
            bIsSet = true;
            InValue.Reset();
        }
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

    TOptional& operator=(TOptional&& InValue)
    {
        if (&InValue != this)
        {
            Reset();
            if (InValue.bIsSet)
            {
                new (&Value) OptionalType(std::move(InValue.GetValue()));
                bIsSet = true;
                InValue.Reset();
            }
        }
        return *this;
    }

    TOptional& operator=(const OptionalType& InValue)
    {
        Reset();
        new (&Value) OptionalType(InValue);
        bIsSet = true;
        return *this;
    }

    ~TOptional()
    {
        Reset();
    }

    template <typename... ArgsType>
    OptionalType& Emplace(ArgsType&&... Args)
    {
        Reset();
        OptionalType* Result = new (&Value) OptionalType(std::forward<ArgsType>(Args)...);
        bIsSet = true;
        return *Result;
    }

    friend bool operator==(const TOptional& Lhs, const TOptional& Rhs)
    {
        if (Lhs.bIsSet != Rhs.bIsSet)
        {
            return false;
        }
        return !Lhs.bIsSet || Lhs.GetValue() == Rhs.GetValue();
    }

    friend bool operator!=(const TOptional& Lhs, const TOptional& Rhs)
    {
        return !(Lhs == Rhs);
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

    explicit operator bool() const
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

    const OptionalType* operator->() const
    {
        return &GetValue();
    }

    OptionalType* operator->()
    {
        return &GetValue();
    }

    // The value when set, DefaultValue otherwise.
    const OptionalType& Get(const OptionalType& DefaultValue) const
    {
        return bIsSet ? GetValue() : DefaultValue;
    }

private:
    alignas(OptionalType) unsigned char Value[sizeof(OptionalType)] = {};
    bool bIsSet = false;
};
