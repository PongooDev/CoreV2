#include "pch.h"
#include "Misc/Compression.h"
#include "Finder.h"
#include "Natives.h"

bool FCompression::UncompressMemory(FName FormatName, void* UncompressedBuffer, int32_t UncompressedSize, const void* CompressedBuffer, int32_t CompressedSize)
{
    return Finder::ResolveUncompressMemory() && Natives::FCompression_UncompressMemory(FormatName, UncompressedBuffer, UncompressedSize, CompressedBuffer, CompressedSize, 0, 0);
}
