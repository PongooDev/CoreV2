#pragma once

#include "Containers/UnrealString.h"

// Epic's EscapeJsonString: a string's text for between a JSON string's quotes.
inline FString EscapeJsonString(const FString& StringVal)
{
    FString Result;
    for (int32_t Index = 0; Index < StringVal.Len(); ++Index)
    {
        const wchar_t Char = StringVal[Index];
        switch (Char)
        {
        case L'\\': Result += L"\\\\"; break;
        case L'\n': Result += L"\\n"; break;
        case L'\t': Result += L"\\t"; break;
        case L'\b': Result += L"\\b"; break;
        case L'\f': Result += L"\\f"; break;
        case L'\r': Result += L"\\r"; break;
        case L'"': Result += L"\\\""; break;
        default:
            if (Char >= 32)
            {
                Result.AppendChar(Char);
            }
            else
            {
                Result += FString::Printf(TEXT("\\u%04x"), static_cast<uint32_t>(Char));
            }
        }
    }
    return Result;
}
