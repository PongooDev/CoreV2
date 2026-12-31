#include "pch.h"
#include "HAL/PlatformFilemanager.h"
#include "Natives.h"

FPlatformFileManager& FPlatformFileManager::Get()
{
    return Natives::FPlatformFileManager_Get ? Natives::FPlatformFileManager_Get() : *Natives::FPlatformFileManager_Instance;
}

IPlatformFile* FPlatformFileManager::FindPlatformFile(const wchar_t* Name)
{
    if (Natives::FPlatformFileManager_FindPlatformFile)
    {
        return Natives::FPlatformFileManager_FindPlatformFile(this, Name);
    }

    // 16.00 inlines it (0xBA033C): IPlatformFile's GetLowerLevel is slot 11 there and GetName slot 13.
    constexpr int32_t GetLowerLevelSlot = 11;
    constexpr int32_t GetNameSlot = 13;
    IPlatformFile* PlatformFile = *reinterpret_cast<IPlatformFile**>(this);  // TopmostPlatformFile
    while (PlatformFile)
    {
        void** const VTable = *reinterpret_cast<void***>(PlatformFile);
        if (_wcsicmp(reinterpret_cast<const wchar_t* (*)(IPlatformFile*)>(VTable[GetNameSlot])(PlatformFile), Name) == 0)
        {
            break;
        }
        PlatformFile = reinterpret_cast<IPlatformFile* (*)(IPlatformFile*)>(VTable[GetLowerLevelSlot])(PlatformFile);
    }
    return PlatformFile;
}
