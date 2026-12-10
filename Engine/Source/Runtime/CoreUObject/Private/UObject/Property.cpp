#include "pch.h"
#include "UObject/UnrealType.h"
#include "Finder.h"
#include "Natives.h"

FString UProperty::GetCPPType(FString* ExtendedTypeText, uint32_t CPPExportFlags) const
{
    static bool bResolveTried = false;
    if (Natives::UProperty_GetCPPTypeIndex < 0 && !bResolveTried)
    {
        bResolveTried = true;
        Finder::ResolvePropertyCPPType();
    }

    // Without the slot there is nothing safe to call: slot -1 is the vtable's RTTI pointer, which the 12.10 console's
    // autocomplete list executed (#1044). The caller then gets the empty type Epic's PURE_VIRTUAL body would return.
    if (Natives::UProperty_GetCPPTypeIndex < 0)
    {
        return FString();
    }

    using FGetCPPType = FString* (*)(const UProperty* This, FString* Result, FString* ExtendedTypeText, uint32_t CPPExportFlags);
    const FGetCPPType Function = reinterpret_cast<FGetCPPType>((*reinterpret_cast<void* const* const*>(this))[Natives::UProperty_GetCPPTypeIndex]);

    FString Result;
    Function(this, &Result, ExtendedTypeText, CPPExportFlags);
    return Result;
}
