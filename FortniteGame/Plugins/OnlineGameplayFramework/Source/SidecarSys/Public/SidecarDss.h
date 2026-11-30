#pragma once

#include "Containers/UnrealString.h"
#include "Reflection.h"
#include "UObject/Object.h"

#include <cstdint>

// 10.10 (CL-7955722) moves the Data Storage Service client out of USidecarSys into USidecarDss (USidecarSys::SidecarDss):
// the files' FileInfoMap, the Dss*Url config strings and the requests (21.40: DssCheckout, DssUpload, DssCheckin,
// SetMetaKey). USidecarSys holds them itself before 10.10.
class USidecarDss : public UObject
{
    DefineUnrealClass(USidecarDss, SidecarSys)

public:
    DefineUProperty(FString, DssCheckoutUrl)

    // FileInfoMap's storage (TMap<FString, FSidecarFileInfo>), as USidecarSys holds it before 10.10.
    void* GetFileInfoMapStorage() const { return Member_FileInfoMap.IsAvailable() ? &GetMember_FileInfoMap() : nullptr; }

private:
    struct FFileInfoMapStorage
    {
        uint8_t Bytes[0x50];
    };
    DefineUProperty(FFileInfoMapStorage, FileInfoMap)
};
