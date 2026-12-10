#include "pch.h"
#include "Logging/LogCategory.h"
#include "Finder.h"
#include "Log.h"
#include "Natives.h"

#include <cstdarg>
#include <cstdio>
#include <string>

const FLogCategoryBase* FLogCategoryBinding::Get() const
{
    if (Category)
    {
        return Category;
    }

    if (!bSearchedGame)
    {
        bSearchedGame = true;
        Category = reinterpret_cast<FLogCategoryBase*>(Finder::LogCategory(CategoryName));
        if (Category)
        {
            return Category;
        }
    }

    if (!Natives::FLogCategoryBase_FLogCategoryBase || !Natives::GIsGameThreadIdInitialized || !*Natives::GIsGameThreadIdInitialized)
    {
        return nullptr;
    }

    FLogCategoryBase* Constructed = reinterpret_cast<FLogCategoryBase*>(Storage);
    if (Natives::bLogCategoryTakesName)
    {
        const FName CategoryFName(CategoryName);
        reinterpret_cast<void (*)(FLogCategoryBase*, const FName&, uint8_t, uint8_t)>(Natives::FLogCategoryBase_FLogCategoryBase)(Constructed, CategoryFName, DefaultVerbosity, CompileTimeVerbosity);
    }
    else
    {
        Natives::FLogCategoryBase_FLogCategoryBase(Constructed, CategoryName, DefaultVerbosity, CompileTimeVerbosity);
    }
    Category = Constructed;
    return Category;
}

void FLogCategoryBinding::WriteToCoreLog(bool bEventTag, ELogVerbosity::Type Verbosity, const wchar_t* Format, ...) const
{
    if ((Verbosity & ELogVerbosity::VerbosityMask) > DefaultVerbosity)
    {
        return;
    }

    // std::wstring, not FString: a line can be written before the engine's GMalloc exists (1.1-1.9 start Core first).
    // Sized to the line, as some are longer than 2048 characters (10.40's loot lines, up to 4312).
    va_list Args;
    va_start(Args, Format);
    va_list Measure;
    va_copy(Measure, Args);
    const int Length = _vscwprintf(Format, Measure);
    va_end(Measure);
    std::wstring Message(Length > 0 ? static_cast<size_t>(Length) : 0, L'\0');
    if (Length > 0)
    {
        _vsnwprintf_s(Message.data(), Message.size() + 1, _TRUNCATE, Format, Args);
    }
    va_end(Args);

    const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
    const ELogLevel CoreLevel = Level <= ELogVerbosity::Error ? ELogLevel::Error : Level == ELogVerbosity::Warning ? ELogLevel::Warning : ELogLevel::Info;
    Log::Write(CoreLevel, bEventTag ? std::format(L"{}: {}", CategoryName, Message) : Message);
}
