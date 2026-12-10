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

    // Epic's TryGetStringField: a string field's value. The engine's TMap hashes its FString keys without their case,
    // so the field is found by a walk with the same comparison rather than through Core's hash.
    bool TryGetStringField(const FString& FieldName, FString& OutString) const
    {
        for (const TPair<FString, TSharedPtr<FJsonValue, ESPMode::Fast>>& Field : Values)
        {
            if (Field.Key.Equals(FieldName, ESearchCase::IgnoreCase))
            {
                const FJsonValue* Value = Field.Value.Get();
                return Value && Value->TryGetString(OutString);
            }
        }
        return false;
    }
};

static_assert(sizeof(FJsonObject) == 0x50);
