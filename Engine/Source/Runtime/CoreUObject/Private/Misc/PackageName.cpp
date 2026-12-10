#include "pch.h"
#include "Misc/PackageName.h"
#include "Natives.h"

bool FPackageName::FindPackagesInDirectory(TArray<FString>& OutPackages, const FString& RootDir)
{
    return Natives::FPackageName_FindPackagesInDirectory(OutPackages, RootDir);
}

FString FPackageName::GetMapPackageExtension()
{
    return *Natives::FPackageName_MapPackageExtension;
}

// Epic's body (Misc/PackageName.cpp): the path up to the object's '.', or all of it when there is none.
FString FPackageName::ObjectPathToPackageName(const FString& InObjectPath)
{
    int32_t ObjectDelimiterIdx;
    if (InObjectPath.FindChar(L'.', ObjectDelimiterIdx))
    {
        return InObjectPath.Mid(0, ObjectDelimiterIdx);
    }
    return InObjectPath;
}

// Epic's body: the part after a subobject's ':', else after the object's '.', else all of it.
FString FPackageName::ObjectPathToObjectName(const FString& InObjectPath)
{
    int32_t SubObjectDelimiterIdx;
    if (InObjectPath.FindChar(L':', SubObjectDelimiterIdx))
    {
        return InObjectPath.Mid(SubObjectDelimiterIdx + 1);
    }
    int32_t ObjectDelimiterIdx;
    if (InObjectPath.FindChar(L'.', ObjectDelimiterIdx))
    {
        return InObjectPath.Mid(ObjectDelimiterIdx + 1);
    }
    return InObjectPath;
}
