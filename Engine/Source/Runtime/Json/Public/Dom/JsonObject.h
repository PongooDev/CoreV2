#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonValue.h"
#include "Templates/SharedPointer.h"

// Epic's JSON object (Json module, Dom/JsonObject.h), as the engine lays it out: its only member is Values, no vtable.
// Core only reads objects the engine made (the matchmaking service's AssignMatch matchOptionsV2, which 12.10's
// AFortGameMode::OnGivenMatchAssignment 0x...F506130 reads with TryGetStringField), never builds or destroys one.
class FJsonObject
{
public:
    TMap<FString, TSharedPtr<FJsonValue, ESPMode::Fast>> Values;

    // Epic's TryGetStringField: a string field's value.
    bool TryGetStringField(const FString& FieldName, FString& OutString) const
    {
        const FJsonValue* const Value = FindField(FieldName);
        return Value && Value->TryGetString(OutString);
    }

    // Epic's TryGetNumberField: a number field's value.
    bool TryGetNumberField(const FString& FieldName, double& OutNumber) const
    {
        const FJsonValue* const Value = FindField(FieldName);
        return Value && Value->TryGetNumber(OutNumber);
    }

private:
    // The engine's TMap hashes its FString keys without their case, so the field is found by a walk with the same
    // comparison rather than through Core's hash.
    const FJsonValue* FindField(const FString& FieldName) const
    {
        for (const TPair<FString, TSharedPtr<FJsonValue, ESPMode::Fast>>& Field : Values)
        {
            if (Field.Key.Equals(FieldName, ESearchCase::IgnoreCase))
            {
                return Field.Value.Get();
            }
        }
        return nullptr;
    }
};

static_assert(sizeof(FJsonObject) == 0x50);
