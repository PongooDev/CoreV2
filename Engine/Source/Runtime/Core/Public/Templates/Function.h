#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

// Epic's TFunctionRef (Templates/Function.h): a non-owning reference to a callable, valid while the callable lives (a
// parameter's lambda for the call). Not nullable.
template <typename FuncType>
class TFunctionRef;

template <typename Ret, typename... ParamTypes>
class TFunctionRef<Ret(ParamTypes...)>
{
public:
    template <typename FunctorType, typename = std::enable_if_t<!std::is_same_v<std::decay_t<FunctorType>, TFunctionRef>>>
    TFunctionRef(FunctorType&& InFunc)
        : Ptr(const_cast<void*>(static_cast<const void*>(&InFunc)))
        , Callable(&Call<std::remove_reference_t<FunctorType>>)
    {
    }

    TFunctionRef(const TFunctionRef&) = default;
    TFunctionRef& operator=(const TFunctionRef&) = delete;

    Ret operator()(ParamTypes... Params) const
    {
        return Callable(Ptr, Params...);
    }

private:
    template <typename FunctorType>
    static Ret Call(void* Obj, ParamTypes&... Params)
    {
        return (*static_cast<FunctorType*>(Obj))(std::forward<ParamTypes>(Params)...);
    }

    void* Ptr;
    Ret (*Callable)(void*, ParamTypes&...);
};

// Epic's TFunction (Templates/Function.h): an owning, copyable callable; empty until one is set. The callable lives on
// Core's heap (not the game's FMalloc).
template <typename FuncType>
class TFunction;

template <typename Ret, typename... ParamTypes>
class TFunction<Ret(ParamTypes...)>
{
    struct IFunction_OwnedObject
    {
        virtual ~IFunction_OwnedObject() = default;
        virtual IFunction_OwnedObject* Clone() const = 0;
        virtual Ret Call(ParamTypes&... Params) = 0;
    };

    template <typename FunctorType>
    struct TFunction_OwnedObject : IFunction_OwnedObject
    {
        template <typename ArgType>
        explicit TFunction_OwnedObject(ArgType&& InObj)
            : Obj(std::forward<ArgType>(InObj))
        {
        }

        IFunction_OwnedObject* Clone() const override
        {
            return new TFunction_OwnedObject(Obj);
        }

        Ret Call(ParamTypes&... Params) override
        {
            return Obj(std::forward<ParamTypes>(Params)...);
        }

        FunctorType Obj;
    };

public:
    TFunction(std::nullptr_t = nullptr)
    {
    }

    template <typename FunctorType, typename = std::enable_if_t<!std::is_same_v<std::decay_t<FunctorType>, TFunction> && !std::is_same_v<std::decay_t<FunctorType>, std::nullptr_t>>>
    TFunction(FunctorType&& InFunc)
        : Owned(new TFunction_OwnedObject<std::decay_t<FunctorType>>(std::forward<FunctorType>(InFunc)))
    {
    }

    TFunction(const TFunction& Other)
        : Owned(Other.Owned ? Other.Owned->Clone() : nullptr)
    {
    }

    TFunction(TFunction&& Other) noexcept
        : Owned(Other.Owned)
    {
        Other.Owned = nullptr;
    }

    TFunction& operator=(TFunction Other) noexcept
    {
        std::swap(Owned, Other.Owned);
        return *this;
    }

    ~TFunction()
    {
        delete Owned;
    }

    explicit operator bool() const
    {
        return Owned != nullptr;
    }

    Ret operator()(ParamTypes... Params) const
    {
        return Owned->Call(Params...);
    }

private:
    IFunction_OwnedObject* Owned = nullptr;
};
