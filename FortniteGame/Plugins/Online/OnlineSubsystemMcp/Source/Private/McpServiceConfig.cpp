#include "pch.h"
#include "McpServiceConfig.h"
#include "Natives.h"
#include "Packed.h"

#include <cwchar>

bool FMcpServiceConfig::HasKnownServicePermissions()
{
    return Packed::Changelist() <= 14354056 || Natives::FMcpServiceConfig_ServicePermissionSize == sizeof(FMcpServicePermissions);
}

const FMcpServicePermissions* FMcpServiceConfig::FindServicePermissions(const FString& Name) const
{
    if (!HasKnownServicePermissions())
    {
        return nullptr;
    }
    const TArray<FMcpServicePermissions>& Permissions = ServicePermissions;
    for (const FMcpServicePermissions& Permission : Permissions)
    {
        if (_wcsicmp(*Permission.Name, *Name) == 0)
        {
            return &Permission;
        }
    }
    return nullptr;
}
