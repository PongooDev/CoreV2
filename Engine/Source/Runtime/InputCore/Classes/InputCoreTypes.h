#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

struct FKeyDetails;

struct FKey
{
    FName KeyName;
    TSharedPtr<FKeyDetails> KeyDetails;

    bool operator==(const FKey& Other) const { return KeyName == Other.KeyName; }
};

static_assert(sizeof(FKey) == 0x18);
