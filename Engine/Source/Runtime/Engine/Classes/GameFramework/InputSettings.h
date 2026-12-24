#pragma once

#include "InputCoreTypes.h"
#include "UObject/Object.h"

class UInputSettings : public UObject
{
    DefineUnrealClass(UInputSettings, Engine)

public:
    DefineUProperty(TArray<FKey>, ConsoleKeys)

    static void AddConsoleKey(const wchar_t* KeyName);
};
