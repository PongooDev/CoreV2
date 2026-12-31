#pragma once

struct FParse
{
    static bool Param(const wchar_t* Stream, const wchar_t* Param);
    // Whether the stream's next word is Match (any case); the stream then goes past it and the blanks after it.
    static bool Command(const wchar_t** Stream, const wchar_t* Match);
};
