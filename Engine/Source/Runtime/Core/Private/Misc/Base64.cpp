#include "pch.h"
#include "Misc/Base64.h"
#include "Containers/UnrealString.h"

namespace
{
    // The 6-bit value of a base64 character, '=' as 0, or -1 for anything else.
    int32_t DecodeChar(wchar_t Char)
    {
        if (Char >= L'A' && Char <= L'Z') return Char - L'A';
        if (Char >= L'a' && Char <= L'z') return Char - L'a' + 26;
        if (Char >= L'0' && Char <= L'9') return Char - L'0' + 52;
        if (Char == L'+') return 62;
        if (Char == L'/') return 63;
        if (Char == L'=') return 0;
        return -1;
    }
}

int32_t FBase64::GetDecodedDataSize(const FString& Source)
{
    const int32_t Length = Source.Len();
    if (Length % 4 != 0)
    {
        return 0;
    }
    int32_t NumBytes = Length / 4 * 3;
    if (Length > 0 && (*Source)[Length - 1] == L'=')
    {
        --NumBytes;
        if ((*Source)[Length - 2] == L'=')
        {
            --NumBytes;
        }
    }
    return NumBytes;
}

bool FBase64::Decode(const FString& Source, TArray<uint8_t>& OutDest)
{
    const int32_t Length = Source.Len();
    if (Length % 4 != 0)
    {
        return false;
    }
    const int32_t Size = GetDecodedDataSize(Source);
    OutDest.Reset();
    OutDest.AddUninitialized(Size);
    const wchar_t* Text = *Source;
    int32_t Written = 0;
    for (int32_t Index = 0; Index < Length; Index += 4)
    {
        uint32_t Group = 0;
        for (int32_t Char = 0; Char < 4; ++Char)
        {
            const int32_t Value = DecodeChar(Text[Index + Char]);
            if (Value < 0)
            {
                OutDest.Reset();
                return false;
            }
            Group = (Group << 6) | static_cast<uint32_t>(Value);
        }
        for (int32_t Byte = 0; Byte < 3 && Written < Size; ++Byte)
        {
            OutDest[Written++] = static_cast<uint8_t>(Group >> (16 - 8 * Byte));
        }
    }
    return true;
}

FString FBase64::Encode(const uint8_t* Source, uint32_t Length)
{
    static constexpr wchar_t Alphabet[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    FString Result;
    Result.Reserve(static_cast<int32_t>((Length + 2) / 3 * 4) + 1);
    for (uint32_t Index = 0; Index < Length; Index += 3)
    {
        const uint32_t Count = Length - Index < 3 ? Length - Index : 3;
        uint32_t Bits = 0;
        for (uint32_t Byte = 0; Byte < 3; ++Byte)
        {
            Bits = (Bits << 8) | (Byte < Count ? Source[Index + Byte] : 0u);
        }
        for (uint32_t Sextet = 0; Sextet < 4; ++Sextet)
        {
            Result.AppendChar(Sextet <= Count ? Alphabet[(Bits >> (18 - 6 * Sextet)) & 0x3F] : L'=');
        }
    }
    return Result;
}

FString FBase64::Encode(const TArray<uint8_t>& Source)
{
    return Encode(Source.GetData(), static_cast<uint32_t>(Source.Num()));
}

FString FBase64::Encode(const FString& Source)
{
    TArray<uint8_t> Ansi;
    Ansi.Reserve(Source.Len());
    for (int32_t Index = 0; Index < Source.Len(); ++Index)
    {
        const wchar_t Char = (*Source)[Index];
        Ansi.Add(Char < 0x80 ? static_cast<uint8_t>(Char) : static_cast<uint8_t>('?'));
    }
    return Encode(Ansi);
}
