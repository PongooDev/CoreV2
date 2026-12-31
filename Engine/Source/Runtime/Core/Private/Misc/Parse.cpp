#include "pch.h"
#include "Misc/Parse.h"
#include "Misc/CString.h"
#include "Misc/Char.h"
#include "Natives.h"

bool FParse::Param(const wchar_t* Stream, const wchar_t* Param)
{
    return Natives::FParse_Param(Stream, Param);
}

bool FParse::Command(const wchar_t** Stream, const wchar_t* Match)
{
    const auto SkipBlanks = [Stream]
    {
        while (**Stream == L' ' || **Stream == L'\t')
        {
            ++*Stream;
        }
    };
    SkipBlanks();
    const size_t MatchLength = FCString::Strlen(Match);
    if (FCString::Strnicmp(*Stream, Match, MatchLength) != 0 || FChar::IsAlnum((*Stream)[MatchLength]))
    {
        return false;
    }
    *Stream += MatchLength;
    SkipBlanks();
    return true;
}
