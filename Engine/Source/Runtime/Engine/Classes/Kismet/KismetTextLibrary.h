#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "UObject/Object.h"

// A value for a text's pattern, as 4.26 lays it out (its size is checked before use).
struct FFormatArgumentData
{
    DefineUnrealStruct(FFormatArgumentData, Engine)

    FString ArgumentName;
    // EFormatArgumentType: Int, UInt, Float, Double, Text, Gender.
    uint8_t ArgumentValueType = 4;
    FText ArgumentValue;
    int32_t ArgumentValueInt = 0;
    float ArgumentValueFloat = 0.0f;
    uint8_t ArgumentValueGender = 0;
};

static_assert(sizeof(FFormatArgumentData) == 0x40);

class UKismetTextLibrary : public UObject
{
    DefineUnrealClass(UKismetTextLibrary, Engine)
    DefineUFunction(Conv_StringToText)
    DefineUFunction(Conv_TextToString)
    DefineUFunction(Format)

public:
    // A culture invariant text of the string (FText::FromString). One without text data when the call fails.
    static FText Conv_StringToText(const FString& InString);
    static FString Conv_TextToString(const FText& InText);
    // InPattern itself where the build's arguments are laid out otherwise.
    static FText Format(const FText& InPattern, const TArray<FFormatArgumentData>& InArgs);
};
