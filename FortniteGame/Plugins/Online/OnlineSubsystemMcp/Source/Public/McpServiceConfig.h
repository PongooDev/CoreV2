#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ObjectLayout.h"

inline constexpr const wchar_t* DedicatedServerServicePermissionsName = L"DedicatedServer";

struct FMcpServicePermissions
{
    FString Name;
    FString Id;
    FString Key;
};

static_assert(sizeof(FMcpServicePermissions) == 0x30);

struct FMcpServiceConfig
{
    DefineNativeMember(TArray<FMcpServicePermissions>, ServicePermissions, FMcpServiceConfig_ServicePermissions)

    const FMcpServicePermissions* FindServicePermissions(const FString& Name) const;

    // Core's: whether the build's permissions are FMcpServicePermissions. Read on 5.41 to 14.20; a build after that must show it.
    static bool HasKnownServicePermissions();
};
