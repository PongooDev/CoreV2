#pragma once

#include "Templates/IntegerSequence.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

template <typename... Types>
struct TTuple;

namespace UE4Tuple_Private
{
    enum EForwardingConstructor { ForwardingConstructor };

    // One element, told apart from same-typed ones by its index.
    template <typename T, uint32_t Index>
    struct TTupleBaseElement
    {
        template <typename ArgType>
        explicit TTupleBaseElement(EForwardingConstructor, ArgType&& Arg)
            : Value(std::forward<ArgType>(Arg))
        {
        }

        TTupleBaseElement()
            : Value()
        {
        }

        TTupleBaseElement(TTupleBaseElement&&) = default;
        TTupleBaseElement(const TTupleBaseElement&) = default;
        TTupleBaseElement& operator=(TTupleBaseElement&&) = default;
        TTupleBaseElement& operator=(const TTupleBaseElement&) = default;

        T Value;
    };

    template <uint32_t Index, typename... Types>
    struct TNthTypeFromParameterPack;

    template <uint32_t Index, typename T, typename... OtherTypes>
    struct TNthTypeFromParameterPack<Index, T, OtherTypes...>
    {
        using Type = typename TNthTypeFromParameterPack<Index - 1, OtherTypes...>::Type;
    };

    template <typename T, typename... OtherTypes>
    struct TNthTypeFromParameterPack<0, T, OtherTypes...>
    {
        using Type = T;
    };

    template <typename Indices, typename... Types>
    struct TTupleBase;

    template <uint32_t... Indices, typename... Types>
    struct TTupleBase<TIntegerSequence<uint32_t, Indices...>, Types...> : TTupleBaseElement<Types, Indices>...
    {
        template <typename... ArgTypes>
        explicit TTupleBase(EForwardingConstructor, ArgTypes&&... Args)
            : TTupleBaseElement<Types, Indices>(ForwardingConstructor, std::forward<ArgTypes>(Args))...
        {
        }

        TTupleBase() = default;
        TTupleBase(TTupleBase&&) = default;
        TTupleBase(const TTupleBase&) = default;
        TTupleBase& operator=(TTupleBase&&) = default;
        TTupleBase& operator=(const TTupleBase&) = default;

        template <uint32_t Index>
        typename TNthTypeFromParameterPack<Index, Types...>::Type& Get()
        {
            return static_cast<TTupleBaseElement<typename TNthTypeFromParameterPack<Index, Types...>::Type, Index>&>(*this).Value;
        }

        template <uint32_t Index>
        const typename TNthTypeFromParameterPack<Index, Types...>::Type& Get() const
        {
            return static_cast<const TTupleBaseElement<typename TNthTypeFromParameterPack<Index, Types...>::Type, Index>&>(*this).Value;
        }

        // Func(Args..., the elements...): a delegate's call with its payload after the call's own parameters.
        template <typename FuncType, typename... ArgTypes>
        decltype(auto) ApplyAfter(FuncType&& Func, ArgTypes&&... Args) const
        {
            return Func(std::forward<ArgTypes>(Args)..., this->template Get<Indices>()...);
        }

        // Func(the elements..., Args...).
        template <typename FuncType, typename... ArgTypes>
        decltype(auto) ApplyBefore(FuncType&& Func, ArgTypes&&... Args) const
        {
            return Func(this->template Get<Indices>()..., std::forward<ArgTypes>(Args)...);
        }

        friend bool operator==(const TTupleBase& Lhs, const TTupleBase& Rhs)
        {
            return ((Lhs.template Get<Indices>() == Rhs.template Get<Indices>()) && ...);
        }

        friend bool operator!=(const TTupleBase& Lhs, const TTupleBase& Rhs)
        {
            return !(Lhs == Rhs);
        }
    };
}

// Epic's TTuple (Templates/Tuple.h): a fixed set of values of any types, read with Get<Index>() or a structured binding.
template <typename... Types>
struct TTuple : UE4Tuple_Private::TTupleBase<TMakeIntegerSequence<uint32_t, sizeof...(Types)>, Types...>
{
private:
    using Super = UE4Tuple_Private::TTupleBase<TMakeIntegerSequence<uint32_t, sizeof...(Types)>, Types...>;

public:
    template <typename... ArgTypes,
        typename = std::enable_if_t<sizeof...(ArgTypes) == sizeof...(Types) && sizeof...(Types) != 0 && (std::is_constructible_v<Types, ArgTypes&&> && ...)>>
    explicit TTuple(ArgTypes&&... Args)
        : Super(UE4Tuple_Private::ForwardingConstructor, std::forward<ArgTypes>(Args)...)
    {
    }

    TTuple() = default;
    TTuple(TTuple&&) = default;
    TTuple(const TTuple&) = default;
    TTuple& operator=(TTuple&&) = default;
    TTuple& operator=(const TTuple&) = default;
};

// Epic's TTupleArity: how many elements a tuple type has.
template <typename TupleType>
struct TTupleArity;

template <typename... Types>
struct TTupleArity<const TTuple<Types...>> : TTupleArity<TTuple<Types...>>
{
};

template <typename... Types>
struct TTupleArity<TTuple<Types...>>
{
    static constexpr uint32_t Value = sizeof...(Types);
};

// Epic's TTupleElement: the type of a tuple type's element at Index.
template <uint32_t Index, typename TupleType>
struct TTupleElement;

template <uint32_t Index, typename... Types>
struct TTupleElement<Index, TTuple<Types...>>
{
    using Type = typename UE4Tuple_Private::TNthTypeFromParameterPack<Index, Types...>::Type;
};

template <uint32_t Index, typename... Types>
struct TTupleElement<Index, const TTuple<Types...>>
{
    using Type = const typename UE4Tuple_Private::TNthTypeFromParameterPack<Index, Types...>::Type;
};

// Epic's MakeTuple: a tuple of decayed copies of Args (a string literal becomes its pointer).
template <typename... Types>
TTuple<std::decay_t<Types>...> MakeTuple(Types&&... Args)
{
    return TTuple<std::decay_t<Types>...>(std::forward<Types>(Args)...);
}

// Epic's Tie: a tuple of references to Args, to assign a tuple's elements into them.
template <typename... Types>
TTuple<Types&...> Tie(Types&... Args)
{
    return TTuple<Types&...>(Args...);
}

template <typename... Types>
uint32_t GetTypeHash(const TTuple<Types...>& Tuple)
{
    uint32_t Hash = 0;
    Tuple.ApplyAfter([&Hash](const auto&... Elements) { ((Hash = HashCombine(Hash, GetTypeHash(Elements))), ...); });
    return Hash;
}

inline uint32_t GetTypeHash(const TTuple<>&)
{
    return 0;
}

// Structured bindings (auto [A, B] = Tuple), as Epic's Tuple.h declares them: the std tuple protocol and a get found by
// argument-dependent lookup.
template <typename... Types>
struct std::tuple_size<TTuple<Types...>> : std::integral_constant<std::size_t, sizeof...(Types)>
{
};

template <std::size_t Index, typename... Types>
struct std::tuple_element<Index, TTuple<Types...>>
{
    using type = typename TTupleElement<static_cast<uint32_t>(Index), TTuple<Types...>>::Type;
};

template <std::size_t Index, typename... Types>
decltype(auto) get(TTuple<Types...>& Tuple)
{
    return Tuple.template Get<static_cast<uint32_t>(Index)>();
}

template <std::size_t Index, typename... Types>
decltype(auto) get(const TTuple<Types...>& Tuple)
{
    return Tuple.template Get<static_cast<uint32_t>(Index)>();
}

template <std::size_t Index, typename... Types>
decltype(auto) get(TTuple<Types...>&& Tuple)
{
    return MoveTemp(Tuple.template Get<static_cast<uint32_t>(Index)>());
}
