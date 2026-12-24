#pragma once

#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"

// Epic's FJsonObjectWrapper (JsonUtilities), as the engine lays it out. Only JsonString is reflected and replicated.
struct FJsonObjectWrapper
{
    FString JsonString;
    TSharedPtr<FJsonObject, ESPMode::Fast> JsonObject;
};

static_assert(sizeof(FJsonObjectWrapper) == 0x20);
