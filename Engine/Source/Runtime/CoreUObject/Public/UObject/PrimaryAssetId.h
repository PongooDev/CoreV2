#pragma once

#include "UObject/NameTypes.h"

// Epic's FPrimaryAssetType: the asset manager's type of a primary asset ("Accolades").
struct FPrimaryAssetType
{
    FName Name;

    bool operator==(const FPrimaryAssetType& Other) const { return Name == Other.Name; }
};

// Epic's FPrimaryAssetId: a primary asset by type and name ("Accolades:AccoladeId_012_Elimination").
struct FPrimaryAssetId
{
    FPrimaryAssetType PrimaryAssetType;
    FName PrimaryAssetName;

    bool IsValid() const { return !PrimaryAssetType.Name.IsNone() && !PrimaryAssetName.IsNone(); }
    bool operator==(const FPrimaryAssetId& Other) const { return PrimaryAssetType == Other.PrimaryAssetType && PrimaryAssetName == Other.PrimaryAssetName; }
};
static_assert(sizeof(FPrimaryAssetId) == 0x10);
