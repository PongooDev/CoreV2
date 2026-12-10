#include "pch.h"
#include "Misc/Crc.h"

#include <array>

static constexpr std::array<uint32_t, 256> CRCTable_DEPRECATED = []
{
    std::array<uint32_t, 256> Table{};
    for (uint32_t Index = 0; Index < 256; ++Index)
    {
        uint32_t CRC = Index << 24;
        for (int32_t Bit = 0; Bit < 8; ++Bit)
        {
            CRC = (CRC & 0x80000000u) ? (CRC << 1) ^ 0x04C11DB7u : CRC << 1;
        }
        Table[Index] = CRC;
    }
    return Table;
}();

static constexpr std::array<uint32_t, 256> CRCTableSB8 = []
{
    std::array<uint32_t, 256> Table{};
    for (uint32_t Index = 0; Index < 256; ++Index)
    {
        uint32_t CRC = Index;
        for (int32_t Bit = 0; Bit < 8; ++Bit)
        {
            CRC = (CRC & 1u) ? (CRC >> 1) ^ 0xEDB88320u : CRC >> 1;
        }
        Table[Index] = CRC;
    }
    return Table;
}();

uint32_t FCrc::MemCrc_DEPRECATED(const void* Data, int32_t Length, uint32_t CRC)
{
    const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
    CRC = ~CRC;
    for (int32_t Index = 0; Index < Length; ++Index)
    {
        CRC = (CRC << 8) ^ CRCTable_DEPRECATED[(CRC >> 24) ^ Bytes[Index]];
    }
    return ~CRC;
}

uint32_t FCrc::Strihash_DEPRECATED(const wchar_t* Data)
{
    uint32_t Hash = 0;
    for (; Data && *Data; ++Data)
    {
        const uint16_t Ch = static_cast<uint16_t>(*Data >= L'a' && *Data <= L'z' ? *Data - (L'a' - L'A') : *Data);
        Hash = ((Hash >> 8) & 0x00FFFFFF) ^ CRCTable_DEPRECATED[(Hash ^ (Ch & 0xFF)) & 0xFF];
        Hash = ((Hash >> 8) & 0x00FFFFFF) ^ CRCTable_DEPRECATED[(Hash ^ (Ch >> 8)) & 0xFF];
    }
    return Hash;
}

uint32_t FCrc::MemCrc32(const void* Data, int32_t Length, uint32_t CRC)
{
    const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
    CRC = ~CRC;
    for (int32_t Index = 0; Index < Length; ++Index)
    {
        CRC = (CRC >> 8) ^ CRCTableSB8[(CRC ^ Bytes[Index]) & 0xFF];
    }
    return ~CRC;
}

uint32_t FCrc::StrCrc32(const wchar_t* Data, uint32_t CRC)
{
    CRC = ~CRC;
    for (; Data && *Data; ++Data)
    {
        uint32_t Ch = static_cast<uint16_t>(*Data);
        CRC = (CRC >> 8) ^ CRCTableSB8[(CRC ^ Ch) & 0xFF];
        Ch >>= 8;
        CRC = (CRC >> 8) ^ CRCTableSB8[(CRC ^ Ch) & 0xFF];
        Ch >>= 8;
        CRC = (CRC >> 8) ^ CRCTableSB8[(CRC ^ Ch) & 0xFF];
        Ch >>= 8;
        CRC = (CRC >> 8) ^ CRCTableSB8[(CRC ^ Ch) & 0xFF];
    }
    return ~CRC;
}
