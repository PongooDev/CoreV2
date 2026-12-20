#pragma once

#include <cstdint>

// UE 4.24's IFileHandle, called through the engine's own vtable (21.40 FPakFileHandle<FPakReaderPolicy<FPakNoEncryption>>
// vtable 0x1594741E8; the same order since UE 4.0): 0 the deleting destructor, 1 Tell, 2 Seek, 3 SeekFromEnd, 4 Read.
// Core never makes one; the engine's OpenRead does, and Release deletes it as Epic's `delete Handle` does.
class IFileHandle
{
public:
    int64_t Tell()
    {
        return reinterpret_cast<int64_t (*)(IFileHandle*)>(VTable()[1])(this);
    }

    bool Seek(int64_t NewPosition)
    {
        return reinterpret_cast<bool (*)(IFileHandle*, int64_t)>(VTable()[2])(this, NewPosition);
    }

    bool SeekFromEnd(int64_t NewPositionRelativeToEnd = 0)
    {
        return reinterpret_cast<bool (*)(IFileHandle*, int64_t)>(VTable()[3])(this, NewPositionRelativeToEnd);
    }

    bool Read(uint8_t* Destination, int64_t BytesToRead)
    {
        return reinterpret_cast<bool (*)(IFileHandle*, uint8_t*, int64_t)>(VTable()[4])(this, Destination, BytesToRead);
    }

    // The file's size, as IFileHandle::Size's default body works it out (SeekFromEnd, Tell, Seek back). -1 on failure.
    int64_t Size()
    {
        const int64_t Current = Tell();
        const int64_t Result = SeekFromEnd(0) ? Tell() : -1;
        Seek(Current);
        return Result;
    }

    void Release()
    {
        reinterpret_cast<void (*)(IFileHandle*, uint32_t)>(VTable()[0])(this, 1);
    }

private:
    void** VTable() const
    {
        return *reinterpret_cast<void** const*>(this);
    }
};

// UE 4.24's IPlatformFile, called through the engine's own vtable. Slot 25 (+0xC8) is OpenRead (21.40 FPakPlatformFile_vtbl
// order; CoreRedirect's pak-signing takeover swaps the same slot, IPlatformFilePak.cpp OpenReadSlot).
class IPlatformFile
{
public:
    IFileHandle* OpenRead(const wchar_t* Filename, bool bAllowWrite = false)
    {
        return reinterpret_cast<IFileHandle* (*)(IPlatformFile*, const wchar_t*, bool)>((*reinterpret_cast<void** const*>(this))[25])(this, Filename, bAllowWrite);
    }
};
