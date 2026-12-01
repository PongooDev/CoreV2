#pragma once

#include "UObject/NameTypes.h"

// Epic's FPrimaryAssetType: the asset manager's type of a primary asset ("Accolades").
struct FPrimaryAssetType
{
    FName Name;
};

// Epic's FPrimaryAssetId: a primary asset by type and name ("Accolades:AccoladeId_012_Elimination").
struct FPrimaryAssetId
{
    FPrimaryAssetType PrimaryAssetType;
    FName PrimaryAssetName;

    bool IsValid() const { return !PrimaryAssetType.Name.IsNone() && !PrimaryAssetName.IsNone(); }
};
static_assert(sizeof(FPrimaryAssetId) == 0x10);
