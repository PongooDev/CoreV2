#pragma once

#include "Misc/Optional.h"

#include <utility>

// Epic's MakeValue / MakeError proxies (Templates/ValueOrError.h): what a TValueOrError is built from.
template <typename ValueType>
struct TValueOrError_ValueProxy
{
    ValueType Value;
};

template <typename ErrorType>
struct TValueOrError_ErrorProxy
{
    ErrorType Error;
};

template <typename ValueType>
TValueOrError_ValueProxy<std::decay_t<ValueType>> MakeValue(ValueType&& Value)
{
    return { std::forward<ValueType>(Value) };
}

template <typename ErrorType>
TValueOrError_ErrorProxy<std::decay_t<ErrorType>> MakeError(ErrorType&& Error)
{
    return { std::forward<ErrorType>(Error) };
}

// Epic's TValueOrError: a value, or the error that stopped one being made.
template <typename ValueType, typename ErrorType>
class TValueOrError
{
public:
    template <typename OtherType>
    TValueOrError(TValueOrError_ValueProxy<OtherType>&& Proxy)
    {
        Value.Emplace(std::move(Proxy.Value));
    }

    template <typename OtherType>
    TValueOrError(TValueOrError_ErrorProxy<OtherType>&& Proxy)
    {
        Error.Emplace(std::move(Proxy.Error));
    }

    bool IsValid() const
    {
        return Value.IsSet();
    }

    bool HasError() const
    {
        return Error.IsSet();
    }

    const ValueType& GetValue() const
    {
        return Value.GetValue();
    }

    ValueType& GetValue()
    {
        return Value.GetValue();
    }

    const ErrorType& GetError() const
    {
        return Error.GetValue();
    }

    ErrorType& GetError()
    {
        return Error.GetValue();
    }

private:
    TOptional<ValueType> Value;
    TOptional<ErrorType> Error;
};
