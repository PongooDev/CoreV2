#pragma once

#include <cstddef>
#include <utility>

// Epic's UE_ARRAY_COUNT (Templates/UnrealTemplate.h): the number of elements of a C array.
template <typename T, size_t N>
char (&UEArrayCountHelper(const T (&)[N]))[N + 1];

#define UE_ARRAY_COUNT(Array) (sizeof(UEArrayCountHelper(Array)) - 1)

// Epic's Swap: the two values exchanged by moves.
template <typename T>
inline void Swap(T& A, T& B)
{
    T Temp = std::move(A);
    A = std::move(B);
    B = std::move(Temp);
}
