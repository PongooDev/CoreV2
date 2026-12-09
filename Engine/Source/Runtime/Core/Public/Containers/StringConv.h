#pragma once

#include "Containers/Array.h"

#include <cstdint>

// Epic's FTCHARToUTF8 / FUTF8ToTCHAR (Containers/StringConv.h): a TCHAR string as UTF-8 and back, Get() null-terminated
// and Length() without the terminator. The text goes through Windows' own UTF-8 conversion (the OS boundary), so an
// unpaired surrogate or an invalid byte comes out as Windows makes it (U+FFFD).
class FTCHARToUTF8
{
public:
    explicit FTCHARToUTF8(const wchar_t* Source, int32_t SourceLen = -1)
    {
        const int32_t Count = Source ? (SourceLen < 0 ? static_cast<int32_t>(wcslen(Source)) : SourceLen) : 0;
        const int32_t Size = Count > 0 ? WideCharToMultiByte(CP_UTF8, 0, Source, Count, nullptr, 0, nullptr, nullptr) : 0;
        Buffer.AddZeroed((Size > 0 ? Size : 0) + 1);
        if (Size > 0)
        {
            WideCharToMultiByte(CP_UTF8, 0, Source, Count, Buffer.GetData(), Size, nullptr, nullptr);
        }
    }

    const char* Get() const
    {
        return Buffer.GetData();
    }

    int32_t Length() const
    {
        return Buffer.Num() - 1;
    }

private:
    TArray<char> Buffer;
};

class FUTF8ToTCHAR
{
public:
    explicit FUTF8ToTCHAR(const char* Source, int32_t SourceLen = -1)
    {
        const int32_t Count = Source ? (SourceLen < 0 ? static_cast<int32_t>(strlen(Source)) : SourceLen) : 0;
        const int32_t Size = Count > 0 ? MultiByteToWideChar(CP_UTF8, 0, Source, Count, nullptr, 0) : 0;
        Buffer.AddZeroed((Size > 0 ? Size : 0) + 1);
        if (Size > 0)
        {
            MultiByteToWideChar(CP_UTF8, 0, Source, Count, Buffer.GetData(), Size);
        }
    }

    const wchar_t* Get() const
    {
        return Buffer.GetData();
    }

    int32_t Length() const
    {
        return Buffer.Num() - 1;
    }

private:
    TArray<wchar_t> Buffer;
};
