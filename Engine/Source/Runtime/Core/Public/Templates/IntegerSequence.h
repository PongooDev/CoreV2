#pragma once

// Epic's TIntegerSequence (Templates/IntegerSequence.h): a pack of indices for a template to expand (TTuple's).
template <typename T, T... Indices>
struct TIntegerSequence
{
};

// MSVC's and clang's built-in, as Epic's.
template <typename T, T N>
using TMakeIntegerSequence = __make_integer_seq<TIntegerSequence, T, N>;
