#include "pch.h"
#include "IO/IoDispatcher.h"
#include "Misc/Compression.h"

#include <cstddef>
#include <cstring>

// FIoStoreTocHeader, version 2 (14.40's FIoStoreTocResource::Read, 0x34B77C0) and 3 (15.20 CL-15070882's containers: the .ucas may be
// split in partitions, the two members version 2 has as padding; all of 15.20's have one). The parts follow each other in the .utoc:
// the header, a 12-byte FIoChunkId and a 10-byte FIoOffsetAndLength for each chunk, the 12-byte compressed blocks, the
// compression methods' names, a signed container's signatures, the directory index.
struct FIoStoreTocHeader
{
    char TocMagic[16];
    uint32_t Version;
    uint32_t TocHeaderSize;
    uint32_t TocEntryCount;
    uint32_t TocCompressedBlockEntryCount;
    uint32_t TocCompressedBlockEntrySize;
    uint32_t CompressionMethodNameCount;
    uint32_t CompressionMethodNameLength;
    uint32_t CompressionBlockSize;
    uint32_t DirectoryIndexSize;
    uint32_t PartitionCount;
    uint64_t ContainerId;
    uint32_t EncryptionKeyGuid[4];
    uint32_t ContainerFlags;
    uint32_t Pad;
    uint64_t PartitionSize;
    uint8_t Reserved[48];

    // Version 4 has more parts after the chunks' offsets.
    bool HasKnownVersion() const { return Version == 2 || (Version == 3 && PartitionCount <= 1); }
};
static_assert(offsetof(FIoStoreTocHeader, ContainerFlags) == 80 && offsetof(FIoStoreTocHeader, PartitionSize) == 88 && sizeof(FIoStoreTocHeader) == 144);

static constexpr uint32_t ContainerFlagEncrypted = 1 << 1;
static constexpr uint32_t ContainerFlagSigned = 1 << 2;
static constexpr int64_t ChunkIdSize = 12;
static constexpr int64_t OffsetAndLengthSize = 10;
static constexpr int64_t CompressedBlockEntrySize = 12;

// The engine keeps the containers open for reading.
static HANDLE OpenForRead(const FString& Path)
{
    return CreateFileW(*Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

static bool ReadAt(HANDLE File, int64_t Offset, void* Out, uint32_t Size)
{
    LARGE_INTEGER Position;
    Position.QuadPart = Offset;
    DWORD Read = 0;
    return SetFilePointerEx(File, Position, nullptr, FILE_BEGIN) && ReadFile(File, Out, Size, &Read, nullptr) && Read == Size;
}

bool FIoStoreReader::IsUnsigned(const FString& ContainerPath)
{
    const HANDLE File = OpenForRead(ContainerPath + L".utoc");
    if (File == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    FIoStoreTocHeader Header;
    const bool bRead = ReadAt(File, 0, &Header, sizeof(Header));
    CloseHandle(File);
    return bRead && Header.HasKnownVersion() && !(Header.ContainerFlags & ContainerFlagSigned);
}

FIoStoreReader::~FIoStoreReader()
{
    if (TocFile)
    {
        CloseHandle(TocFile);
    }
}

bool FIoStoreReader::Initialize(const FString& ContainerPath)
{
    const HANDLE File = OpenForRead(ContainerPath + L".utoc");
    if (File == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    TocFile = File;
    DataPath = ContainerPath + L".ucas";

    FIoStoreTocHeader Header;
    LARGE_INTEGER Size = {};
    if (!GetFileSizeEx(File, &Size) || !ReadAt(File, 0, &Header, sizeof(Header)) || std::memcmp(Header.TocMagic, "-==--==--==--==-", sizeof(Header.TocMagic)) != 0
        || !Header.HasKnownVersion() || Header.TocHeaderSize != sizeof(Header) || Header.TocCompressedBlockEntrySize != CompressedBlockEntrySize
        || (Header.ContainerFlags & ContainerFlagEncrypted) || Header.DirectoryIndexSize < sizeof(int32_t) || Header.DirectoryIndexSize > INT_MAX || Header.CompressionBlockSize == 0
        || Header.CompressionMethodNameCount > 16 || Header.CompressionMethodNameLength > 64)
    {
        return false;
    }
    EntryCount = Header.TocEntryCount;
    BlockCount = Header.TocCompressedBlockEntryCount;
    BlockSize = Header.CompressionBlockSize;

    int64_t Offset = sizeof(Header) + EntryCount * (ChunkIdSize + OffsetAndLengthSize) + BlockCount * CompressedBlockEntrySize;
    for (uint32_t Index = 0; Index < Header.CompressionMethodNameCount; ++Index)
    {
        char Name[65] = {};
        wchar_t WideName[65] = {};
        if (!ReadAt(File, Offset, Name, Header.CompressionMethodNameLength))
        {
            return false;
        }
        for (int32_t Char = 0; Name[Char]; ++Char)
        {
            WideName[Char] = static_cast<uint8_t>(Name[Char]);
        }
        CompressionMethods.Add(FString(WideName));
        Offset += Header.CompressionMethodNameLength;
    }
    if (Header.ContainerFlags & ContainerFlagSigned)
    {
        // The signatures of the contents and of the blocks, one size for both, then each block's SHA-1.
        int32_t HashSize = 0;
        if (!ReadAt(File, Offset, &HashSize, sizeof(HashSize)) || HashSize < 0)
        {
            return false;
        }
        Offset += sizeof(HashSize) + 2ll * HashSize + 20ll * BlockCount;
    }
    if (Offset + Header.DirectoryIndexSize > Size.QuadPart)
    {
        return false;
    }
    DirectoryIndex.AddUninitialized(static_cast<int32_t>(Header.DirectoryIndexSize));
    return ReadAt(File, Offset, DirectoryIndex.GetData(), Header.DirectoryIndexSize) && ParseDirectoryIndex();
}

// FIoDirectoryIndexResource as it is archived: the mount point, the directories, the files, the string table.
bool FIoStoreReader::ParseDirectoryIndex()
{
    const int64_t Size = DirectoryIndex.Num();
    int64_t At = 0;
    const auto ReadCount = [&](int64_t MinElementSize, int32_t& OutCount)
    {
        if (At + static_cast<int64_t>(sizeof(OutCount)) > Size)
        {
            return false;
        }
        std::memcpy(&OutCount, DirectoryIndex.GetData() + At, sizeof(OutCount));
        At += sizeof(OutCount);
        return OutCount >= 0 && OutCount * MinElementSize <= Size - At;
    };
    // An FString: its length with the terminator, negative for UTF-16.
    const auto SkipString = [&]()
    {
        int32_t Length = 0;
        if (At + static_cast<int64_t>(sizeof(Length)) > Size)
        {
            return false;
        }
        std::memcpy(&Length, DirectoryIndex.GetData() + At, sizeof(Length));
        At += sizeof(Length);
        const int64_t Bytes = Length < 0 ? -2ll * Length : Length;
        At += Bytes;
        return At <= Size;
    };
    const auto ReadEntries = [&](auto& OutEntries, int64_t ElementSize)
    {
        int32_t Count = 0;
        if (!ReadCount(ElementSize, Count))
        {
            return false;
        }
        OutEntries.AddUninitialized(Count);
        if (Count > 0)
        {
            std::memcpy(OutEntries.GetData(), DirectoryIndex.GetData() + At, static_cast<size_t>(Count * ElementSize));
        }
        At += Count * ElementSize;
        return true;
    };

    StringOffsets.Add(0);  // the mount point, given back below
    int32_t NumStrings = 0;
    if (!SkipString() || !ReadEntries(Directories, sizeof(FIoDirectoryIndexEntry)) || !ReadEntries(Files, sizeof(FIoFileIndexEntry)) || !ReadCount(sizeof(int32_t), NumStrings))
    {
        return false;
    }
    MountPoint = GetString(0);
    StringOffsets.Empty();
    StringOffsets.Reserve(NumStrings);
    for (int32_t Index = 0; Index < NumStrings; ++Index)
    {
        StringOffsets.Add(static_cast<int32_t>(At));
        if (!SkipString())
        {
            return false;
        }
    }
    return Directories.Num() > 0;
}

FString FIoStoreReader::GetString(uint32_t Name) const
{
    if (Name >= static_cast<uint32_t>(StringOffsets.Num()))
    {
        return FString();
    }
    const uint8_t* const String = DirectoryIndex.GetData() + StringOffsets[static_cast<int32_t>(Name)];
    int32_t Length = 0;
    std::memcpy(&Length, String, sizeof(Length));
    const int32_t Count = Length < 0 ? -Length : Length;
    TArray<wchar_t> Chars;
    Chars.Reserve(Count + 1);
    for (int32_t Index = 0; Index < Count; ++Index)
    {
        const uint8_t* const Char = String + sizeof(Length) + static_cast<size_t>(Index) * (Length < 0 ? 2 : 1);
        Chars.Add(Length < 0 ? static_cast<wchar_t>(Char[0] | (Char[1] << 8)) : static_cast<wchar_t>(Char[0]));
    }
    Chars.Add(L'\0');
    return FString(Chars.GetData());
}

uint32_t FIoStoreReader::FindDirectory(const FString& Directory) const
{
    if (!Directory.StartsWith(*MountPoint, ESearchCase::IgnoreCase))
    {
        return InvalidHandle;
    }
    uint32_t Entry = 0;
    FString Rest = Directory.Mid(MountPoint.Len());
    while (Rest.Len() > 0)
    {
        const int32_t Slash = Rest.Find(L"/", ESearchCase::CaseSensitive);
        const FString Name = Slash < 0 ? Rest : Rest.Left(Slash);
        Rest = Slash < 0 ? FString() : Rest.Mid(Slash + 1);
        if (Name.Len() == 0)
        {
            continue;
        }
        uint32_t Child = Directories[static_cast<int32_t>(Entry)].FirstChildEntry;
        while (Child < static_cast<uint32_t>(Directories.Num()) && !GetString(Directories[static_cast<int32_t>(Child)].Name).Equals(Name, ESearchCase::IgnoreCase))
        {
            Child = Directories[static_cast<int32_t>(Child)].NextSiblingEntry;
        }
        if (Child >= static_cast<uint32_t>(Directories.Num()))
        {
            return InvalidHandle;
        }
        Entry = Child;
    }
    return Entry;
}

void FIoStoreReader::AddFiles(TArray<FString>& FoundFiles, uint32_t Directory, const FString& Path, const wchar_t* FileExtension) const
{
    const FIoDirectoryIndexEntry& Entry = Directories[static_cast<int32_t>(Directory)];
    for (uint32_t File = Entry.FirstFileEntry; File < static_cast<uint32_t>(Files.Num()); File = Files[static_cast<int32_t>(File)].NextFileEntry)
    {
        const FString Name = GetString(Files[static_cast<int32_t>(File)].Name);
        if (Name.EndsWith(FileExtension))
        {
            FoundFiles.Add(Path + Name);
        }
    }
    for (uint32_t Child = Entry.FirstChildEntry; Child < static_cast<uint32_t>(Directories.Num()); Child = Directories[static_cast<int32_t>(Child)].NextSiblingEntry)
    {
        AddFiles(FoundFiles, Child, Path + GetString(Directories[static_cast<int32_t>(Child)].Name) + L"/", FileExtension);
    }
}

void FIoStoreReader::FindFilesRecursively(TArray<FString>& FoundFiles, const FString& Directory, const wchar_t* FileExtension) const
{
    const uint32_t Entry = FindDirectory(Directory);
    if (Entry != InvalidHandle)
    {
        AddFiles(FoundFiles, Entry, Directory.EndsWith(L"/") ? Directory : Directory + L"/", FileExtension);
    }
}

bool FIoStoreReader::Read(const FString& Filename, TArray<uint8_t>& OutBytes) const
{
    const int32_t Slash = Filename.Find(L"/", ESearchCase::CaseSensitive, ESearchDir::FromEnd);
    const uint32_t Directory = Slash < 0 ? InvalidHandle : FindDirectory(Filename.Left(Slash + 1));
    if (Directory == InvalidHandle)
    {
        return false;
    }
    const FString Name = Filename.Mid(Slash + 1);
    uint32_t File = Directories[static_cast<int32_t>(Directory)].FirstFileEntry;
    while (File < static_cast<uint32_t>(Files.Num()) && !GetString(Files[static_cast<int32_t>(File)].Name).Equals(Name, ESearchCase::IgnoreCase))
    {
        File = Files[static_cast<int32_t>(File)].NextFileEntry;
    }
    const uint32_t Chunk = File < static_cast<uint32_t>(Files.Num()) ? Files[static_cast<int32_t>(File)].UserData : EntryCount;
    uint8_t OffsetAndLength[OffsetAndLengthSize];
    if (Chunk >= EntryCount || !ReadAt(TocFile, sizeof(FIoStoreTocHeader) + EntryCount * ChunkIdSize + Chunk * OffsetAndLengthSize, OffsetAndLength, sizeof(OffsetAndLength)))
    {
        return false;
    }
    // FIoOffsetAndLength: 5 bytes each, big endian, of the uncompressed data.
    int64_t Offset = 0;
    int64_t Length = 0;
    for (int32_t Index = 0; Index < 5; ++Index)
    {
        Offset = (Offset << 8) | OffsetAndLength[Index];
        Length = (Length << 8) | OffsetAndLength[Index + 5];
    }
    if (Length <= 0 || Length > INT_MAX)
    {
        return false;
    }

    const HANDLE Data = OpenForRead(DataPath);
    if (Data == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    OutBytes.Empty();
    OutBytes.AddUninitialized(static_cast<int32_t>(Length));
    TArray<uint8_t> Compressed;
    TArray<uint8_t> Uncompressed;
    int64_t Copied = 0;
    bool bRead = true;
    for (int64_t Block = Offset / BlockSize; bRead && Copied < Length; ++Block)
    {
        // FIoStoreTocCompressedBlockEntry: 5 bytes of offset, 3 of compressed size, 3 of size, the method (0: none).
        uint8_t Entry[CompressedBlockEntrySize];
        if (Block >= BlockCount || !ReadAt(TocFile, sizeof(FIoStoreTocHeader) + EntryCount * (ChunkIdSize + OffsetAndLengthSize) + Block * CompressedBlockEntrySize, Entry, sizeof(Entry)))
        {
            bRead = false;
            break;
        }
        uint64_t OffsetAndSize = 0;
        std::memcpy(&OffsetAndSize, Entry, sizeof(OffsetAndSize));
        const int64_t DataOffset = static_cast<int64_t>(OffsetAndSize & 0xFFFFFFFFFFull);
        const uint32_t CompressedSize = static_cast<uint32_t>(OffsetAndSize >> 40);
        const uint32_t Size = Entry[8] | (Entry[9] << 8) | (Entry[10] << 16);
        const uint32_t Method = Entry[11];
        const int64_t From = Offset + Copied - Block * BlockSize;
        Compressed.Empty();
        Compressed.AddUninitialized(static_cast<int32_t>(CompressedSize));
        bRead = From >= 0 && From < Size && Method <= static_cast<uint32_t>(CompressionMethods.Num()) && ReadAt(Data, DataOffset, Compressed.GetData(), CompressedSize);
        const uint8_t* Bytes = Compressed.GetData();
        if (bRead && Method != 0)
        {
            Uncompressed.Empty();
            Uncompressed.AddUninitialized(static_cast<int32_t>(Size));
            bRead = FCompression::UncompressMemory(FName(*CompressionMethods[static_cast<int32_t>(Method - 1)]), Uncompressed.GetData(), static_cast<int32_t>(Size),
                Compressed.GetData(), static_cast<int32_t>(CompressedSize));
            Bytes = Uncompressed.GetData();
        }
        else
        {
            bRead = bRead && Size <= CompressedSize;
        }
        if (bRead)
        {
            const int64_t Count = Size - From < Length - Copied ? Size - From : Length - Copied;
            std::memcpy(OutBytes.GetData() + Copied, Bytes + From, static_cast<size_t>(Count));
            Copied += Count;
        }
    }
    CloseHandle(Data);
    return bRead;
}
