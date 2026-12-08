#pragma once

#include "HAL/UnrealMemory.h"
#include "UObject/Class.h"

// Epic's FStructOnScope (UObject/StructOnScope.h): memory for one value of a UStruct, initialized by the struct and
// destroyed by it when this goes out of scope. Core's keeps the struct as a raw pointer: script structs aren't
// collected while the game runs.
class FStructOnScope
{
protected:
    const UStruct* ScriptStruct = nullptr;
    uint8_t* SampleStructMemory = nullptr;
    bool OwnsMemory = false;

    virtual void Initialize()
    {
        if (ScriptStruct)
        {
            const int32_t Size = ScriptStruct->GetStructureSize();
            const int32_t Alignment = ScriptStruct->GetMinAlignment();
            SampleStructMemory = static_cast<uint8_t*>(FMemory::Malloc(Size ? Size : 1, Alignment > 0 ? static_cast<uint32_t>(Alignment) : 0));
            ScriptStruct->InitializeStruct(SampleStructMemory);
            OwnsMemory = true;
        }
    }

public:
    FStructOnScope() = default;

    explicit FStructOnScope(const UStruct* InScriptStruct)
        : ScriptStruct(InScriptStruct)
    {
        Initialize();
    }

    FStructOnScope(const FStructOnScope&) = delete;
    FStructOnScope& operator=(const FStructOnScope&) = delete;

    virtual ~FStructOnScope()
    {
        Destroy();
    }

    virtual uint8_t* GetStructMemory()
    {
        return SampleStructMemory;
    }

    virtual const uint8_t* GetStructMemory() const
    {
        return SampleStructMemory;
    }

    virtual const UStruct* GetStruct() const
    {
        return ScriptStruct;
    }

    virtual bool IsValid() const
    {
        return ScriptStruct && SampleStructMemory;
    }

    virtual void Destroy()
    {
        if (!OwnsMemory)
        {
            return;
        }

        if (ScriptStruct && SampleStructMemory)
        {
            ScriptStruct->DestroyStruct(SampleStructMemory);
        }
        ScriptStruct = nullptr;

        if (SampleStructMemory)
        {
            FMemory::Free(SampleStructMemory);
            SampleStructMemory = nullptr;
        }
        OwnsMemory = false;
    }
};
