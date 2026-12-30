#include "pch.h"
#include "UObject/NameTypes.h"
#include "Natives.h"
#include "Reflection.h"

bool FName::GetIsInitialized()
{
    static constinit bool bInitialized = false;
    if (!bInitialized) [[unlikely]]
    {
        // The allocator comes before the name pool. A name asked for between the two makes the pool on Core's thread while the
        // game's static initialisers make it too (15.50 CL-15526472 crashed so at 0x38D1705).
        bInitialized = Natives::GMalloc && *Natives::GMalloc && (!Natives::bNamePoolInitialized || *Natives::bNamePoolInitialized);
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
