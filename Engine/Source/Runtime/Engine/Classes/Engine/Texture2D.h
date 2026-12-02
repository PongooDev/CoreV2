#pragma once

#include "Containers/Array.h"
#include "Finder.h"
#include "Math/IntPoint.h"
#include "Reflection.h"
#include "UObject/Object.h"

#include <cstddef>
#include <cstdint>

// UE 4.24's FTexture2DMipMap (Engine/Public/TextureResource.h): the mip's size, then its FByteBulkData.
struct FTexture2DMipMap
{
    int32_t SizeX;
    int32_t SizeY;
    int32_t SizeZ;
};

// UE 4.24's FTexturePlatformData (Engine/Public/TextureResource.h): the cooked size, format and mips (a
// TIndirectArray<FTexture2DMipMap>).
struct FTexturePlatformData
{
    int32_t SizeX;
    int32_t SizeY;
    uint32_t PackedData;
    int32_t PixelFormat;
    TArray<FTexture2DMipMap*> Mips;
};

// EPixelFormat::PF_G8 (4.24): one byte a pixel.
inline constexpr int32_t PF_G8 = 3;

class UTexture2D : public UObject
{
    DefineUnrealClass(UTexture2D, Engine)

public:
    DefineOptionalUProperty(FIntPoint, ImportedSize)

    // UTexture2D::PlatformData, unreflected, right after ImportedSize: 11.00's Blueprint_GetSizeX (IDB 0x...BC8B2B0)
    // calls GetSizeX (0x...BA9E3F0), `mov rax, [rcx+0E8h]; mov eax, [rax]`, ImportedSize being at 0xDC. Null unless it is
    // the platform data of a texture of ImportedSize (its SizeX and SizeY match).
    const FTexturePlatformData* GetPlatformData() const
    {
        const FIntPoint Size = ImportedSize;
        if (!Member_ImportedSize.IsAvailable() || Size.X <= 0 || Size.Y <= 0)
        {
            return nullptr;
        }
        const uint8_t* At = reinterpret_cast<const uint8_t*>(&Reflection::AccessMember<FIntPoint>(this, Member_ImportedSize)) + sizeof(FIntPoint) + sizeof(int32_t);
        const FTexturePlatformData* const* Slot = reinterpret_cast<const FTexturePlatformData* const*>(At);
        const FTexturePlatformData* Data = Finder::IsReadable(Slot, sizeof(void*)) ? *Slot : nullptr;
        if (!Data || !Finder::IsReadable(Data, sizeof(FTexturePlatformData)) || Data->SizeX != Size.X || Data->SizeY != Size.Y)
        {
            return nullptr;
        }
        return Data;
    }

    // The top mip's pixels while the CPU still holds them: a cooked texture's inline mips are loaded with it and stay
    // until its render resource takes them, which a server that never renders doesn't make. The FByteBulkData after the
    // mip's size (4.24: vtable, BulkDataFlags, ElementCount, offset and size on disk, alignment, then the allocation) is
    // read from its data, not by offsets: the first int32 equal to the mip's pixel count for a one-byte format, then the
    // first pointer after it that can be read for that many bytes. Null when there is none.
    const uint8_t* GetTopMipBytes(int32_t& OutSizeX, int32_t& OutSizeY) const
    {
        const FTexturePlatformData* Data = GetPlatformData();
        if (!Data || Data->PixelFormat != PF_G8 || Data->Mips.Num() < 1 || !Finder::IsReadable(Data->Mips.GetData(), sizeof(void*)))
        {
            return nullptr;
        }
        const FTexture2DMipMap* Mip = Data->Mips[0];
        constexpr size_t SearchSize = 0x60;
        if (!Mip || !Finder::IsReadable(Mip, SearchSize) || Mip->SizeX != Data->SizeX || Mip->SizeY != Data->SizeY || Mip->SizeZ != 1)
        {
            return nullptr;
        }
        const int32_t Count = Mip->SizeX * Mip->SizeY;
        const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Mip);
        for (size_t CountAt = sizeof(FTexture2DMipMap); CountAt + sizeof(int32_t) <= SearchSize; CountAt += sizeof(int32_t))
        {
            if (*reinterpret_cast<const int32_t*>(Bytes + CountAt) != Count)
            {
                continue;
            }
            for (size_t PointerAt = (CountAt + sizeof(int32_t) + 7) & ~size_t(7); PointerAt + sizeof(void*) <= SearchSize; PointerAt += sizeof(void*))
            {
                const uint8_t* Pixels = *reinterpret_cast<const uint8_t* const*>(Bytes + PointerAt);
                if (Pixels && Finder::IsReadable(Pixels, static_cast<size_t>(Count)))
                {
                    OutSizeX = Mip->SizeX;
                    OutSizeY = Mip->SizeY;
                    return Pixels;
                }
            }
            break;
        }
        return nullptr;
    }
};
