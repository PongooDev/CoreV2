#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#include <cstdint>

// An IoStore container, UE 4.26's: <pak>.utoc (its contents) and <pak>.ucas (the data), beside the pak of the same name.
// From 14.40 the game's packages are in these and only its other files in the paks, so the pak platform file neither lists
// nor opens them. The engine loads packages from its own readers; this one is for the files themselves, by their names in
// the container's directory index. 14.40's own reader of it is only reached by package id.
class FIoStoreReader
{
public:
    FIoStoreReader() = default;
    ~FIoStoreReader();
    FIoStoreReader(const FIoStoreReader&) = delete;
    FIoStoreReader& operator=(const FIoStoreReader&) = delete;

    // Opens the container and reads its directory index. False, with nothing to close, for a container without one
    // (global.utoc), an encrypted one or one of another version.
    bool Initialize(const FString& ContainerPath);

    // Adds the files under Directory ("../../../FortniteGame/Content/...") that end in FileExtension.
    void FindFilesRecursively(TArray<FString>& FoundFiles, const FString& Directory, const wchar_t* FileExtension) const;

    // A file's whole chunk: of a package its summary and exports, without the header the .uasset had in a pak.
    bool Read(const FString& Filename, TArray<uint8_t>& OutBytes) const;

    // Whether the container is there and its header says it isn't signed.
    static bool IsUnsigned(const FString& ContainerPath);

private:
    // FIoDirectoryIndexEntry and FIoFileIndexEntry, the file's UserData being its index in the contents.
    struct FIoDirectoryIndexEntry
    {
        uint32_t Name;
        uint32_t FirstChildEntry;
        uint32_t NextSiblingEntry;
        uint32_t FirstFileEntry;
    };

    struct FIoFileIndexEntry
    {
        uint32_t Name;
        uint32_t NextFileEntry;
        uint32_t UserData;
    };

    static constexpr uint32_t InvalidHandle = ~0u;

    bool ParseDirectoryIndex();
    FString GetString(uint32_t Name) const;
    // The directory's entry, or InvalidHandle.
    uint32_t FindDirectory(const FString& Directory) const;
    void AddFiles(TArray<FString>& FoundFiles, uint32_t Directory, const FString& Path, const wchar_t* FileExtension) const;

    void* TocFile = nullptr;
    FString DataPath;
    uint32_t EntryCount = 0;
    uint32_t BlockCount = 0;
    uint32_t BlockSize = 0;
    TArray<FString> CompressionMethods;

    TArray<uint8_t> DirectoryIndex;
    FString MountPoint;
    TArray<FIoDirectoryIndexEntry> Directories;
    TArray<FIoFileIndexEntry> Files;
    TArray<int32_t> StringOffsets;
};
