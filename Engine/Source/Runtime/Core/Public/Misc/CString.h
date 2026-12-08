#pragma once

#include <cstdint>
#include <cstdlib>
#include <cwchar>

namespace ESearchCase
{
    enum Type
    {
        CaseSensitive,
        IgnoreCase,
    };
}

namespace ESearchDir
{
    enum Type
    {
        FromStart,
        FromEnd,
    };
}

// Epic's TCString (Misc/CString.h): the CRT's wide string functions under Epic's names.
template <typename T>
struct TCString
{
    static size_t Strlen(const T* String)
    {
        return wcslen(String);
    }

    static int32_t Strncmp(const T* String1, const T* String2, size_t Count)
    {
        return wcsncmp(String1, String2, Count);
    }

    static int32_t Atoi(const T* String)
    {
        return _wtoi(String);
    }

    static float Atof(const T* String)
    {
        return static_cast<float>(_wtof(String));
    }

    static double Strtod(const T* Start, T** End)
    {
        return wcstod(Start, End);
    }
};

using FCString = TCString<wchar_t>;
