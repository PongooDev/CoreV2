#pragma once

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
