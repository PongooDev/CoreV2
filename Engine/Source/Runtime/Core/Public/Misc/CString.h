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

    static int32_t Strcmp(const T* String1, const T* String2)
    {
        return wcscmp(String1, String2);
    }

    static int32_t Strncmp(const T* String1, const T* String2, size_t Count)
    {
        return wcsncmp(String1, String2, Count);
    }

    static int32_t Strnicmp(const T* String1, const T* String2, size_t Count)
    {
        return _wcsnicmp(String1, String2, Count);
    }

    static int32_t Atoi(const T* String)
    {
        return _wtoi(String);
    }

    static int64_t Atoi64(const T* String)
    {
        return _wtoi64(String);
    }

    static float Atof(const T* String)
    {
        return static_cast<float>(_wtof(String));
    }

    static double Strtod(const T* Start, T** End)
    {
        return wcstod(Start, End);
    }

    // Epic's Strtoi: wcstol, whose long is 32 bits on Windows.
    static int32_t Strtoi(const T* Start, T** End, int32_t Base)
    {
        return static_cast<int32_t>(wcstol(Start, End, Base));
    }
};

using FCString = TCString<wchar_t>;
