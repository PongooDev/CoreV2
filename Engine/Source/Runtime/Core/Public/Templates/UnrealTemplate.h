#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

// Epic's UE_ARRAY_COUNT (Templates/UnrealTemplate.h): the number of elements of a C array.
template <typename T, size_t N>
char (&UEArrayCountHelper(const T (&)[N]))[N + 1];

#define UE_ARRAY_COUNT(Array) (sizeof(UEArrayCountHelper(Array)) - 1)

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
