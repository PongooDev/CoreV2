#pragma once

#include <cwctype>

// Epic's TChar (Misc/Char.h): the wide-character tests and case changes, as the CRT's isw* and tow* give them.
template <typename CharType>
struct TChar
{
    static CharType ToUpper(CharType Char)
    {
        return static_cast<CharType>(std::towupper(Char));
    }

    static CharType ToLower(CharType Char)
    {
        return static_cast<CharType>(std::towlower(Char));
    }

    static bool IsUpper(CharType Char)
    {
        return std::iswupper(Char) != 0;
    }

    static bool IsLower(CharType Char)
    {
        return std::iswlower(Char) != 0;
    }

    static bool IsAlpha(CharType Char)
    {
        return std::iswalpha(Char) != 0;
    }

    static bool IsDigit(CharType Char)
    {
        return std::iswdigit(Char) != 0;
    }

    static bool IsAlnum(CharType Char)
    {
        return std::iswalnum(Char) != 0;
    }

    static bool IsHexDigit(CharType Char)
    {
        return std::iswxdigit(Char) != 0;
    }

    static bool IsWhitespace(CharType Char)
    {
        return std::iswspace(Char) != 0;
    }
};

using FChar = TChar<wchar_t>;
