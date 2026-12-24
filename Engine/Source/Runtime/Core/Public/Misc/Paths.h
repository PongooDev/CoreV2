#pragma once

#include "Containers/UnrealString.h"

class FPaths
{
public:
    static FString GameDir();
    // The saved folder this process runs with (-saveddirsuffix), with its last slash; empty until the engine has loaded its
    // Engine.ini, and where Core has no GEngineIni.
    static FString ProjectSavedDir();
    static FString GameContentDir();
    static FString GameDevelopersDir();
    static FString GameUserDeveloperDir();
};
