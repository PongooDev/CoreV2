#include "pch.h"
#include "Kismet/KismetTextLibrary.h"
#include "ReflectionParams.h"
#include "UObject/Class.h"

FText UKismetTextLibrary::Conv_StringToText(const FString& InString)
{
    // The buffer isn't initialized (FParams' false), so the returned text is only moved out of it, never destroyed there.
    UFunction* Function = FindStaticFunction_Conv_StringToText();
    Reflection::FParams Params(Function);
    if (!Function || !Params.Set(L"inString", InString) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return FText();
    }
    return Params.Take<FText>(L"ReturnValue");
}

FString UKismetTextLibrary::Conv_TextToString(const FText& InText)
{
    UFunction* Function = FindStaticFunction_Conv_TextToString();
    Reflection::FParams Params(Function);
    if (!Function || !InText.HasTextData() || !Params.Set(L"InText", InText) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return FString();
    }
    return Params.Take<FString>(L"ReturnValue");
}

FText UKismetTextLibrary::Format(const FText& InPattern, const TArray<FFormatArgumentData>& InArgs)
{
    UFunction* const Function = FindStaticFunction_Format();
    const UScriptStruct* const ArgumentStruct = FFormatArgumentData::StaticStruct();
    if (!Function || !ArgumentStruct || ArgumentStruct->GetStructureSize() != sizeof(FFormatArgumentData) || !InPattern.HasTextData())
    {
        return InPattern;
    }
    // As Conv_StringToText: the returned text is only moved out of the buffer.
    Reflection::FParams Params(Function);
    if (!Params.Set(L"InPattern", InPattern) || !Params.Set(L"InArgs", InArgs) || !Params.Call(StaticClass()->GetDefaultObject()))
    {
        return InPattern;
    }
    return Params.Take<FText>(L"ReturnValue");
}
