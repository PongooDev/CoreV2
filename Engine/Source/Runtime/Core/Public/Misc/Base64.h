#pragma once

#include "Containers/Array.h"

#include <cstdint>

class FString;

struct FBase64
{
    // Epic's Encode: standard alphabet, '=' padded. The FString overload encodes its characters as ANSI (TCHAR_TO_ANSI:
    // anything past 0x7F is '?').
    static FString Encode(const uint8_t* Source, uint32_t Length);
    static FString Encode(const TArray<uint8_t>& Source);
    static FString Encode(const FString& Source);

    // The bytes Source decodes to (standard alphabet, '=' padded), or 0 when its length isn't a multiple of four.
    static int32_t GetDecodedDataSize(const FString& Source);
    static bool Decode(const FString& Source, TArray<uint8_t>& OutDest);
};
