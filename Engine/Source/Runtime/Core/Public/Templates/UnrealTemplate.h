#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

// Epic's UE_ARRAY_COUNT (Templates/UnrealTemplate.h): the number of elements of a C array.
template <typename T, size_t N>
char (&UEArrayCountHelper(const T (&)[N]))[N + 1];

#define UE_ARRAY_COUNT(Array) (sizeof(UEArrayCountHelper(Array)) - 1)

// Epic's GetData / GetNum: a C array's or a container's (GetData(), Num()) elements, for Algo::.
template <typename T, size_t N>
constexpr T* GetData(T (&Container)[N])
{
    return Container;
}

template <typename T, size_t N>
constexpr size_t GetNum(T (&)[N])
{
    return N;
}

template <typename ContainerType>
constexpr auto GetData(ContainerType&& Container) -> decltype(Container.GetData())
{
    return Container.GetData();
}

template <typename ContainerType>
constexpr auto GetNum(ContainerType&& Container) -> decltype(Container.Num())
{
    return Container.Num();
}

// Epic's MoveTemp: Obj as an rvalue, so it is moved from (std::move's cast).
template <typename T>
inline std::remove_reference_t<T>&& MoveTemp(T&& Obj)
{
    return static_cast<std::remove_reference_t<T>&&>(Obj);
}

// Epic's Swap: the two values exchanged by moves.
template <typename T>
inline void Swap(T& A, T& B)
{
    T Temp = MoveTemp(A);
    A = MoveTemp(B);
    B = MoveTemp(Temp);
}

// Epic's Exchange: sets Value to NewValue and returns what it was (std::exchange's contract).
template <typename T, typename ArgType = T>
inline T Exchange(T& Value, ArgType&& NewValue)
{
    T OldValue = MoveTemp(Value);
    Value = static_cast<ArgType&&>(NewValue);
    return OldValue;
}
