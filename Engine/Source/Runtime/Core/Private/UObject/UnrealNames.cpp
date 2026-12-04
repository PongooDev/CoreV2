#include "pch.h"
#include "UObject/NameTypes.h"
#include "Natives.h"
#include "Reflection.h"

bool FName::GetIsInitialized()
{
    static constinit bool bInitialized = false;
    if (!bInitialized) [[unlikely]]
    {
        bInitialized = Natives::GMalloc && *Natives::GMalloc;
    }
    return bInitialized;
}

FName::FName(const wchar_t* Name, EFindName FindType)
{
    if (!GetIsInitialized()) [[unlikely]]
    {
        Reflection::ReportEarlyLookup(L"name", Name);
        return;
    }
    Natives::FName_Construct(this, Name, FindType);
}

FString FName::ToString() const
{
    FString Out;
    if (!GetIsInitialized()) [[unlikely]]
    {
        return Out;
    }
    Natives::FName_AppendString(this, Out);
    return Out;
}

std::wstring FName::ToStdString() const
{
    return ToString().ToStdString();
}
