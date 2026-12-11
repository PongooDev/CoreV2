#include "pch.h"
#include "FortPlaylistUserOptions.h"
#include "Natives.h"
#include "ReflectionParams.h"

FString UPlaylistUserOptionBase::GetOptionKey(bool bWithScoping) const
{
    UFunction* Function = StaticClass() ? FindStaticFunction_GetOptionKey() : nullptr;
    if (!Function)
    {
        return FString();
    }
    Reflection::FParams Params(Function, true);
    Params.Set(L"bWithScoping", bWithScoping);
    return Params.Call(const_cast<UPlaylistUserOptionBase*>(this)) ? Params.Take<FString>(L"ReturnValue") : FString();
}

FString UPlaylistUserOptionBase::GetOptionValueFromName(const FString& OptionName) const
{
    FString Value;
    if (Natives::UPlaylistUserOptionBase_GetOptionValueFromName)
    {
        Natives::UPlaylistUserOptionBase_GetOptionValueFromName(this, &Value, &OptionName);
    }
    else if (Natives::UPlaylistUserOptionBase_GetOptionValueFromNameOffset >= 0 && !(bCanHaveNoOverride && OptionName.Len() <= 0))
    {
        using FGetOptionValueFromName = FString* (*)(const UPlaylistUserOptionBase* This, FString* Result, const FString* OptionName);
        const uintptr_t VTable = *reinterpret_cast<const uintptr_t*>(this);
        (*reinterpret_cast<const FGetOptionValueFromName*>(VTable + Natives::UPlaylistUserOptionBase_GetOptionValueFromNameOffset))(this, &Value, &OptionName);
    }
    return Value;
}

FString UPlaylistUserOptionBase::GetDefaultOptionValue(bool bAllowNoOverride) const
{
    FString Value;
    if (!(bAllowNoOverride && bCanHaveNoOverride) && Natives::UPlaylistUserOptionBase_GetDefaultOptionValueOffset >= 0)
    {
        using FGetDefaultOptionValue = FString* (*)(const UPlaylistUserOptionBase* This, FString* Result);
        const uintptr_t VTable = *reinterpret_cast<const uintptr_t*>(this);
        (*reinterpret_cast<const FGetDefaultOptionValue*>(VTable + Natives::UPlaylistUserOptionBase_GetDefaultOptionValueOffset))(this, &Value);
    }
    return Value;
}

bool UPlaylistUserOptions::AllowsNoOverride(const UPlaylistUserOptionBase* Option) const
{
    return Option && Option->bCanHaveNoOverride && (!HasSupportNoOverride() || bSupportNoOverride);
}

UPlaylistUserOptionBase* UPlaylistUserOptions::GetOption(const FString& OptionKey) const
{
    for (UPlaylistUserOptionBase* Option : Options)
    {
        if (Option && Option->GetOptionKey(true) == OptionKey)
        {
            return Option;
        }
    }
    return nullptr;
}
