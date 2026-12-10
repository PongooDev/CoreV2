#pragma once

#include <cstdint>
#include <type_traits>

// Epic's compile-time printf check (UE 5.2's Misc/FormatStringSan.h, UE_VALIDATE_FORMAT_STRING), for the conversions
// Core's lines use. UE_LOG runs it on every line: an FString given to %s instead of *String, or a 64-bit value given
// to %d or %X without ll, fails the build at the line. The error names the position (-1 too few arguments, -2 too
// many, -3 a conversion this check doesn't know) and every argument's type.
namespace UE::Core::Private::FormatStringSan
{
    template <typename... ArgTypes>
    struct TArgList
    {
    };

    // By value, as varargs take them: arrays decay to pointers and bit-fields are accepted.
    template <typename... ArgTypes>
    TArgList<std::remove_cv_t<ArgTypes>...> GetArgTypes(ArgTypes...);

    enum class EArgKind : uint8_t
    {
        Invalid,
        Int32,
        Int64,
        Double,
        String,
        Pointer,
    };

    template <typename T>
    consteval EArgKind KindOf()
    {
        // bool promotes to int as Epic's own lines pass it (%d, %i).
        if constexpr (std::is_integral_v<T>)
        {
            return sizeof(T) <= 4 ? EArgKind::Int32 : EArgKind::Int64;
        }
        else if constexpr (std::is_floating_point_v<T>)
        {
            return EArgKind::Double;
        }
        else if constexpr (std::is_same_v<T, const wchar_t*> || std::is_same_v<T, wchar_t*>)
        {
            return EArgKind::String;
        }
        else if constexpr (std::is_pointer_v<T> || std::is_null_pointer_v<T>)
        {
            return EArgKind::Pointer;
        }
        else
        {
            return EArgKind::Invalid;
        }
    }

    // Only a match has Value, so a mismatch fails at the line itself: "'Value': is not a member of 'TReport<2,TArgList<int,float>>'".
    template <int32_t Result, typename ArgList>
    struct TReport
    {
    };

    template <typename ArgList>
    struct TReport<0, ArgList>
    {
        static constexpr bool Value = true;
    };

    template <typename ArgList>
    struct TValidate;

    template <typename... ArgTypes>
    struct TValidate<TArgList<ArgTypes...>>
    {
        template <uint32_t N>
        static consteval int32_t Check(const wchar_t (&Format)[N])
        {
            constexpr EArgKind Kinds[] = { KindOf<ArgTypes>()..., EArgKind::Invalid };
            constexpr int32_t NumArgs = sizeof...(ArgTypes);
            int32_t Next = 0;
            const auto Take = [&](EArgKind Wanted) -> int32_t
            {
                if (Next >= NumArgs)
                {
                    return -1;
                }
                const EArgKind Kind = Kinds[Next++];
                const bool bMatches = Kind == Wanted || (Wanted == EArgKind::Pointer && Kind == EArgKind::String);
                return bMatches ? 0 : Next;
            };

            for (uint32_t Index = 0; Index + 1 < N && Format[Index]; ++Index)
            {
                if (Format[Index] != L'%')
                {
                    continue;
                }
                ++Index;
                if (Format[Index] == L'%')
                {
                    continue;
                }
                while (Format[Index] == L'-' || Format[Index] == L'+' || Format[Index] == L' ' || Format[Index] == L'#' || Format[Index] == L'0')
                {
                    ++Index;
                }
                if (Format[Index] == L'*')
                {
                    if (const int32_t Result = Take(EArgKind::Int32))
                    {
                        return Result;
                    }
                    ++Index;
                }
                while (Format[Index] >= L'0' && Format[Index] <= L'9')
                {
                    ++Index;
                }
                if (Format[Index] == L'.')
                {
                    ++Index;
                    if (Format[Index] == L'*')
                    {
                        if (const int32_t Result = Take(EArgKind::Int32))
                        {
                            return Result;
                        }
                        ++Index;
                    }
                    while (Format[Index] >= L'0' && Format[Index] <= L'9')
                    {
                        ++Index;
                    }
                }

                bool b64 = false;
                if (Format[Index] == L'l' && Format[Index + 1] == L'l')
                {
                    b64 = true;
                    Index += 2;
                }
                else if (Format[Index] == L'I' && Format[Index + 1] == L'6' && Format[Index + 2] == L'4')
                {
                    b64 = true;
                    Index += 3;
                }
                else if (Format[Index] == L'z')
                {
                    b64 = sizeof(size_t) == 8;
                    ++Index;
                }
                else if (Format[Index] == L'l' || Format[Index] == L'h')
                {
                    ++Index;
                }

                int32_t Result = 0;
                switch (Format[Index])
                {
                case L'd':
                case L'i':
                case L'u':
                case L'x':
                case L'X':
                case L'o':
                    Result = Take(b64 ? EArgKind::Int64 : EArgKind::Int32);
                    break;
                case L'c':
                    Result = b64 ? -3 : Take(EArgKind::Int32);
                    break;
                case L's':
                    Result = Take(EArgKind::String);
                    break;
                case L'f':
                case L'F':
                case L'e':
                case L'E':
                case L'g':
                case L'G':
                case L'a':
                case L'A':
                    Result = Take(EArgKind::Double);
                    break;
                case L'p':
                    Result = Take(EArgKind::Pointer);
                    break;
                default:
                    Result = -3;
                    break;
                }
                if (Result)
                {
                    return Result;
                }
            }
            return Next == NumArgs ? 0 : -2;
        }

        template <int32_t Result>
        using TResult = TReport<Result, TArgList<ArgTypes...>>;
    };
}

#define UE_VALIDATE_FORMAT_STRING(Format, ...) \
    { \
        using FValidateFormat = ::UE::Core::Private::FormatStringSan::TValidate<decltype(::UE::Core::Private::FormatStringSan::GetArgTypes(__VA_ARGS__))>; \
        static_assert(FValidateFormat::template TResult<FValidateFormat::Check(Format)>::Value); \
    }
