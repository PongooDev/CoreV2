#pragma once

#include "Math/Transform.h"
#include "UObject/AssetPtr.h"
#include "UObject/Object.h"
#include "UObject/ScriptDelegates.h"

class ULevel;
class UWorld;

class ULevelStreaming : public UObject
{
    DefineUnrealClass(ULevelStreaming, Engine)

public:
    DefineUProperty(TAssetPtr<UWorld>, WorldAsset)
    DefineUProperty(FTransform, LevelTransform)
    DefineUProperty(ULevel*, LoadedLevel)
    static bool HasLoadedLevel()
    {
        return Member_LoadedLevel.IsAvailable();
    }
    DefineBitfieldUProperty(bShouldBeVisible)
    static bool HasShouldBeVisible()
    {
        return Member_bShouldBeVisible.IsAvailable();
    }
    // Broadcast once the level is made visible (its actors have begun play).
    DefineUProperty(FMulticastScriptDelegate, OnLevelShown)
    // Broadcast once the level is hidden (removed from the world, its actors' EndPlay run).
    DefineUProperty(FMulticastScriptDelegate, OnLevelHidden)
    static bool HasOnLevelHidden()
    {
        return Member_OnLevelHidden.IsAvailable();
    }

    FName GetWorldAssetPackageFName() const;
};
