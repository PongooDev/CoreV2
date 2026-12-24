#include "pch.h"
#include "Misc/Paths.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Natives.h"
#include "UObject/NameTypes.h"

FString FPaths::GameDir()
{
    return FString(FPlatformMisc::GameDir());
}

// From GEngineIni, which FConfigCacheIni::LoadGlobalIniFile makes as FPaths::GeneratedConfigDir() + <platform>/Engine.ini:
// ProjectSavedDir() + "Config/" (1.8: GameSavedDir).
FString FPaths::ProjectSavedDir()
{
    if (!Natives::GEngineIni || !Natives::GEngineIni->EndsWith(TEXT("Engine.ini")))
    {
        return FString();
    }
    const FString& EngineIni = *Natives::GEngineIni;
    int32_t Slashes = 0;
    for (int32_t Index = EngineIni.Len() - 1; Index >= 0; --Index)
    {
        // Behind it: the file, the platform's folder and Config.
        if ((EngineIni[Index] == L'/' || EngineIni[Index] == L'\\') && ++Slashes == 3)
        {
            return EngineIni.Left(Index + 1);
        }
    }
    return FString();
}

FString FPaths::GameContentDir()
{
    return FPaths::GameDir() + TEXT("Content/");
}

FString FPaths::GameDevelopersDir()
{
    return FPaths::GameContentDir() + TEXT("Developers/");
}

FString FPaths::GameUserDeveloperDir()
{
    static FString UserFolder;

    if (UserFolder.Len() == 0)
    {
        const FString InvalidChars = INVALID_LONGPACKAGE_CHARACTERS;
        UserFolder = FPlatformProcess::UserName();
        for (int32_t CharIdx = 0; CharIdx < InvalidChars.Len(); ++CharIdx)
        {
            for (int32_t Pos = 0; Pos < UserFolder.Len(); ++Pos)
            {
                if (UserFolder[Pos] == InvalidChars[CharIdx])
                {
                    UserFolder[Pos] = L'_';
                }
            }
        }
    }

    return FPaths::GameDevelopersDir() + UserFolder + TEXT("/");
}
