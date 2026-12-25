#pragma once

#include "UObject/NameTypes.h"

#include <cstdint>

class FCompression
{
public:
    // UE 4.26's (14.40 0x34DCFC0), with the build's own formats: the IoStore containers' is Oodle. False where the
    // function isn't found.
    static bool UncompressMemory(FName FormatName, void* UncompressedBuffer, int32_t UncompressedSize, const void* CompressedBuffer, int32_t CompressedSize);
};
