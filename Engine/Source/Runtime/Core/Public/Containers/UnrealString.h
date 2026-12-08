#pragma once

#include "Containers/Array.h"
#include "Misc/CString.h"
#include "Misc/Crc.h"

#include <string>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cwctype>
#include <string_view>

class FString : public TArray<wchar_t>
{
public:
    FString() = default;

    FString(const wchar_t* Text)
        : FString(std::wstring_view(Text ? Text : L""))
    {
    }

    FString(std::wstring_view Text)
    {
        if (!Text.empty())
        {
            Reserve(static_cast<int32_t>(Text.size()) + 1);
            FMemory::Memcpy(Data, Text.data(), Text.size() * sizeof(wchar_t));
            Data[Text.size()] = L'\0';
            ArrayNum = static_cast<int32_t>(Text.size()) + 1;
        }
    }

    const wchar_t* operator*() const
    {
        return ArrayNum ? Data : L"";
    }

    int32_t Len() const
    {
        return ArrayNum ? ArrayNum - 1 : 0;
    }

    bool IsEmpty() const
    {
        return Len() == 0;
    }

    std::wstring ToStdString() const
    {
        return std::wstring(**this, Len());
    }

    void Append(const wchar_t* Text, int32_t Count)
    {
        if (Count <= 0)
        {
            return;
        }

        const int32_t OldLen = Len();
        Reserve(OldLen + Count + 1);
        FMemory::Memcpy(Data + OldLen, Text, Count * sizeof(wchar_t));
        Data[OldLen + Count] = L'\0';
        ArrayNum = OldLen + Count + 1;
    }

    void AppendChar(wchar_t Char)
    {
        Append(&Char, 1);
    }

    FString& operator+=(const wchar_t* Text)
    {
        Append(Text, Text ? static_cast<int32_t>(wcslen(Text)) : 0);
        return *this;
    }

    FString& operator+=(const FString& Other)
    {
        Append(*Other, Other.Len());
        return *this;
    }

    FString& operator+=(wchar_t Char)
    {
        AppendChar(Char);
        return *this;
    }

    int32_t Find(const wchar_t* SubStr, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase, ESearchDir::Type SearchDir = ESearchDir::FromStart, int32_t StartPosition = -1) const
    {
        const int32_t SubLen = SubStr ? static_cast<int32_t>(wcslen(SubStr)) : 0;
        const int32_t TextLen = Len();
        if (SubLen == 0 || SubLen > TextLen)
        {
            return -1;
        }

        const auto Matches = [&](int32_t Position)
        {
            for (int32_t Index = 0; Index < SubLen; ++Index)
            {
                const wchar_t A = Data[Position + Index];
                const wchar_t B = SubStr[Index];
                if (SearchCase == ESearchCase::CaseSensitive ? A != B : std::towupper(A) != std::towupper(B))
                {
                    return false;
                }
            }
            return true;
        };

        if (SearchDir == ESearchDir::FromStart)
        {
            for (int32_t Position = StartPosition < 0 ? 0 : StartPosition; Position <= TextLen - SubLen; ++Position)
            {
                if (Matches(Position))
                {
                    return Position;
                }
            }
        }
        else
        {
            const int32_t Last = StartPosition < 0 || StartPosition > TextLen - SubLen ? TextLen - SubLen : StartPosition;
            for (int32_t Position = Last; Position >= 0; --Position)
            {
                if (Matches(Position))
                {
                    return Position;
                }
            }
        }

        return -1;
    }

    // Epic's FindChar / FindLastChar: the index of the first or last InChar, false without one.
    bool FindChar(wchar_t InChar, int32_t& Index) const
    {
        for (Index = 0; Index < Len(); ++Index)
        {
            if (Data[Index] == InChar)
            {
                return true;
            }
        }
        Index = -1;
        return false;
    }

    bool FindLastChar(wchar_t InChar, int32_t& Index) const
    {
        for (Index = Len() - 1; Index >= 0; --Index)
        {
            if (Data[Index] == InChar)
            {
                return true;
            }
        }
        return false;
    }

    bool Contains(const wchar_t* SubStr, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase, ESearchDir::Type SearchDir = ESearchDir::FromStart) const
    {
        return Find(SubStr, SearchCase, SearchDir) != -1;
    }

    bool Contains(const FString& SubStr, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase, ESearchDir::Type SearchDir = ESearchDir::FromStart) const
    {
        return Find(*SubStr, SearchCase, SearchDir) != -1;
    }

    // Epic's: case-sensitive unless asked (operator== ignores case).
    bool Equals(const FString& Other, ESearchCase::Type SearchCase = ESearchCase::CaseSensitive) const
    {
        return SearchCase == ESearchCase::CaseSensitive ? wcscmp(**this, *Other) == 0 : _wcsicmp(**this, *Other) == 0;
    }

    FString Mid(int32_t Start, int32_t Count = INT_MAX) const
    {
        const int32_t TextLen = Len();
        const int32_t First = Start < 0 ? 0 : (Start > TextLen ? TextLen : Start);
        const int32_t Available = TextLen - First;
        const int32_t Taken = Count < 0 ? 0 : (Count > Available ? Available : Count);

        FString Result;
        Result.Append(**this + First, Taken);
        return Result;
    }

    FString Left(int32_t Count) const
    {
        return Mid(0, Count);
    }

    FString RightChop(int32_t Count) const
    {
        return Mid(Count);
    }

    // Epic's LeftChop / Right: all but the last Count characters, or the last Count.
    FString LeftChop(int32_t Count) const
    {
        return Mid(0, Len() - (Count < 0 ? 0 : Count));
    }

    FString Right(int32_t Count) const
    {
        return Mid(Len() - (Count < 0 ? 0 : Count));
    }

    // Epic's FromInt: the number in decimal.
    static FString FromInt(int32_t Num)
    {
        return Printf(L"%d", Num);
    }

    FString ToLower() const
    {
        FString Result(*this);
        for (int32_t Index = 0; Index < Result.Len(); ++Index)
        {
            Result.Data[Index] = static_cast<wchar_t>(std::towlower(Result.Data[Index]));
        }
        return Result;
    }

    bool EndsWith(const wchar_t* Suffix, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase) const
    {
        const int32_t SuffixLen = Suffix ? static_cast<int32_t>(wcslen(Suffix)) : 0;
        if (SuffixLen == 0 || SuffixLen > Len())
        {
            return SuffixLen == 0;
        }
        return Find(Suffix, SearchCase, ESearchDir::FromEnd) == Len() - SuffixLen;
    }

    bool StartsWith(const wchar_t* Prefix, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase) const
    {
        const int32_t PrefixLen = Prefix ? static_cast<int32_t>(wcslen(Prefix)) : 0;
        if (PrefixLen == 0 || PrefixLen > Len())
        {
            return PrefixLen == 0;
        }
        return SearchCase == ESearchCase::CaseSensitive ? wcsncmp(**this, Prefix, PrefixLen) == 0 : _wcsnicmp(**this, Prefix, PrefixLen) == 0;
    }

    bool RemoveFromStart(const wchar_t* Prefix, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase)
    {
        const int32_t PrefixLen = Prefix ? static_cast<int32_t>(wcslen(Prefix)) : 0;
        if (PrefixLen == 0 || !StartsWith(Prefix, SearchCase))
        {
            return false;
        }
        *this = Mid(PrefixLen);
        return true;
    }

    bool RemoveFromEnd(const wchar_t* Suffix, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase)
    {
        const int32_t SuffixLen = Suffix ? static_cast<int32_t>(wcslen(Suffix)) : 0;
        if (SuffixLen == 0 || !EndsWith(Suffix, SearchCase))
        {
            return false;
        }
        *this = Left(Len() - SuffixLen);
        return true;
    }

    FString TrimStartAndEnd() const
    {
        int32_t First = 0;
        int32_t Last = Len();
        while (First < Last && std::iswspace(Data[First]))
        {
            ++First;
        }
        while (Last > First && std::iswspace(Data[Last - 1]))
        {
            --Last;
        }
        return Mid(First, Last - First);
    }

    // Epic's Replace: every From, left to right; what was put in isn't searched again.
    FString Replace(const wchar_t* From, const wchar_t* To, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase) const
    {
        const int32_t FromLength = From ? static_cast<int32_t>(wcslen(From)) : 0;
        if (IsEmpty() || FromLength == 0)
        {
            return *this;
        }

        FString Result;
        int32_t Copied = 0;
        for (int32_t At = Find(From, SearchCase, ESearchDir::FromStart, 0); At >= 0; At = Find(From, SearchCase, ESearchDir::FromStart, Copied))
        {
            Result.Append(**this + Copied, At - Copied);
            Result += To;
            Copied = At + FromLength;
        }
        Result.Append(**this + Copied, Len() - Copied);
        return Result;
    }

    static FString Printf(const wchar_t* Format, ...)
    {
        va_list Args;
        va_start(Args, Format);
        const int32_t Count = _vscwprintf(Format, Args);
        va_end(Args);

        FString Result;
        if (Count > 0)
        {
            Result.Reserve(Count + 1);
            va_start(Args, Format);
            vswprintf(Result.Data, Count + 1, Format, Args);
            va_end(Args);
            Result.ArrayNum = Count + 1;
        }
        return Result;
    }

    bool Split(const wchar_t* InS, FString* LeftS, FString* RightS, ESearchCase::Type SearchCase = ESearchCase::IgnoreCase, ESearchDir::Type SearchDir = ESearchDir::FromStart) const
    {
        const int32_t InPos = Find(InS, SearchCase, SearchDir);
        if (InPos < 0)
        {
            return false;
        }

        if (LeftS)
        {
            *LeftS = Left(InPos);
        }

        if (RightS)
        {
            *RightS = Mid(InPos + static_cast<int32_t>(wcslen(InS)));
        }

        return true;
    }

    friend FString operator+(FString Left, const FString& Right)
    {
        Left += Right;
        return Left;
    }

    friend FString operator+(FString Left, const wchar_t* Right)
    {
        Left += Right;
        return Left;
    }

    friend FString operator+(const wchar_t* Left, const FString& Right)
    {
        FString Result(Left);
        Result += Right;
        return Result;
    }

    // UE's: FString's == ignores case, and its hash (what a TMap<FString, ...> the game made is keyed by) does too.
    friend bool operator==(const FString& Left, const FString& Right)
    {
        return _wcsicmp(*Left, *Right) == 0;
    }

    friend bool operator!=(const FString& Left, const FString& Right)
    {
        return !(Left == Right);
    }

    friend uint32_t GetTypeHash(const FString& String)
    {
        return FCrc::Strihash_DEPRECATED(*String);
    }
};
